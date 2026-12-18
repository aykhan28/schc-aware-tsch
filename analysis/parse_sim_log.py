#!/usr/bin/env python3
"""Extract SCHC-aware TSCH metrics from a Cooja ScriptRunner log.

Input lines: "<sim_time_us>\\tID:<id>\\t<message>" (see simulations/*/run_*.sh).

Metrics per run:
  * PDR and end-to-end latency per traffic type (telemetry / bulk), matching
    "APP TX" at the sender with "APP RX" at the sink by (src, type, seq).
    Datagrams sent in the last --grace seconds are excluded.
  * SCHC F/R: frames per datagram, reassembly success per F/R mode,
    sender-side session results (SCHC DONE), receiver failures (SCHC RXFAIL).
  * Radio duty cycle from simple-energest (Radio Tx/Rx/total), averaged over
    non-root nodes, using only energest periods that start after the node
    joined (first APP TX; root: boot) and with index >= --warmup-periods.
    Pre-join periods are dominated by TSCH scanning (radio always on).
  * Cells: last CELLS dump per node and slotframe, TSCH per-slot TX/RX
    activity per slotframe, SCHC-aware ephemeral cell statistics, MSF/6P
    events.

Usage:
  parse_sim_log.py LOG [--json OUT]
  parse_sim_log.py LOG1 LOG2 ... --table          (compact comparison table)
"""
import argparse
import json
import re
import statistics
from collections import defaultdict

LINE = re.compile(r"^(\d+)\tID:(\d+)\t(.*)$")
APP_TX = re.compile(r"APP TX type=(\w+) seq=(\d+) len=(\d+) frames=(-?\d+)(?: mode=(\w+))?")
APP_RX = re.compile(r"APP RX src=(\d+) type=(\w+) seq=(\d+) len=(\d+) frags=(\d+) rule=(\d+) ok=(\d)")
APP_BUSY = re.compile(r"APP BUSY type=(\w+)")
SCHC_DONE = re.compile(r"SCHC DONE dtag=\d+ mode=(\w+) ok=(\d) frames=(\d+) retx=(\d+)")
SCHC_RXFAIL = re.compile(r"SCHC RXFAIL")
CELLS = re.compile(r"CELLS sf=(\d+) size=(\d+) links=(\d+) tx=(\d+) rx=(\d+) shared=(\d+)")
SLOT = re.compile(r"TSCH-LOG.*\{asn \S+ link\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+) ch\s+\d+\} "
                  r"(\S+) (tx|rx) ")
PERIOD = re.compile(r"Energest.*Period summary #(\d+)")
RADIO = re.compile(r"Energest.*(Radio Tx|Radio Rx|Radio total)\s*:\s*(\d+)/\s*(\d+)")
SA_ALLOC = re.compile(r"SA ALLOC role=(tx|rx) peer=(\d+) frames=(\d+) cells=(\d+)/(\d+)")
SA_ACTIVE = re.compile(r"SA ACTIVE peer=(\d+) cells=(\d+)/(\d+) wait_ms=(\d+)")
SA_FREE = re.compile(r"SA FREE role=(tx|rx) peer=(\d+) reason=(\w+) cells=(\d+) held_ms=(\d+) used=(\d+)")
MSF_EVT = re.compile(r"MSF (ADD ok role=tx|ADD ok role=rx|DEL ok role=tx|CLEAR req|TIMEOUT|GC|ADD req)")
SIXP_ERR = re.compile(r"\[ERR : 6top")
ERR = re.compile(r"\[ERR ")

SA_SLOTFRAME_LENGTH = 23
SLOT_MS = 10.0


def pct(values, q):
    if not values:
        return None
    s = sorted(values)
    return s[min(len(s) - 1, int(round(q * (len(s) - 1))))]


def summary(values):
    if not values:
        return {"n": 0, "mean": None, "median": None, "p95": None, "max": None}
    return {"n": len(values), "mean": round(statistics.mean(values), 1),
            "median": round(statistics.median(values), 1),
            "p95": round(pct(values, 0.95), 1), "max": round(max(values), 1)}


def parse(path, root_id=1, grace_s=15.0, warmup_periods=1):
    tx, rx = {}, {}
    tx_mode, tx_frames = {}, {}
    busy = 0
    done = defaultdict(lambda: {"ok": 0, "fail": 0, "frames": 0, "retx": 0})
    rxfail = 0
    cells = {}
    slot_use = defaultdict(lambda: defaultdict(int))
    period = {}
    period_len_us = {}
    joined = {root_id: 0}
    radio_raw = []  # (node, period, period_end_us, kind, on, total)
    sa_alloc = defaultdict(int)
    sa_free = []
    sa_wait = []
    msf = defaultdict(int)
    sixp_err = 0
    errors = 0
    end_us = 0

    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            m = LINE.match(raw.rstrip("\n"))
            if not m:
                continue
            t, node, msg = int(m.group(1)), int(m.group(2)), m.group(3)
            end_us = max(end_us, t)
            if ERR.search(msg):
                errors += 1
                if SIXP_ERR.search(msg):
                    sixp_err += 1
            if (g := APP_TX.search(msg)):
                joined.setdefault(node, t)
                key = (node, g.group(1), int(g.group(2)))
                tx[key] = t
                tx_frames[key] = int(g.group(4))
                tx_mode[key] = g.group(5) or "none"
            elif (g := APP_RX.search(msg)) and node == root_id:
                key = (int(g.group(1)), g.group(2), int(g.group(3)))
                if g.group(7) == "1":
                    rx.setdefault(key, t)
            elif APP_BUSY.search(msg):
                busy += 1
            elif (g := SCHC_DONE.search(msg)):
                d = done[g.group(1)]
                d["ok" if g.group(2) == "1" else "fail"] += 1
                d["frames"] += int(g.group(3))
                d["retx"] += int(g.group(4))
            elif SCHC_RXFAIL.search(msg):
                rxfail += 1
            elif (g := CELLS.search(msg)):
                cells[(node, int(g.group(1)))] = {
                    "size": int(g.group(2)), "links": int(g.group(3)), "tx": int(g.group(4)),
                    "rx": int(g.group(5)), "shared": int(g.group(6))}
            elif (g := SLOT.search(msg)):
                slot_use[int(g.group(1))][g.group(7)] += 1
            elif (g := PERIOD.search(msg)):
                period[node] = int(g.group(1))
            elif (g := RADIO.search(msg)):
                radio_raw.append((node, period.get(node, 0), t, g.group(1),
                                  int(g.group(2)), int(g.group(3))))
            elif (g := SA_ALLOC.search(msg)):
                sa_alloc[g.group(1)] += 1
            elif (g := SA_ACTIVE.search(msg)):
                sa_wait.append(int(g.group(4)))
            elif (g := SA_FREE.search(msg)):
                sa_free.append({"role": g.group(1), "reason": g.group(3), "cells": int(g.group(4)),
                                "held_ms": int(g.group(5)), "used": int(g.group(6))})
            elif (g := MSF_EVT.search(msg)):
                msf[g.group(1).replace(" ", "_").replace("=", "_")] += 1

    cutoff = end_us - grace_s * 1e6
    res = {"file": path, "sim_end_s": round(end_us / 1e6, 1), "grace_s": grace_s,
           "traffic": {}, "schc": {}, "radio_duty_cycle_permil": {}, "cells": {},
           "errors": {"err_lines": errors, "sixp_err_lines": sixp_err}}

    for typ in ("tel", "bulk"):
        elig = {k: v for k, v in tx.items() if k[1] == typ and v <= cutoff}
        got = [k for k in elig if k in rx]
        lat = [(rx[k] - elig[k]) / 1000.0 for k in got]
        res["traffic"][typ] = {
            "sent": len(elig), "delivered": len(got),
            "pdr": round(len(got) / len(elig), 4) if elig else None,
            "latency_ms": summary(lat),
        }

    # SCHC F/R: reassembly success per mode (sink view) and sender sessions.
    per_mode = {}
    for mode in ("noack", "aoe"):
        elig = [k for k, v in tx.items() if k[1] == "bulk" and v <= cutoff and tx_mode[k] == mode]
        ok = [k for k in elig if k in rx]
        frames = [tx_frames[k] for k in elig]
        per_mode[mode] = {"datagrams": len(elig), "reassembled": len(ok),
                          "success": round(len(ok) / len(elig), 4) if elig else None,
                          "frames_per_datagram": round(statistics.mean(frames), 2) if frames else None}
    res["schc"] = {"fr_modes": per_mode, "sender_sessions": dict(done),
                   "rx_failures": rxfail, "busy_skips": busy}

    # Radio duty cycle (steady state, non-root average and per node).
    radio = defaultdict(lambda: defaultdict(lambda: [0, 0]))
    for node, per, t_end, kind, on, total in radio_raw:
        if per < warmup_periods or node not in joined or t_end - total < joined[node]:
            continue
        acc = radio[node][kind]
        acc[0] += on
        acc[1] += total
    per_node = {}
    for node, d in sorted(radio.items()):
        per_node[node] = {k.split()[-1].lower(): round(1000 * v[0] / v[1], 2) for k, v in d.items() if v[1]}
    nonroot = [v["total"] for n, v in per_node.items() if n != root_id and "total" in v]
    res["radio_duty_cycle_permil"] = {
        "nonroot_mean_total": round(statistics.mean(nonroot), 2) if nonroot else None,
        "nonroot_mean_tx": round(statistics.mean([v["tx"] for n, v in per_node.items()
                                                  if n != root_id and "tx" in v]), 3) if nonroot else None,
        "nonroot_mean_rx": round(statistics.mean([v["rx"] for n, v in per_node.items()
                                                  if n != root_id and "rx" in v]), 2) if nonroot else None,
        "warmup_periods_excluded": warmup_periods,
        "join_time_s": {n: round(t / 1e6, 1) for n, t in sorted(joined.items())},
        "per_node": per_node,
    }

    # Cells: last dump per node/slotframe, mean per non-root node.
    last = defaultdict(dict)
    for (node, sf), c in sorted(cells.items()):
        last[node][sf] = c
    sfs = sorted({sf for (_, sf) in cells})
    mean_links = {}
    for sf in sfs:
        vals = [last[n][sf]["links"] for n in last if n != root_id and sf in last[n]]
        mean_links[f"sf{sf}"] = round(statistics.mean(vals), 2) if vals else 0
    total_links = [sum(c["links"] for c in last[n].values()) for n in last if n != root_id]
    eph_opps = sum(f["cells"] * f["held_ms"] / (SA_SLOTFRAME_LENGTH * SLOT_MS) for f in sa_free)
    eph_used = sum(f["used"] for f in sa_free if f["role"] == "tx")
    res["cells"] = {
        "mean_links_nonroot_last_dump": round(statistics.mean(total_links), 2) if total_links else None,
        "mean_links_per_slotframe": mean_links,
        "slot_activity_per_slotframe": {f"sf{k}": dict(v) for k, v in sorted(slot_use.items())},
        "schc_aware": {
            "alloc_tx": sa_alloc.get("tx", 0), "alloc_rx": sa_alloc.get("rx", 0),
            "activation_wait_ms": summary(sa_wait),
            "free_reasons": dict(sorted(defaultdict(int, {r: sum(1 for f in sa_free if f["reason"] == r)
                                                          for r in {f["reason"] for f in sa_free}}).items())),
            "mean_cells_per_alloc": round(statistics.mean([f["cells"] for f in sa_free]), 2) if sa_free else None,
            "mean_hold_ms": round(statistics.mean([f["held_ms"] for f in sa_free]), 1) if sa_free else None,
            "tx_cell_opportunities": round(sum(f["cells"] * f["held_ms"] / (SA_SLOTFRAME_LENGTH * SLOT_MS)
                                               for f in sa_free if f["role"] == "tx"), 1),
            "tx_frames_acked_while_active": eph_used,
            "all_cell_opportunities": round(eph_opps, 1),
        },
        "msf_6p": dict(msf),
    }
    return res


def table(results):
    cols = [
        ("run", lambda r: r["file"].split("/")[-1].replace(".log", "")),
        ("telPDR", lambda r: r["traffic"]["tel"]["pdr"]),
        ("tel_ms", lambda r: r["traffic"]["tel"]["latency_ms"]["mean"]),
        ("bulkPDR", lambda r: r["traffic"]["bulk"]["pdr"]),
        ("bulk_ms", lambda r: r["traffic"]["bulk"]["latency_ms"]["mean"]),
        ("bulk_p95", lambda r: r["traffic"]["bulk"]["latency_ms"]["p95"]),
        ("noack", lambda r: r["schc"]["fr_modes"]["noack"]["success"]),
        ("aoe", lambda r: r["schc"]["fr_modes"]["aoe"]["success"]),
        ("retx", lambda r: sum(v["retx"] for v in r["schc"]["sender_sessions"].values())),
        ("dc_tot", lambda r: r["radio_duty_cycle_permil"]["nonroot_mean_total"]),
        ("dc_tx", lambda r: r["radio_duty_cycle_permil"]["nonroot_mean_tx"]),
        ("cells", lambda r: r["cells"]["mean_links_nonroot_last_dump"]),
        ("SA_tx", lambda r: r["cells"]["schc_aware"]["alloc_tx"]),
        ("errs", lambda r: r["errors"]["err_lines"]),
    ]
    widths = [max(len(c[0]), 12 if c[0] == "run" else 8) for c in cols]
    print(" ".join(c[0].ljust(w) for c, w in zip(cols, widths)))
    for r in results:
        row = []
        for (name, fn), w in zip(cols, widths):
            v = fn(r)
            row.append(("-" if v is None else str(v)).ljust(w))
        print(" ".join(row))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--root", type=int, default=1)
    ap.add_argument("--grace", type=float, default=15.0)
    ap.add_argument("--warmup-periods", type=int, default=1)
    ap.add_argument("--json", help="write the (list of) result(s) to this file")
    ap.add_argument("--table", action="store_true", help="print a comparison table")
    args = ap.parse_args()
    results = [parse(p, args.root, args.grace, args.warmup_periods) for p in args.logs]
    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump(results if len(results) > 1 else results[0], f, indent=1)
            f.write("\n")
    if args.table:
        table(results)
    elif not args.json:
        print(json.dumps(results if len(results) > 1 else results[0], indent=1))


if __name__ == "__main__":
    main()
