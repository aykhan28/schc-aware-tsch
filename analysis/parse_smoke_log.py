#!/usr/bin/env python3
"""Extract baseline metrics from a Cooja smoke-test log.

Input: the ScriptRunner log written by simulations/baseline_smoke/run_smoke.sh,
one line per mote output: "<sim_time_us>\\tID:<id>\\t<message>".

Metrics:
  * PDR            - APP TX (senders) matched with APP RX (root) by (src, seq)
  * Latency        - end-to-end delay from Cooja's global simulation clock
  * Energy         - simple-energest Radio Tx/Rx/total permil (radio duty cycle)
  * Cell alloc/use - last "CELLS" dump per node/slotframe and TSCH per-slot
                     TX/RX activity per slotframe

Usage: python analysis/parse_smoke_log.py logs/smoke_orchestra.log [--json out.json]
"""
import argparse
import json
import re
import statistics
from collections import defaultdict

LINE = re.compile(r"^(\d+)\tID:(\d+)\t(.*)$")
APP_TX = re.compile(r"APP TX seq=(\d+)")
APP_RX = re.compile(r"APP RX src=(\d+) seq=(\d+)")
CELLS = re.compile(r"CELLS sf=(\d+) size=(\d+) links=(\d+) tx=(\d+) rx=(\d+) shared=(\d+)")
SLOT = re.compile(r"TSCH-LOG.*\{asn \S+ link\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+) ch\s+\d+\} "
                  r"(\S+) (tx|rx) ")
ENERGEST = re.compile(r"Energest.*(Radio Tx|Radio Rx|Radio total)\s*:\s*(\d+)/\s*(\d+)")
SIXP = re.compile(r"SIXP ADD request")
NOTJOINED = re.compile(r"APP NOTJOINED")


def parse(path, root_id=1, grace_s=5.0):
    tx, rx = {}, {}
    cells = {}
    slot_use = defaultdict(lambda: defaultdict(int))
    radio = defaultdict(lambda: defaultdict(lambda: [0, 0]))
    sixp_requests = 0
    not_joined = 0
    end_us = 0

    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            m = LINE.match(raw.rstrip("\n"))
            if not m:
                continue
            t, node, msg = int(m.group(1)), int(m.group(2)), m.group(3)
            end_us = max(end_us, t)
            if (g := APP_TX.search(msg)):
                tx[(node, int(g.group(1)))] = t
            elif (g := APP_RX.search(msg)) and node == root_id:
                rx.setdefault((int(g.group(1)), int(g.group(2))), t)
            elif (g := CELLS.search(msg)):
                cells[(node, int(g.group(1)))] = dict(
                    size=int(g.group(2)), links=int(g.group(3)), tx=int(g.group(4)),
                    rx=int(g.group(5)), shared=int(g.group(6)))
            elif (g := SLOT.search(msg)):
                slot_use[node][f"sf{g.group(1)}_{g.group(7)}"] += 1
            elif (g := ENERGEST.search(msg)):
                acc = radio[node][g.group(1)]
                acc[0] += int(g.group(2))
                acc[1] += int(g.group(3))
            elif SIXP.search(msg):
                sixp_requests += 1
            elif NOTJOINED.search(msg):
                not_joined += 1

    # Packets sent in the last `grace_s` seconds cannot be delivered before the end.
    cutoff = end_us - grace_s * 1e6
    eligible = {k: t for k, t in tx.items() if t <= cutoff}
    delivered = [k for k in eligible if k in rx]
    lat_ms = [(rx[k] - eligible[k]) / 1000.0 for k in delivered]

    per_node_pdr = {}
    for node in sorted({k[0] for k in eligible}):
        sent = [k for k in eligible if k[0] == node]
        per_node_pdr[node] = round(sum(k in rx for k in sent) / len(sent), 4)

    duty = {}
    for node, d in sorted(radio.items()):
        duty[node] = {k.lower().replace(" ", "_") + "_permil": round(1000 * v[0] / v[1], 2)
                      for k, v in d.items() if v[1]}

    last_cells = defaultdict(dict)
    for (node, sf), c in sorted(cells.items()):
        last_cells[node][f"sf{sf}"] = c

    return {
        "file": path,
        "sim_end_s": round(end_us / 1e6, 1),
        "pdr": {
            "sent": len(eligible), "delivered": len(delivered),
            "pdr": round(len(delivered) / len(eligible), 4) if eligible else None,
            "per_node": per_node_pdr, "not_joined_attempts": not_joined,
        },
        "latency_ms": {
            "n": len(lat_ms),
            "mean": round(statistics.mean(lat_ms), 1) if lat_ms else None,
            "median": round(statistics.median(lat_ms), 1) if lat_ms else None,
            "max": round(max(lat_ms), 1) if lat_ms else None,
        },
        "radio_duty_cycle": duty,
        "cells_allocated_last": dict(last_cells),
        "cell_activity_tsch_log": {n: dict(v) for n, v in sorted(slot_use.items())},
        "sixp_add_requests": sixp_requests,
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("log")
    ap.add_argument("--root", type=int, default=1)
    ap.add_argument("--json", help="write the result to this file")
    args = ap.parse_args()
    res = parse(args.log, root_id=args.root)
    out = json.dumps(res, indent=1)
    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            f.write(out + "\n")
    else:
        print(out)


if __name__ == "__main__":
    main()
