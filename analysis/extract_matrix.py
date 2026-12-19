#!/usr/bin/env python3
"""Reduce every Phase 3 matrix log to one CSV row of metrics.

  extract_matrix.py [--logs logs/phase3_matrix] [--out analysis/results/runs.csv]

Window: the first WARMUP_S seconds are excluded from every metric. Datagrams
generated in the last GRACE_S seconds are excluded from traffic metrics, so
that late deliveries are not cut off by the end of the simulation.

Delivery is reported in two ways:
  *_pdr       delivered / handed to SCHC by the application;
  *_delivery  delivered / generated. Also counts datagrams generated while the
              node had no route or its ACK-on-Error session was still busy.
              This avoids the survivor bias of PDR when nodes lose the network.
"""
import argparse
import multiprocessing as mp
import re
import statistics as st
from collections import defaultdict
from pathlib import Path

import pandas as pd

WARMUP_S = 300
GRACE_S = 60
SLOT_S = 0.010
NAME = re.compile(r"n(\d+)_(\w+?)_(orchestra7|orchestra|msf|schc_aware)_s(\d+)\.log$")
APP_TX = re.compile(r"APP TX type=(\w+) seq=(\d+) len=(\d+) frames=(-?\d+)(?: mode=(\w+))?")
APP_RX = re.compile(r"APP RX src=(\d+) type=(\w+) seq=(\d+) len=\d+ frags=\d+ rule=\d+ ok=(\d)")
APP_SKIP = re.compile(r"APP (NOTJOINED|BUSY) type=(\w+)")
DONE = re.compile(r"SCHC DONE dtag=\d+ mode=aoe ok=(\d) frames=\d+ retx=(\d+)")
SLOT = re.compile(r"\{asn \S+ link\s+(\d+)\s+\d+\s+\d+\s+\d+\s+\d+ ch\s+\d+\} \S+ (tx|rx) ")
CELLS = re.compile(r"CELLS sf=(\d+) size=(\d+) links=(\d+) tx=(\d+) rx=(\d+)")
RADIO = re.compile(r"Radio (Tx|Rx|total)\s*:\s*(\d+)/\s*(\d+)")
SA_ALLOC = re.compile(r"SA ALLOC role=(tx|rx) peer=(\d+) .*?cells=(\d+)/(\d+)")
SA_ACTIVE = re.compile(r"SA ACTIVE peer=\d+ cells=(\d+)/(\d+) wait_ms=(\d+)")
SA_FREE = re.compile(r"SA FREE role=(tx|rx) peer=(\d+) reason=(\w+) cells=(\d+) held_ms=(\d+) used=(\d+)")
LINK = re.compile(r"(add_link|remove_link) sf=2 opt=(\S+) type=\S+ ts=(\d+)")
PAYLOAD = {"tel": 16, "bulk": 400}


def quantile(v, q):
    s = sorted(v)
    pos = q * (len(s) - 1)
    lo = int(pos)
    return s[lo] + (s[min(lo + 1, len(s) - 1)] - s[lo]) * (pos - lo)


def extract(path):
    n, profile, sched, seed = NAME.search(path.name).groups()
    sa = sched == "schc_aware"
    unicast_sf = {1, 2} if sa else {1}
    tx, rx, mode = {}, {}, {}
    skipped = defaultdict(int)
    end = 0.0
    radio = defaultdict(lambda: defaultdict(lambda: [0, 0]))
    used = defaultdict(int)
    dumps = defaultdict(list)                  # (node, sf) -> [(size, links, rx), ...]
    open_alloc, sf2 = {}, defaultdict(dict)    # SCHC-aware replay state
    free = []
    waits = []
    c = defaultdict(int)

    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            p = line.rstrip("\n").split("\t", 2)
            if len(p) != 3 or not p[0].isdigit():
                continue
            t, node, msg = int(p[0]) / 1e6, int(p[1][3:]), p[2]
            end = t
            live = t >= WARMUP_S
            if "TSCH-LOG" in msg:
                if live and (g := SLOT.search(msg)):
                    used[(int(g[1]), g[2])] += 1
                elif "leaving the network" in msg:
                    c["leaves"] += live
                    sf2[node].clear()
                    for k in [k for k in open_alloc if k[0] == node]:
                        del open_alloc[k]
            elif "APP " in msg:
                if g := APP_TX.search(msg):
                    key = (node, g[1], int(g[2]))
                    tx[key], mode[key] = t, g[5]
                elif (g := APP_RX.search(msg)) and g[4] == "1":
                    rx.setdefault((int(g[1]), g[2], int(g[3])), t)
                elif g := APP_SKIP.search(msg):
                    skipped[(t, node, g[2], g[1])] += 1
            elif "Radio " in msg:
                g = RADIO.search(msg)
                # A 60 s energest period counts if it starts after the warm-up.
                if g and node != 1 and t - 60 >= WARMUP_S - 1:
                    radio[node][g[1]][0] += int(g[2])
                    radio[node][g[1]][1] += int(g[3])
            elif "CELLS sf=" in msg:
                if live and (g := CELLS.search(msg)):
                    dumps[(node, int(g[1]))].append((int(g[2]), int(g[3]), int(g[5])))
            elif "update time source" in msg:
                c["parent_changes"] += live
            elif "SCHC DONE" in msg:
                if live and (g := DONE.search(msg)):
                    c["aoe_ok"] += g[1] == "1"
                    c["aoe_abort"] += g[1] == "0"
                    c["aoe_retx"] += int(g[2])
            elif "SCHC RXFAIL" in msg:
                c["rxfail"] += live
            elif sa:
                if g := LINK.search(msg):
                    ts, role = int(g[3]), "tx" if "Tx" in g[2] else "rx"
                    if g[1] == "add_link":
                        c["sa_overlap"] += sf2[node].get(ts, role) != role
                        sf2[node][ts] = role
                    else:
                        sf2[node].pop(ts, None)
                elif g := SA_ALLOC.search(msg):
                    open_alloc[(node, g[1], g[2])] = t
                    c["sa_alloc_" + g[1]] += 1
                    c["sa_partial"] += g[1] == "rx" and int(g[3]) < int(g[4])
                elif g := SA_ACTIVE.search(msg):
                    waits.append(int(g[3]))
                    c["sa_partial"] += int(g[1]) < int(g[2])
                elif g := SA_FREE.search(msg):
                    open_alloc.pop((node, g[1], g[2]), None)
                    c["sa_free_" + g[3]] += 1
                    if live:
                        free.append((g[1], int(g[4]), int(g[5]), int(g[6])))
                elif "SA SF created" in msg:
                    sf2[node].clear()
                    for k in [k for k in open_alloc if k[0] == node]:
                        del open_alloc[k]
                elif "SA CONFLICT" in msg:
                    c["sa_conflict"] += 1
                elif "SA REFUSE" in msg:
                    c["sa_refuse"] += 1

    lo, hi = WARMUP_S, end - GRACE_S
    row = {"nodes": int(n), "profile": profile, "scheduler": sched, "seed": int(seed)}
    delivered_bytes = 0
    generated_all = notjoined_all = 0
    for typ in ("tel", "bulk"):
        elig = [k for k, t in tx.items() if k[1] == typ and lo <= t <= hi]
        got = [k for k in elig if k in rx]
        skip = [s for s in skipped if s[2] == typ and lo <= s[0] <= hi]
        generated = len(elig) + len(skip)
        generated_all += generated
        notjoined_all += sum(s[3] == "NOTJOINED" for s in skip)
        lat = [(rx[k] - tx[k]) * 1000 for k in got]
        delivered_bytes += len(got) * PAYLOAD[typ]
        row[f"{typ}_generated"] = generated
        row[f"{typ}_pdr"] = len(got) / len(elig) if elig else None
        row[f"{typ}_delivery"] = len(got) / generated if generated else None
        row[f"{typ}_lat_mean_ms"] = st.mean(lat) if lat else None
        row[f"{typ}_lat_median_ms"] = st.median(lat) if lat else None
        row[f"{typ}_lat_p95_ms"] = quantile(lat, 0.95) if lat else None
    for m in ("noack", "aoe"):
        elig = [k for k, t in tx.items() if k[1] == "bulk" and mode[k] == m and lo <= t <= hi]
        row[f"{m}_success"] = sum(k in rx for k in elig) / len(elig) if elig else None
    row["no_route_share"] = notjoined_all / generated_all if generated_all else None

    for kind, name in (("total", "duty"), ("Tx", "duty_tx"), ("Rx", "duty_rx")):
        vals = [1000 * r[kind][0] / r[kind][1] for r in radio.values() if r[kind][1]]
        row[f"{name}_permil"] = st.mean(vals) if vals else None
    on_s = sum(r["total"][0] for r in radio.values()) / 1e6
    row["radio_ms_per_byte"] = on_s * 1000 / delivered_bytes if delivered_bytes else None

    # Cell use in unicast slotframes: base cells from the periodic dumps,
    # ephemeral cells from their logged holding time.
    slots = (end - WARMUP_S) / SLOT_S
    opp = opp_rx = cells = 0.0
    for (node, sf), d in dumps.items():
        if sf == 1:
            opp += slots * st.mean(links / size for size, links, _ in d)
            opp_rx += slots * st.mean(r / size for size, _, r in d)
        if node != 1 and sf == 1:
            cells += st.mean(links for _, links, _ in d)
    row["base_cells_per_node"] = cells / (int(n) - 1)
    eph = {r: sum(k * held / (23 * 10.0) for role, k, held, _ in free if role == r)
           for r in ("tx", "rx")}
    opp += eph["tx"] + eph["rx"]
    opp_rx += eph["rx"]
    act = sum(v for (sf, _), v in used.items() if sf in unicast_sf)
    act_rx = sum(v for (sf, r), v in used.items() if sf in unicast_sf and r == "rx")
    row["cell_use"] = act / opp if opp else None
    row["rx_cell_use"] = act_rx / opp_rx if opp_rx else None
    if sa:
        row["burst_cell_use"] = ((used[(2, "tx")] + used[(2, "rx")]) / (eph["tx"] + eph["rx"])
                                 if free else None)
        row["burst_hold_ms"] = st.mean(x[2] for x in free) if free else None
        row["burst_wait_ms"] = st.mean(waits) if waits else None
        row["sa_cells_at_end_without_alloc"] = sum(
            len(v) for k, v in sf2.items() if not any(a[0] == k for a in open_alloc))
        row["sa_stale_alloc_at_end"] = sum(t < end - 60 for t in open_alloc.values())
        for k in ("sa_alloc_tx", "sa_alloc_rx", "sa_free_done", "sa_free_last", "sa_free_idle",
                  "sa_free_deaf", "sa_free_lifetime", "sa_overlap", "sa_conflict", "sa_refuse",
                  "sa_partial"):
            row[k] = c[k]
    for k in ("parent_changes", "leaves", "aoe_ok", "aoe_abort", "aoe_retx", "rxfail"):
        row[k] = c[k]
    row["sim_end_s"] = end
    return row


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--logs", default="logs/phase3_matrix")
    ap.add_argument("--out", default="analysis/results/runs.csv")
    ap.add_argument("--jobs", type=int, default=6)
    args = ap.parse_args()
    paths = sorted(p for p in Path(args.logs).glob("*.log") if NAME.search(p.name))
    with mp.Pool(args.jobs) as pool:
        rows = pool.map(extract, paths, chunksize=1)
    df = pd.DataFrame(rows).sort_values(["nodes", "profile", "scheduler", "seed"])
    df.to_csv(args.out, index=False, float_format="%.6g")
    print(f"{len(df)} runs -> {args.out}")


if __name__ == "__main__":
    main()
