#!/usr/bin/env python3
"""Paper figures for the Phase 3 matrix (PNG and PDF in analysis/figures/).

Points and bars are means over the independent seeds (3-20, see
stats_matrix.py), error bars are 95 % confidence intervals
(analysis/results/summary.csv). Each scheduler keeps its color and marker in
every figure.
"""
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import pandas as pd

from stats_matrix import SEED_SETS

RES, FIG = Path("analysis/results"), Path("analysis/figures")
INK, INK2, GRID = "#191919", "#666666", "#e6e6e6"
SCHED = {  # fixed order; color + marker identify the scheduler
    "schc_aware": ("SCHC-aware", "#257de0", "o"),
    "msf": ("MSF", "#f47230", "s"),
    "orchestra": ("Orchestra (17 slots)", "#00b894", "^"),
    "orchestra7": ("Orchestra (7 slots)", "#f2a600", "D"),
}
PROFILES = [("telemetry", "Telemetry only"), ("mixed", "Mixed"), ("burst", "Burst-heavy")]
SIZES = [10, 20, 30]

plt.rcParams.update({
    "font.size": 9, "font.family": "DejaVu Sans", "text.color": INK, "axes.labelcolor": INK2,
    "xtick.color": INK2, "ytick.color": INK2, "axes.edgecolor": "#bbbbbb",
    "axes.spines.top": False, "axes.spines.right": False, "axes.grid": True,
    "axes.grid.axis": "y", "grid.color": GRID, "grid.linewidth": 0.7, "axes.axisbelow": True,
    "axes.titlesize": 9.5, "axes.titleweight": "bold", "axes.titlelocation": "left",
    "legend.frameon": False, "savefig.bbox": "tight", "savefig.dpi": 300, "pdf.fonttype": 42,
})


class Data:
    def __init__(self):
        self.s = pd.read_csv(RES / "summary.csv").set_index(["nodes", "profile", "scheduler", "metric"])

    def get(self, n, prof, sched, metric):
        k = (n, prof, sched, metric)
        if k not in self.s.index:
            return float("nan"), 0.0
        r = self.s.loc[k]
        return r["mean"], r["ci95_half"]


def scale_lines(ax, d, metric, factor=1.0):
    for i, (s, (label, color, marker)) in enumerate(SCHED.items()):
        pts = [d.get(n, "mixed", s, metric) for n in SIZES]
        x = [n + (i - 1.5) * 0.45 for n in SIZES]      # dodge overlapping error bars
        ax.errorbar(x, [p[0] * factor for p in pts], yerr=[p[1] * factor for p in pts],
                    color=color, marker=marker, ms=6, lw=2, capsize=3, elinewidth=1.2,
                    mec="white", mew=0.8, label=label)
    ax.set_xticks(SIZES)
    ax.set_xlim(7.5, 32.5)
    ax.set_xlabel("Network size (nodes)")


def bars(ax, d, groups, metric, factor=1.0, fmt=None):
    """groups: [(nodes, profile, label)]."""
    w = 0.2
    for i, (s, (label, color, _)) in enumerate(SCHED.items()):
        pts = [d.get(n, p, s, metric) for n, p, _ in groups]
        x = [g + (i - 1.5) * w for g in range(len(groups))]
        ax.bar(x, [p[0] * factor for p in pts], w * 0.9, color=color, label=label,
               yerr=[p[1] * factor for p in pts], error_kw={"elinewidth": 1, "ecolor": INK, "capsize": 2})
        if fmt:
            for xi, (m, h) in zip(x, pts):
                if m == m:
                    ax.annotate(fmt.format(m * factor), (xi, (m + h) * factor), xytext=(0, 2),
                                textcoords="offset points", ha="center", fontsize=6, color=INK2)
    ax.set_xticks(range(len(groups)), [g[2] for g in groups])


def finish(fig, axes, name):
    handles, labels = axes[0].get_legend_handles_labels()
    fig.tight_layout()
    fig.legend(handles, labels, loc="lower center", bbox_to_anchor=(0.5, 1.0), ncol=len(labels))
    for ext in ("png", "pdf"):
        fig.savefig(FIG / f"{name}.{ext}")
    plt.close(fig)


def main():
    FIG.mkdir(parents=True, exist_ok=True)
    d = Data()

    # 1. Delivery vs. network size
    fig, ax = plt.subplots(1, 2, figsize=(7.2, 2.9), sharey=True)
    for a, m, t in zip(ax, ("tel_delivery", "bulk_delivery"),
                       ("Telemetry (16 B, 1 frame)", "Bulk (400 B, 9 fragments)")):
        scale_lines(a, d, m, 100)
        a.set_title(t)
        a.set_ylim(0, 105)
    ax[0].set_ylabel("Delivered / generated (%)")
    finish(fig, ax, "fig1_pdr_vs_size")

    # 2. End-to-end latency vs. network size
    fig, ax = plt.subplots(1, 3, figsize=(9.6, 2.9))
    for a, m, t in zip(ax, ("tel_lat_mean_ms", "bulk_lat_mean_ms", "bulk_lat_p95_ms"),
                       ("Telemetry, mean", "Bulk, mean", "Bulk, 95th percentile")):
        scale_lines(a, d, m, 1e-3)
        a.set_title(t)
        a.set_ylim(bottom=0)
    ax[0].set_ylabel("End-to-end latency (s)")
    finish(fig, ax, "fig2_latency")

    # 3. Radio duty cycle and radio time per delivered byte
    fig, ax = plt.subplots(1, 2, figsize=(7.2, 2.9))
    scale_lines(ax[0], d, "duty_permil")
    ax[0].set_title("Radio duty cycle (Tx + Rx)")
    ax[0].set_ylabel("Radio on (‰ of time)")
    scale_lines(ax[1], d, "radio_ms_per_byte")
    ax[1].set_title("Radio time per delivered byte")
    ax[1].set_ylabel("Radio on (ms per byte)")
    for a in ax:
        a.set_ylim(bottom=0)
    finish(fig, ax, "fig3_duty_cycle")

    # 4. Cell use and life cycle of ephemeral cells
    runs = pd.read_csv(RES / "runs.csv")
    sa = runs[(runs.scheduler == "schc_aware") & runs.seed.isin(SEED_SETS["independent"])]
    fig, ax = plt.subplots(1, 2, figsize=(8.6, 3.1), gridspec_kw={"width_ratios": [1.25, 1]})
    bars(ax[0], d, [(n, "mixed", f"{n} nodes") for n in SIZES], "rx_cell_use", 100, "{:.0f}")
    ax[0].set_title("Use of scheduled unicast RX cells (mixed)")
    ax[0].set_ylabel("RX cells with a received frame (%)")
    free = [("done", "TX: last fragment sent"), ("last", "RX: last fragment received"),
            ("idle", "RX: idle time-out"), ("deaf", "TX: receiver not listening"),
            ("lifetime", "Lifetime bound")]
    tot = sum(sa[f"sa_free_{k}"].sum() for k, _ in free)
    vals = [100 * sa[f"sa_free_{k}"].sum() / tot for k, _ in free]
    y = range(len(free))[::-1]
    ax[1].barh(list(y), vals, 0.6, color=SCHED["schc_aware"][1])
    for yi, v in zip(y, vals):
        ax[1].annotate(f"{v:.1f} %", (v, yi), xytext=(3, 0), textcoords="offset points",
                       va="center", fontsize=8, color=INK)
    ax[1].set_yticks(list(y), [l for _, l in free])
    ax[1].grid(axis="y", visible=False)
    ax[1].grid(axis="x", visible=True)
    ax[1].set_xlim(0, max(vals) * 1.2)
    leaked = int(sa.sa_stale_alloc_at_end.sum() + sa.sa_cells_at_end_without_alloc.sum())
    ax[1].set_title(f"How ephemeral cells are released\n({int(tot):,} releases, {leaked} leaked)")
    ax[1].set_xlabel("Share of releases (%)")
    finish(fig, ax, "fig4_cell_use")

    # 5. Sensitivity to the traffic profile (20 nodes)
    fig, ax = plt.subplots(2, 2, figsize=(7.6, 5.2))
    ax = ax.ravel()
    groups = [(20, p, label) for p, label in PROFILES]
    for a, m, t, f, y in (
            (ax[0], "tel_delivery", "Telemetry delivery", 100, "Delivered / generated (%)"),
            (ax[1], "tel_lat_mean_ms", "Telemetry latency, mean", 1e-3, "Latency (s)"),
            (ax[2], "duty_permil", "Radio duty cycle", 1, "Radio on (‰ of time)")):
        bars(a, d, groups, m, f, "{:.0f}" if f != 1e-3 else "{:.1f}")
        a.set_title(t)
        a.set_ylabel(y)
    bars(ax[3], d, groups[1:], "bulk_lat_mean_ms", 1e-3, "{:.1f}")
    ax[3].set_title("Bulk latency, mean")
    ax[3].set_ylabel("Latency (s)")
    finish(fig, ax, "fig5_traffic_profiles")
    print("figures written to", FIG)


if __name__ == "__main__":
    main()
