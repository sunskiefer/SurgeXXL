// SPDX-License-Identifier: GPL-3.0-or-later
// SurgeXXL's own way in for MPE. MPC hands a plugin every note on MIDI channel 1, so per-note bend, slide and pressure
// cannot come through the track. This opens, once for all SurgeXXL instances in MPC:
//   - 127.0.0.1:6761  the tablet app (through its SSH login; nothing listens on the network). Its pads press the
//                     Force's own pads, which send the notes as ever; here come only the fingers' movements, by pad
//   - ALSA sequencer port "MPE Pads" (MPC reads it): what the tablet plays, so a MIDI track can record it
//   - ALSA sequencer port "MPE In"   (MPC writes it): that MIDI track, or any MPE controller, back into SurgeXXL
// Everything goes to the instance used last (made, or a patch loaded in it), which reads it at the start of its next
// audio block. libasound is loaded at run time: without it only the tablet's direct way is there.
#pragma once
#include <alsa/asoundlib.h>
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "diag.h"

namespace sxxl {

struct MpeEv { uint8_t n, b[8]; bool direct; };

// one writer (the port thread), one reader (the audio thread, under the wrapper's lock)
struct MpeQueue {
  enum { N = 4096 };
  MpeEv ev[N];
  std::atomic<unsigned> w{0}, r{0};
  MpeQueue *back = nullptr;             // what the pads played, for the MIDI port (written by the audio thread)
  std::atomic<bool> lost{false};
  std::atomic<bool> hangup{false};      // the tablet went away: let its notes go
  bool push(const MpeEv &e) {
    unsigned a = w.load(std::memory_order_relaxed);
    if (a - r.load(std::memory_order_acquire) >= N) { lost = true; return false; }
    ev[a % N] = e;
    w.store(a + 1, std::memory_order_release);
    return true;
  }
  bool pop(MpeEv &e) {
    unsigned a = r.load(std::memory_order_relaxed);
    if (a == w.load(std::memory_order_acquire)) return false;
    e = ev[a % N];
    r.store(a + 1, std::memory_order_release);
    return true;
  }
};

class MpePort {
 public:
  static MpePort &get() { static MpePort p; return p; }

  void add(MpeQueue *q) {
    std::lock_guard<std::mutex> g(life);
    { std::lock_guard<std::mutex> h(m); all.push_back(q); active = q; }
    if (!running) start();
  }
  void remove(MpeQueue *q) {
    std::lock_guard<std::mutex> g(life);
    bool last;
    {
      std::lock_guard<std::mutex> h(m);
      for (size_t i = 0; i < all.size(); ++i) if (all[i] == q) { all.erase(all.begin() + i); break; }
      if (active == q) active = all.empty() ? nullptr : all.back();
      last = all.empty();
    }
    if (last) stop();                   // MPC may unload the library after this: no thread may stay behind
  }
  void use(MpeQueue *q) {
    std::lock_guard<std::mutex> h(m);
    if (active == q) return;
    if (active) active->hangup = true;
    active = q;
  }
  // a line for the tablet (what the patch can do); sent by the port thread
  void tell(const std::string &s) { { std::lock_guard<std::mutex> h(m); say = s; } wake(); }
  static int tcpPort() { const char *e = getenv("SXXL_MPE_PORT"); return e ? atoi(e) : 6761; }

  void wake() { if (pipefd[1] >= 0) { ssize_t k = write(pipefd[1], "w", 1); (void)k; } }

 private:
  std::mutex life, m;
  std::vector<MpeQueue *> all;
  MpeQueue *active = nullptr;
  std::string say;
  bool running = false;
  pthread_t th;
  int pipefd[2] = {-1, -1}, srv = -1, cli = -1;
  std::atomic<bool> quit{false};
  void *lib = nullptr;
  snd_seq_t *seq = nullptr;
  int pOut = -1, pIn = -1;
  std::vector<uint8_t> rx;

#define SXXL_ALSA(X) X(snd_seq_open) X(snd_seq_close) X(snd_seq_set_client_name) X(snd_seq_create_simple_port) \
  X(snd_seq_event_output_direct) X(snd_seq_event_input) X(snd_seq_poll_descriptors) \
  X(snd_seq_poll_descriptors_count)
#define X(F) decltype(&::F) f_##F = nullptr;
  SXXL_ALSA(X)
#undef X

  void openSeq() {
    if (!lib) lib = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { Diag::get().log("MPE: no libasound, only the tablet's own way in"); return; }
    bool ok = true;
#define X(F) f_##F = (decltype(f_##F))dlsym(lib, #F); ok = ok && f_##F;
    SXXL_ALSA(X)
#undef X
    if (!ok || f_snd_seq_open(&seq, "default", SND_SEQ_OPEN_DUPLEX, SND_SEQ_NONBLOCK) < 0) {
      seq = nullptr;
      Diag::get().log("MPE: the MIDI ports could not be opened, only the tablet's own way in");
      return;
    }
    f_snd_seq_set_client_name(seq, "SurgeXXL");
    const unsigned type = SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION;
    pOut = f_snd_seq_create_simple_port(seq, "MPE Pads", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ, type);
    pIn = f_snd_seq_create_simple_port(seq, "MPE In", SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE, type);
    Diag::get().log("MPE: MIDI ports MPE Pads (%d) and MPE In (%d) are open", pOut, pIn);
  }

  void start() {
    quit = false;
    if (pipe2(pipefd, O_NONBLOCK | O_CLOEXEC) < 0) return;
    srv = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    int one = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_port = htons(tcpPort()); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(srv, (sockaddr *)&a, sizeof a) < 0 || listen(srv, 2) < 0) {
      Diag::get().log("MPE: port %d is taken (%s): the tablet cannot reach SurgeXXL", tcpPort(), strerror(errno));
      close(srv); srv = -1;
    }
    openSeq();
    running = pthread_create(&th, nullptr, [](void *p) -> void * { ((MpePort *)p)->loop(); return nullptr; }, this) == 0;
    if (!running) shut();
  }
  void stop() {
    if (!running) return;
    quit = true; wake();
    pthread_join(th, nullptr);
    running = false;
    shut();
  }
  void shut() {
    if (seq) f_snd_seq_close(seq), seq = nullptr;
    for (int *f : {&cli, &srv, &pipefd[0], &pipefd[1]}) if (*f >= 0) close(*f), *f = -1;
  }

  void deliver(const MpeEv &e) { std::lock_guard<std::mutex> h(m); if (active) active->push(e); }

  void hang() {
    if (cli >= 0) close(cli), cli = -1;
    rx.clear();
    { std::lock_guard<std::mutex> h(m); for (auto *q : all) q->hangup = true; }
  }
  void base(snd_seq_event_t &ev) {
    snd_seq_ev_clear(&ev);
    snd_seq_ev_set_source(&ev, pOut); snd_seq_ev_set_subs(&ev); snd_seq_ev_set_direct(&ev);
  }

  void toMpc(const uint8_t *b) {
    if (!seq || pOut < 0) return;
    snd_seq_event_t ev; base(ev);
    int c = b[0] & 15;
    switch (b[0] & 0xf0) {
      case 0x90: snd_seq_ev_set_noteon(&ev, c, b[1], b[2]); break;
      case 0x80: snd_seq_ev_set_noteoff(&ev, c, b[1], b[2]); break;
      case 0xa0: snd_seq_ev_set_keypress(&ev, c, b[1], b[2]); break;
      case 0xb0: if (b[1] == 6 || b[1] == 38 || (b[1] >= 98 && b[1] <= 101)) return;   // set-up, not music
                 snd_seq_ev_set_controller(&ev, c, b[1], b[2]); break;
      case 0xd0: snd_seq_ev_set_chanpress(&ev, c, b[1]); break;
      case 0xe0: snd_seq_ev_set_pitchbend(&ev, c, (b[2] << 7 | b[1]) - 8192); break;
      default: return;
    }
    f_snd_seq_event_output_direct(seq, &ev);
  }

  void bytes(const uint8_t *d, ssize_t n) {
    rx.insert(rx.end(), d, d + n);
    size_t i = 0;
    while (i < rx.size()) {
      uint8_t s = rx[i];
      if (s < 0x80 || (s > 0xf0)) { ++i; continue; }                 // 0xFE: still there
      size_t len = s == 0xf0 ? 8 : ((s & 0xf0) == 0xc0 || (s & 0xf0) == 0xd0) ? 2 : 3;
      if (rx.size() - i < len) break;
      bool bad = false;
      for (size_t k = 1; k < len - (s == 0xf0); ++k) bad |= rx[i + k] > 0x7f;
      if (bad || (s == 0xf0 && rx[i + 7] != 0xf7)) { ++i; continue; }
      MpeEv e{(uint8_t)len, {0}, true};
      memcpy(e.b, &rx[i], len);
      deliver(e);
      i += len;
    }
    rx.erase(rx.begin(), rx.begin() + i);
    if (rx.size() > 4096) rx.clear();
  }

  void fromMpc() {
    snd_seq_event_t *ev = nullptr;
    while (f_snd_seq_event_input(seq, &ev) >= 0 && ev) {
      MpeEv e{3, {0}, false};
      auto put = [&](int st, int c, int a, int b, int n = 3) { e.n = n; e.b[0] = st | (c & 15); e.b[1] = a & 127; e.b[2] = b & 127; deliver(e); };
      auto &nt = ev->data.note; auto &ct = ev->data.control;
      switch (ev->type) {
        case SND_SEQ_EVENT_NOTEON: put(0x90, nt.channel, nt.note, nt.velocity); break;
        case SND_SEQ_EVENT_NOTEOFF: put(0x80, nt.channel, nt.note, nt.velocity); break;
        case SND_SEQ_EVENT_KEYPRESS: put(0xa0, nt.channel, nt.note, nt.velocity); break;
        case SND_SEQ_EVENT_CONTROLLER: put(0xb0, ct.channel, ct.param, ct.value); break;
        case SND_SEQ_EVENT_CHANPRESS: put(0xd0, ct.channel, ct.value, 0, 2); break;
        case SND_SEQ_EVENT_PITCHBEND: { int v = ct.value + 8192; put(0xe0, ct.channel, v & 127, v >> 7); break; }
        default: break;
      }
    }
  }

  static long now() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000; }

  void loop() {
    long heard = 0;
    while (!quit) {
      std::vector<pollfd> f;
      f.push_back({pipefd[0], POLLIN, 0});
      f.push_back({srv, POLLIN, 0});                                 // poll skips -1
      f.push_back({cli, POLLIN, 0});
      if (seq) {
        size_t at = f.size(); int n = f_snd_seq_poll_descriptors_count(seq, POLLIN);
        f.resize(at + n); f_snd_seq_poll_descriptors(seq, &f[at], n, POLLIN);
      }
      int r = poll(f.data(), f.size(), 500);
      if (quit) break;
      if (r < 0 && errno != EINTR) { usleep(20000); continue; }
      if (f[0].revents) { char b[64]; while (read(pipefd[0], b, sizeof b) > 0) { } }
      if (srv >= 0 && (f[1].revents & POLLIN)) {
        int c = accept4(srv, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (c >= 0) {
          if (cli >= 0) hang();
          cli = c; heard = now();
          int one = 1; setsockopt(cli, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
          std::string hi = "SURGEXXL MPE 1\n";
          { std::lock_guard<std::mutex> h(m); hi += last; }
          ssize_t k = send(cli, hi.data(), hi.size(), MSG_NOSIGNAL); (void)k;
          continue;
        }
      }
      std::string out;
      { std::lock_guard<std::mutex> h(m); out.swap(say); if (!out.empty()) last = out; }
      if (cli >= 0 && !out.empty()) { ssize_t k = send(cli, out.data(), out.size(), MSG_NOSIGNAL); (void)k; }
      if (cli >= 0 && f[2].fd == cli && f[2].revents) {
        uint8_t b[2048]; ssize_t n = recv(cli, b, sizeof b, 0);
        if (n > 0) { heard = now(); bytes(b, n); }
        else if (n == 0 || (errno != EAGAIN && errno != EINTR)) hang();
      }
      if (cli >= 0 && now() - heard > 4000) hang();                  // the app says something every second
      if (seq) fromMpc();
      {
        std::lock_guard<std::mutex> h(m);
        MpeEv e;
        for (auto *q : all) while (q->back && q->back->pop(e)) toMpc(e.b);
      }
    }
  }
  std::string last;
};

}  // namespace sxxl
