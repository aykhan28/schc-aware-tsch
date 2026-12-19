#!/usr/bin/env python3
"""Summary statistics and significance tests for the Phase 3 matrix.

Input:  analysis/results/runs.csv (one row per run, see extract_matrix.py)
Output in analysis/results/:
  summary.csv           mean, SD, median, p95 and 95 % CI over the independent seeds
  significance.csv      SCHC-aware vs. every other variant, independent seeds
  seed_sensitivity.csv  same comparisons for four seed sets, side by side

Seed sets:
  independent  seeds 3-20, primary result. Seeds 1-2 shared topologies with the
               pilot runs used for tuning and are excluded.
  all          seeds 1-20
  phase3       seeds 1-10, the set first published
  new          seeds 11-20, run after all parameters and tests were fixed
Scenarios without seeds 11-20 use the seeds they have.

The 95 % CI of the mean uses Student's t with n - 1 degrees of freedom. Seeds
share topologies across schedulers, so besides the unpaired Mann-Whitney U and
Welch tests the paired Wilcoxon signed-rank test is given. Holm's (family-wise
error) and Benjamini-Hochberg's (false discovery rate) corrections are applied
per test and seed set, over all rows of the set. The test family (TESTED x
scenarios x baselines) is the one defined before seeds 11-20 were run.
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
SEED_SETS = {"independent": range(3, 21), "all": range(1, 21),
             "phase3": range(1, 11), "new": range(11, 21)}
TESTS = ("mann_whitney", "welch", "wilcoxon_paired")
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


def bh(p):
    return stats.false_discovery_control(np.asarray(p, float), method="bh")


def summarize(df):
    rows = []
    for key, g in df.groupby(KEYS):
        for m in METRICS:
            v = g[m].dropna()
            if v.empty:
                continue
            h = ci95(v)
            rows.append(dict(zip(KEYS, key), metric=m, n=len(v), mean=v.mean(), sd=v.std(ddof=1),
                             median=v.median(), p95=v.quantile(0.95), ci95_half=h,
                             ci95_low=v.mean() - h, ci95_high=v.mean() + h))
    return pd.DataFrame(rows)


def compare(df):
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
                              "n": len(a), "mean_schc_aware": a.mean(), "mean_baseline": b.mean(),
                              "change_pct": 100 * (a.mean() / b.mean() - 1) if b.mean() else np.nan,
                              "paired_diff": d.mean(), "paired_diff_ci95_half": ci95(d),
                              "p_mann_whitney": mwu, "p_welch": welch, "p_wilcoxon_paired": wil})
    t = pd.DataFrame(tests)
    for k in TESTS:
        t[f"p_{k}_holm"] = holm(t[f"p_{k}"])
        t[f"p_{k}_bh"] = bh(t[f"p_{k}"])
    t["significant_5pct"] = t.p_mann_whitney_holm < 0.05
    return t


def main():
    df = pd.read_csv(RES + "runs.csv")
    sets = {k: df[df.seed.isin(v)] for k, v in SEED_SETS.items() if df.seed.isin(v).any()}
    summary = summarize(sets["independent"])
    summary.to_csv(RES + "summary.csv", index=False, float_format="%.6g")
    tests = {k: compare(d) for k, d in sets.items()}
    tests["independent"].to_csv(RES + "significance.csv", index=False, float_format="%.4g")

    cols = ["nodes", "profile", "baseline", "metric"]
    parts = []
    for k, t in tests.items():
        u = t[cols + ["n", "mean_schc_aware", "mean_baseline", "paired_diff",
                      "paired_diff_ci95_half", "p_mann_whitney", "p_mann_whitney_holm",
                      "p_mann_whitney_bh", "p_wilcoxon_paired", "p_wilcoxon_paired_holm"]].copy()
        sm = summarize(sets[k]).set_index(KEYS + ["metric"]).ci95_half
        u.insert(7, "ci95_half_schc_aware",
                 [sm[(r.nodes, r.profile, "schc_aware", r.metric)] for r in u.itertuples()])
        u.insert(8, "ci95_half_baseline",
                 [sm[(r.nodes, r.profile, r.baseline, r.metric)] for r in u.itertuples()])
        u.insert(4, "seed_set", k)
        parts.append(u)
    pd.concat(parts).sort_values(cols, kind="stable").to_csv(
        RES + "seed_sensitivity.csv", index=False, float_format="%.4g")
    for k, t in tests.items():
        print(f"{k}: {len(t)} tests, significant: Holm {int(t.significant_5pct.sum())}, "
              f"BH {int((t.p_mann_whitney_bh < 0.05).sum())}")


if __name__ == "__main__":
    main()
