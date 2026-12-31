ALSA library headers (alsa-lib, LGPL-2.1-or-later), only to compile `src/mpe_port.h`. Nothing is linked: the plugin opens the Force's own `libasound.so.2` at run time.
