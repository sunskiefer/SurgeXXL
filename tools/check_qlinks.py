#!/usr/bin/env python3
"""Every page of the built skin has its Q-Links, in both files (4x4 machines and the Force's row of 8), and each Q-Link
moves a control that is on that page. Exits 1 otherwise."""
import json
import os
import sys

skin = sys.argv[1]
load = lambda f: json.load(open(os.path.join(skin, f)))
tui = load("TUI.json")["pageData"]
defs = {d["key"]: d["value"] for d in tui["componentDefinitions"]["localComponentDefinitions"]}
bad = []
for name in ("Q-Links.json", "Q-Links - 8by1.json"):
    entries = load(name)["Screen Mode Q-Links"]["map"]
    pages = {(m["Tab"], m["SubTab"]): m["Q-Links"] for m in entries}
    if len(entries) != len(tui["tabs"]) or len(pages) != len(entries):
        bad.append("%s: %d Q-Link pages for %d screen pages" % (name, len(entries), len(tui["tabs"])))
    for tab in tui["tabs"]:
        shown = {m["value"] for c in defs[tab["componentName"]]["componentsData"]
                 for m in c.get("handle remapping", {}).get("map", [])}
        used = [v for v in pages.get((tab["fnKeyIndex"] + 1, tab["fnKeySubIndex"] + 1), {}).values() if v >= 0]
        wrong = [v for v in used if "Parameter %d" % v not in shown]
        if not used or wrong:
            bad.append("%s: %s: %s" % (name, tab["tabName"], "no Q-Links" if not used else "not on the page: %s" % wrong))
print("\n".join(bad) if bad else "check_qlinks: %d pages OK in both files" % len(tui["tabs"]))
sys.exit(bool(bad))
