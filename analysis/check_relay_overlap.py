#!/usr/bin/env python3
"""Replay TSCH add_link/remove_link events of the burst slotframe and report
every instant at which a node holds an RX and a TX cell in the same timeslot.

A scheduler may also avoid an overlap by skipping the occupied timeslot (the
Phase 2 behaviour). That shows up as a partial allocation (cells=i/k, i < k),
which is counted as well.

Usage: check_relay_overlap.py LOG...   (exit status 1 if any overlap exists)
"""
import re
import sys
from collections import defaultdict

BURST_SF = 2
LINE = re.compile(r"^(\d+)\tID:(\d+)\t")
ADD = re.compile(r"add_link sf=(\d+) opt=(\S+) .*?ts=(\d+)")
DEL = re.compile(r"remove_link sf=(\d+) opt=(\S+) .*?ts=(\d+)")
CELLS = re.compile(r"SA (?:ALLOC role=rx|ACTIVE) .*cells=(\d+)/(\d+)")
RESET = re.compile(r"SA SF created")
PLAN = re.compile(r"SA ALLOC role=(tx|rx) peer=\d+ .*class=(\d)")


def check(path):
    links = defaultdict(dict)      # node -> {ts: "tx"/"rx"}
    planned = defaultdict(set)     # node -> {(role, class)}
    adds = overlaps = conflicts = simultaneous = partial = allocs = 0
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = LINE.match(line)
            if not m:
                continue
            node = m.group(2)
            conflicts += "SA CONFLICT" in line
            if (g := CELLS.search(line)):
                allocs += 1
                partial += int(g.group(1)) < int(g.group(2))
            if RESET.search(line):
                links[node].clear()
            elif (g := PLAN.search(line)):
                planned[node].add((g.group(1), int(g.group(2))))
            elif (g := ADD.search(line)) and int(g.group(1)) == BURST_SF:
                role, ts = "tx" if "Tx" in g.group(2) else "rx", int(g.group(3))
                adds += 1
                overlaps += links[node].get(ts, role) != role
                links[node][ts] = role
                simultaneous += len(set(links[node].values())) == 2
            elif (g := DEL.search(line)) and int(g.group(1)) == BURST_SF:
                links[node].pop(int(g.group(3)), None)
    relays = [n for n, p in planned.items() if {r for r, _ in p} == {"rx", "tx"}]
    return {"file": path, "cells_added": adds, "rx_tx_overlaps": overlaps,
            "conflict_log_lines": conflicts,
            "allocations": allocs, "partial_allocations": partial, "relays": len(relays),
            "adds_while_rx_and_tx_active": simultaneous}


if __name__ == "__main__":
    res = [check(p) for p in sys.argv[1:]]
    for r in res:
        print(r)
    sys.exit(any(r["rx_tx_overlaps"] or r["conflict_log_lines"] for r in res))
