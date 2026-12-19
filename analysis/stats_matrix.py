#!/usr/bin/env python3
"""Summary statistics and significance tests for the Phase 3 matrix.

Input:  analysis/results/runs.csv (one row per run, see extract_matrix.py)
Output: analysis/results/summary.csv       mean, SD, median, p95 and 95 % CI over seeds
        analysis/results/significance.csv  SCHC-aware vs. every other variant

The 95 % CI of the mean uses Student's t with n - 1 degrees of freedom. Seeds
share topologies across schedulers, so besides the unpaired Mann-Whitney U and
Welch tests the paired Wilcoxon signed-rank test is given. Holm's correction is
applied to the Mann-Whitney p-values over all rows of the table.
"""
import numpy as np
import pandas as pd
from scipy import stats

RES = "analysis/results/"
KEYS = ["nodes", "profile", "scheduler"]
METRICS = [
    "tel_delivery", "bulk_delivery", "tel_pdr", "bulk_pdr", "noack_success", "aoe_success",
    "tel_lat_mean_ms", "tel_lat_p95_ms", "bulk_lat_mean_ms", "bulk_lat_p95_ms",
    "duty_permil", "duty_tx_permil", "duty_rx_permil", "radio_ms_per_byte",
    "base_cells_per_node", "cell_use", "rx_cell_use", "burst_cell_use",
    "no_route_share", "parent_changes", "aoe_retx",
]
TESTED = ["tel_delivery", "bulk_delivery", "tel_lat_mean_ms", "tel_lat_p95_ms",
          "bulk_lat_mean_ms", "bulk_lat_p95_ms", "duty_permil", "radio_ms_per_byte",
          "rx_cell_use"]


def ci95(v):
    return stats.t.ppf(0.975, len(v) - 1) * v.std(ddof=1) / np.sqrt(len(v)) if len(v) > 1 else np.nan


def holm(p):
    p = np.asarray(p, float)
    order = np.argsort(p)
    adj = np.maximum.accumulate((len(p) - np.arange(len(p))) * p[order])
    out = np.empty_like(adj)
    out[order] = np.minimum(adj, 1)
    return out


def main():
    df = pd.read_csv(RES + "runs.csv")
    rows = []
    for key, g in df.groupby(KEYS):
        for m in METRICS:
            v = g[m].dropna() if m in g else pd.Series(dtype=float)
            if v.empty:
                continue
            h = ci95(v)
            rows.append(dict(zip(KEYS, key), metric=m, n=len(v), mean=v.mean(), sd=v.std(ddof=1),
                             median=v.median(), p95=v.quantile(0.95), ci95_half=h,
                             ci95_low=v.mean() - h, ci95_high=v.mean() + h))
    pd.DataFrame(rows).to_csv(RES + "summary.csv", index=False, float_format="%.6g")

    tests = []
    for (n, prof), g in df.groupby(["nodes", "profile"]):
        piv = g.set_index(["scheduler", "seed"])
        sa = piv.loc["schc_aware"]
        for other in [s for s in g.scheduler.unique() if s != "schc_aware"]:
            ot = piv.loc[other]
            for m in TESTED:
                a, b = sa[m].dropna(), ot[m].dropna()
                if len(a) < 3 or len(b) < 3:
                    continue
                both = a.index.intersection(b.index)
                d = a[both] - b[both]
                if np.allclose(d, 0):
                    mwu = welch = wil = 1.0
                else:
                    mwu = stats.mannwhitneyu(a, b, alternative="two-sided").pvalue
                    welch = stats.ttest_ind(a, b, equal_var=False).pvalue
                    wil = stats.wilcoxon(d).pvalue
                tests.append({"nodes": n, "profile": prof, "baseline": other, "metric": m,
                              "mean_schc_aware": a.mean(), "mean_baseline": b.mean(),
                              "change_pct": 100 * (a.mean() / b.mean() - 1) if b.mean() else np.nan,
                              "paired_diff": d.mean(), "paired_diff_ci95_half": ci95(d),
                              "p_mann_whitney": mwu, "p_welch": welch, "p_wilcoxon_paired": wil})
    t = pd.DataFrame(tests)
    t["p_mann_whitney_holm"] = holm(t.p_mann_whitney)
    t["significant_5pct"] = t.p_mann_whitney_holm < 0.05
    t.to_csv(RES + "significance.csv", index=False, float_format="%.4g")
    print(f"{len(rows)} summary rows, {len(t)} tests, {int(t.significant_5pct.sum())} significant")


if __name__ == "__main__":
    main()
