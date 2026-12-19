# Phase 3 Results

320 Cooja runs, 1800 s each, first 300 s excluded, all completed:

- seeds 1-10: 5 scenarios x 4 scheduler variants (200 runs);
- seeds 11-20: the three scenarios with the largest spread between topologies (120 runs).

Unless stated otherwise, results use the **independent seeds 3-20** (N = 18; N = 8, seeds 3-10, for
10 nodes and for telemetry only). Section 2 explains why. The setup is described in
[`architecture.md`](architecture.md), Section 5.

## 1. Summary

- **Bulk latency against MSF:** the SCHC-aware scheduler cuts the mean by 79 %, 57 % and 48 % at 10, 20
  and 30 nodes (mixed traffic), and by 48 % under burst-heavy traffic. All four are significant,
  and the last three are also significant on seeds 11-20 alone. The mean duty cycle is 3-7 % higher.
- **Delivery against MSF: higher on average, but not significant by the primary test** (Mann-Whitney U
  with Holm's correction), not even with 18 seeds. The paired test supports a gain under burst-heavy traffic only:
  +9.4 points for telemetry and +9.8 for bulk. See Section 4.
- **Against Orchestra with a 7-slot unicast period**, it uses 68-74 % less radio time, but latency is
  clearly worse: 2.1 to 3.1 times the mean bulk latency and 6 to 9 times the mean telemetry
  latency in mixed traffic. At 20 nodes (mixed), Orchestra-7 also has the highest mean delivery.
- **Orchestra loses the network under fragment bursts.** In mixed traffic, Orchestra-17 delivers 66 % of
  telemetry at 20 nodes and 32 % at 30; Orchestra-7 drops from 99 % to 69 %. At 30 nodes MSF
  delivers 84 % and the SCHC-aware scheduler 92 %.
- **Telemetry-only traffic:** results are identical to MSF, run by run. Single-frame SCHC packets
  trigger no extra cells, so SCHC awareness costs and gains nothing there.

## 2. Seed Independence & Tuning Bias Elimination

- **Problem.** Parameters were tuned on pilot runs that used the topologies of seeds 1 and 2. These
  two seeds are excluded from all primary results.
- **Frozen code.** Seeds 11-20 ran with unchanged sources, firmware parameters and topology
  generator. The runner checks this with a hash over these files. Only the list of seeds changed.
- **Fixed analysis.** The 126 tests, the metrics and the primary criterion are those of the first
  evaluation (seeds 1-10). The seed sets and the additional corrections were fixed before the new
  results were seen.
- **Remaining caveat.** The decision to add seeds was taken after seeing the results of seeds 1-10.
  Only seeds 11-20 are therefore a fully independent replication. They are reported separately
  in [`seed_sensitivity.csv`](../analysis/results/seed_sensitivity.csv).
- **Sensitivity.** Including seeds 1-2 changes the primary verdict in 6 of 126 tests. None of them
  concerns delivery or mean latency against MSF.

95 % confidence half-widths of delivery, in percentage points, before and after:

| Scenario | Scheduler | Telemetry, seeds 1-10 | Telemetry, seeds 3-20 | Bulk, seeds 1-10 | Bulk, seeds 3-20 |
|---|---|---|---|---|---|
| 20 mixed | SCHC-aware | ± 6.9 | ± 4.0 | ± 11.7 | ± 7.2 |
| 20 mixed | MSF | ± 10.2 | ± 6.0 | ± 12.0 | ± 7.5 |
| 20 mixed | Orchestra-17 | ± 8.6 | ± 8.9 | ± 7.9 | ± 8.8 |
| 20 mixed | Orchestra-7 | ± 0.2 | ± 0.1 | ± 1.5 | ± 1.3 |
| 30 mixed | SCHC-aware | ± 7.4 | ± 3.6 | ± 8.9 | ± 4.6 |
| 30 mixed | MSF | ± 10.1 | ± 6.7 | ± 13.6 | ± 7.6 |
| 30 mixed | Orchestra-17 | ± 6.3 | ± 5.2 | ± 5.4 | ± 4.5 |
| 30 mixed | Orchestra-7 | ± 9.3 | ± 11.7 | ± 9.2 | ± 11.5 |
| 20 burst | SCHC-aware | ± 5.6 | ± 6.5 | ± 9.9 | ± 8.4 |
| 20 burst | MSF | ± 11.2 | ± 8.5 | ± 11.0 | ± 8.8 |
| 20 burst | Orchestra-17 | ± 5.6 | ± 4.7 | ± 5.2 | ± 4.1 |
| 20 burst | Orchestra-7 | ± 17.9 | ± 12.9 | ± 16.6 | ± 12.7 |

Most intervals are narrower. Exceptions come from new topologies that behave differently: bursts at 20 nodes
(SCHC-aware telemetry) and Orchestra.

## 3. Results per Scenario

Mean ± half-width of the 95 % confidence interval (Student's t). *Delivery* counts
datagrams generated while a node had no route or a busy ACK-on-Error session as lost. Latency
covers delivered datagrams only, so it is optimistic for variants with low delivery.
Orchestra-17 and Orchestra-7 differ in the unicast period (slots).

| Nodes | Profile | N | Scheduler | Telemetry delivery (%) | Bulk delivery (%) | Telemetry latency (s) | Bulk latency (s) | Bulk p95 (s) | Duty cycle (‰) | Radio ms/byte | RX cell use (%) |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 10 | mixed | 8 | SCHC-aware | 100.0 ± 0.1 | 99.8 ± 0.4 | 0.88 ± 0.19 | 2.33 ± 0.52 | 5.9 ± 2.6 | 15.0 ± 0.6 | 3.9 ± 0.1 | 9.5 ± 1.3 |
| 10 | mixed | 8 | MSF | 99.3 ± 0.8 | 99.0 ± 1.1 | 2.02 ± 0.73 | 11.21 ± 2.36 | 25.6 ± 14.1 | 14.7 ± 0.5 | 3.8 ± 0.2 | 11.6 ± 1.9 |
| 10 | mixed | 8 | Orchestra-17 | 98.7 ± 0.4 | 92.8 ± 4.0 | 0.67 ± 0.10 | 3.70 ± 0.48 | 9.1 ± 2.6 | 28.9 ± 0.1 | 8.0 ± 0.3 | 4.2 ± 0.3 |
| 10 | mixed | 8 | Orchestra-7 | 99.7 ± 0.2 | 99.0 ± 1.3 | 0.13 ± 0.02 | 1.10 ± 0.12 | 2.1 ± 0.2 | 52.7 ± 0.1 | 13.7 ± 0.2 | 1.4 ± 0.1 |
| 20 | mixed | 18 | SCHC-aware | 95.0 ± 4.0 | 86.3 ± 7.2 | 2.50 ± 0.68 | 5.41 ± 1.07 | 17.6 ± 5.3 | 17.0 ± 0.7 | 5.2 ± 0.7 | 12.9 ± 0.8 |
| 20 | mixed | 18 | MSF | 91.0 ± 6.0 | 82.9 ± 7.5 | 4.60 ± 0.92 | 12.70 ± 1.10 | 24.5 ± 3.4 | 15.8 ± 0.3 | 5.0 ± 0.7 | 16.2 ± 1.0 |
| 20 | mixed | 18 | Orchestra-17 | 66.5 ± 8.9 | 62.5 ± 8.8 | 2.21 ± 0.21 | 7.30 ± 0.78 | 21.8 ± 3.9 | 45.5 ± 7.7 | 23.5 ± 11.7 | 14.0 ± 0.8 |
| 20 | mixed | 18 | Orchestra-7 | 99.1 ± 0.1 | 95.5 ± 1.3 | 0.27 ± 0.02 | 1.73 ± 0.20 | 5.0 ± 1.4 | 53.8 ± 0.2 | 14.4 ± 0.2 | 2.6 ± 0.2 |
| 30 | mixed | 18 | SCHC-aware | 91.8 ± 3.6 | 76.7 ± 4.6 | 4.10 ± 0.70 | 7.35 ± 0.91 | 21.3 ± 4.0 | 17.7 ± 0.5 | 5.8 ± 0.4 | 13.8 ± 0.5 |
| 30 | mixed | 18 | MSF | 83.8 ± 6.7 | 70.3 ± 7.6 | 5.94 ± 0.89 | 14.08 ± 1.08 | 29.5 ± 4.1 | 16.7 ± 0.7 | 6.4 ± 1.4 | 17.5 ± 1.0 |
| 30 | mixed | 18 | Orchestra-17 | 31.9 ± 5.2 | 27.4 ± 4.5 | 2.75 ± 0.39 | 8.53 ± 1.29 | 34.5 ± 8.3 | 89.9 ± 17.6 | 89.9 ± 22.4 | 13.4 ± 0.8 |
| 30 | mixed | 18 | Orchestra-7 | 68.7 ± 11.7 | 64.2 ± 11.5 | 0.69 ± 0.07 | 2.91 ± 0.30 | 9.2 ± 2.0 | 69.0 ± 8.3 | 37.6 ± 19.8 | 5.7 ± 0.7 |
| 20 | telemetry | 8 | SCHC-aware | 98.6 ± 2.7 | — | 1.47 ± 0.44 | — | — | 16.4 ± 3.7 | 15.2 ± 3.4 | 9.2 ± 1.2 |
| 20 | telemetry | 8 | MSF | 98.6 ± 2.7 | — | 1.47 ± 0.44 | — | — | 16.4 ± 3.7 | 15.2 ± 3.4 | 9.2 ± 1.2 |
| 20 | telemetry | 8 | Orchestra-17 | 99.6 ± 0.2 | — | 0.61 ± 0.04 | — | — | 28.4 ± 0.1 | 26.1 ± 0.5 | 3.6 ± 0.2 |
| 20 | telemetry | 8 | Orchestra-7 | 100.0 ± 0.0 | — | 0.16 ± 0.02 | — | — | 52.5 ± 0.1 | 48.0 ± 1.0 | 1.3 ± 0.2 |
| 20 | burst | 18 | SCHC-aware | 91.1 ± 6.5 | 68.6 ± 8.4 | 3.26 ± 0.74 | 6.06 ± 0.94 | 20.9 ± 5.7 | 20.1 ± 1.9 | 3.1 ± 0.6 | 16.7 ± 0.7 |
| 20 | burst | 18 | MSF | 81.7 ± 8.5 | 58.8 ± 8.8 | 6.33 ± 0.89 | 11.56 ± 0.84 | 23.3 ± 2.6 | 19.1 ± 3.8 | 3.7 ± 1.1 | 23.5 ± 1.5 |
| 20 | burst | 18 | Orchestra-17 | 41.9 ± 4.7 | 34.8 ± 4.1 | 3.66 ± 0.57 | 9.15 ± 1.59 | 34.3 ± 8.3 | 88.4 ± 26.4 | 24.4 ± 5.2 | 17.3 ± 1.9 |
| 20 | burst | 18 | Orchestra-7 | 68.8 ± 12.9 | 63.7 ± 12.7 | 0.86 ± 0.11 | 3.68 ± 0.60 | 12.9 ± 2.7 | 72.7 ± 6.8 | 14.9 ± 5.6 | 9.2 ± 0.7 |

Full statistics: [`summary.csv`](../analysis/results/summary.csv) (mean, SD, median, p95, CI),
[`significance.csv`](../analysis/results/significance.csv) (Mann-Whitney U, Welch and paired Wilcoxon, each
with Holm and Benjamini-Hochberg correction over 126 tests),
[`seed_sensitivity.csv`](../analysis/results/seed_sensitivity.csv) (seeds 3-20, 1-20, 1-10 and 11-20) and
[`runs.csv`](../analysis/results/runs.csv) (one row per run, all seeds). "Significant" without further
qualification means a Holm-corrected Mann-Whitney p < 0.05.

## 4. Is Delivery Better than with MSF?

SCHC-aware minus MSF, seeds 3-20 (mean paired difference ± 95 % CI, corrected p-values):

| Scenario | Traffic | Difference (points) | Mann-Whitney, Holm | Mann-Whitney, BH | Paired Wilcoxon, Holm | Seeds 11-20 only: difference | Seeds 11-20 only: paired p, uncorrected |
|---|---|---|---|---|---|---|---|
| 20 mixed | Telemetry | +4.0 ± 3.5 | 1 | 0.098 | 0.45 | +5.1 ± 5.1 | 0.002 |
| 20 mixed | Bulk | +3.4 ± 5.5 | 1 | 0.24 | 1 | +7.1 ± 8.8 | 0.064 |
| 30 mixed | Telemetry | +7.9 ± 5.4 | 0.85 | 0.031 | 0.26 | +10.1 ± 7.2 | 0.0039 |
| 30 mixed | Bulk | +6.3 ± 6.8 | 1 | 0.32 | 1 | +9.9 ± 9.4 | 0.027 |
| 20 burst | Telemetry | +9.4 ± 4.5 | 0.69 | 0.025 | 0.00096 | +6.6 ± 4.0 | 0.002 |
| 20 burst | Bulk | +9.8 ± 3.9 | 1 | 0.064 | 0.02 | +7.8 ± 4.0 | 0.0039 |

- **Primary test:** no delivery difference is significant.
- **Paired test:** both schedulers run on the same topologies, and delivery varies more between topologies
  than between schedulers. A paired test removes this variation. It is significant for
  burst-heavy traffic, where telemetry delivery is higher in 18 of 18 seeds and bulk delivery in 17 of 18.
- **30 nodes, mixed:** telemetry delivery is higher in 15 of 18 seeds. It passes the more lenient
  Benjamini-Hochberg correction, but not Holm's, in either test. Bulk delivery shows no
  significant difference.
- The paired result is secondary evidence, because the unpaired test was the criterion
  from the start. With 10 seeds the paired test cannot reach p < 0.05 after Holm's
  correction, so the last column is uncorrected.

## 5. Figures

All figures use the independent seeds. Error bars are 95 % confidence intervals.

### 5.1 Delivery vs. network size
![Delivery](../analysis/figures/fig1_pdr_vs_size.png)

### 5.2 Latency
![Latency](../analysis/figures/fig2_latency.png)

The p95 bulk latency improves significantly over MSF at 10 and 20 nodes (mixed). It does not at 30 nodes
(p = 0.054) or under burst-heavy traffic.

### 5.3 Radio duty cycle
![Duty cycle](../analysis/figures/fig3_duty_cycle.png)

Orchestra's duty cycle rises in the scenarios where nodes leave the TSCH network (on average 5 to 25
departures per run, against at most 0.2 for the other two schedulers). Rejoining requires
continuous scanning, which probably explains part of the increase. This was not measured separately.

### 5.4 Cell use and ephemeral cell life cycle
![Cell use](../analysis/figures/fig4_cell_use.png)

RX cell use is *lower* than with MSF (13-14 % vs. 16-18 % at 20 and 30 nodes): burst cells trade
idle listening for latency. Over all 80 SCHC-aware runs (seeds 1-20), 139,064 allocations produced no
RX/TX overlap and left no leaked cell. With the independent seeds, 88 % were released by the last
fragment. The rest ended by idle time-out, deaf-receiver detection or the lifetime bound: 4 % at
10 nodes and 11-15 % at 20 and 30 nodes.

### 5.5 Traffic profile
![Traffic profiles](../analysis/figures/fig5_traffic_profiles.png)

SCHC awareness pays off when traffic is fragmented: nothing for telemetry only, lower latency for
mixed traffic, and lower latency with a higher mean delivery for burst-heavy traffic.

## 6. Relay Collision Fix and ACK-on-Error Validation

- With slot classes (architecture, Section 4.3), a replay of all link events found 0 RX/TX overlaps
  at relays, in the lossy smoke test and in the matrix.
- Stock TSCH makes up to 8 transmission attempts per frame, which hides a 15 % channel loss from SCHC:
  the 6-node smoke test needed no fragment retransmission. With a single retry
  (`smoke_l2r1`), ACK-on-Error sessions recovered lost tiles and all 13 sessions succeeded, while No-ACK
  reassembly fell to 62 %.
- In the matrix, congestion losses trigger ACK-on-Error retransmissions. Mean bulk success
  (ACK-on-Error vs. No-ACK, SCHC-aware) is 92 % vs. 86 % at 20 nodes and 83 % vs. 77 % at 30 nodes, mixed
  traffic.

## 7. Limitations

- Only seeds 11-20 are independent of the decision to extend the experiment (Section 2). 10 nodes and
  telemetry only rest on 8 seeds.
- Orchestra's unicast period was swept; MSF and the SCHC-aware scheduler use one setting each.
- Orchestra runs with a corrected link-removal rule and MSF is a project implementation
  (architecture, Sections 6.2 and 6.4). The results do not describe the unmodified in-tree rule.
- Seeds vary topology and randomness together. Results differ strongly between topologies
  (SCHC-aware bulk delivery at 20 nodes, mixed: 46-100 %).
- UDGM channel and simulated radio only. Energy is radio-on time, not charge.
