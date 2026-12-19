# Phase 3 Results

200 Cooja runs: 5 scenarios x 4 scheduler variants x 10 seeds, 1800 s each, first 300 s
excluded. All runs completed. The setup is described in
[`architecture.md`](architecture.md), Section 5.

## 1. Summary

- **Against MSF**, the SCHC-aware scheduler cuts mean bulk latency by 79 %, 51 % and 47 % at 10, 20
  and 30 nodes (mixed traffic), and by 46 % under burst-heavy traffic. All four are significant.
  The duty cycle rises by 2-6 % in mixed and 16 % in burst-heavy traffic.
- **Delivery does not differ significantly from MSF** after Holm's correction. Under burst-heavy
  traffic the paired difference is +13.5 points for telemetry and +12.2 for bulk (uncorrected
  paired Wilcoxon p = 0.002 and 0.004).
- **Against Orchestra with 7-slot unicast period**, it uses 69-77 % less radio time, but latency
  is clearly worse: 2.2 to 3.2 times the mean bulk latency in mixed traffic, and 7 to 10 times the
  mean telemetry latency. At 20 nodes (mixed), Orchestra-7 also has the highest mean delivery.
- **Orchestra loses the network under fragment bursts.** Orchestra-17 delivers 66 % of telemetry at 20
  nodes and 33 % at 30; Orchestra-7 drops from 99 % to 65 %. MSF and the SCHC-aware scheduler
  stay at 84 % and 90 % at 30 nodes.
- **Telemetry-only traffic:** results are identical to MSF, run by run. Single-frame SCHC packets
  trigger no extra cells, so SCHC awareness costs and gains nothing there.

## 2. Results per Scenario

Mean ± half-width of the 95 % confidence interval (Student's t, 10 seeds). *Delivery* counts
datagrams generated while a node had no route or a busy ACK-on-Error session as lost. Latency
covers delivered datagrams only, so it is optimistic for variants with low delivery.
Orchestra-17 and Orchestra-7 differ in the unicast period (slots).

| Nodes | Profile | Scheduler | Telemetry delivery (%) | Bulk delivery (%) | Telemetry latency (s) | Bulk latency (s) | Bulk p95 (s) | Duty cycle (‰) | Radio ms/byte | RX cell use (%) |
|---|---|---|---|---|---|---|---|---|---|---|
| 10 | mixed | SCHC-aware | 100.0 ± 0.1 | 99.7 ± 0.3 | 0.88 ± 0.15 | 2.32 ± 0.40 | 6.3 ± 2.5 | 15.1 ± 0.4 | 3.9 ± 0.1 | 9.5 ± 1.0 |
| 10 | mixed | MSF | 99.4 ± 0.6 | 98.9 ± 1.0 | 2.03 ± 0.57 | 10.99 ± 1.81 | 24.5 ± 10.8 | 14.8 ± 0.4 | 3.8 ± 0.1 | 11.5 ± 1.5 |
| 10 | mixed | Orchestra-17 | 98.6 ± 0.3 | 93.8 ± 3.3 | 0.63 ± 0.09 | 3.59 ± 0.40 | 8.5 ± 2.1 | 28.8 ± 0.1 | 7.9 ± 0.3 | 4.0 ± 0.3 |
| 10 | mixed | Orchestra-7 | 99.8 ± 0.2 | 99.2 ± 1.0 | 0.13 ± 0.02 | 1.06 ± 0.11 | 2.0 ± 0.3 | 52.7 ± 0.1 | 13.7 ± 0.1 | 1.4 ± 0.1 |
| 20 | mixed | SCHC-aware | 93.6 ± 6.9 | 82.8 ± 11.7 | 2.92 ± 1.01 | 6.05 ± 1.43 | 20.6 ± 9.5 | 16.8 ± 0.6 | 5.4 ± 1.1 | 12.8 ± 0.9 |
| 20 | mixed | MSF | 91.0 ± 10.2 | 83.7 ± 12.0 | 4.35 ± 1.20 | 12.46 ± 1.58 | 22.6 ± 3.6 | 15.9 ± 0.4 | 5.1 ± 1.1 | 15.9 ± 1.4 |
| 20 | mixed | Orchestra-17 | 65.6 ± 8.6 | 61.8 ± 7.9 | 1.95 ± 0.20 | 6.50 ± 1.35 | 19.2 ± 5.5 | 52.1 ± 12.2 | 22.6 ± 6.7 | 13.7 ± 1.0 |
| 20 | mixed | Orchestra-7 | 99.0 ± 0.2 | 94.7 ± 1.5 | 0.29 ± 0.02 | 1.90 ± 0.30 | 6.2 ± 2.2 | 54.0 ± 0.2 | 14.6 ± 0.2 | 2.8 ± 0.2 |
| 30 | mixed | SCHC-aware | 89.5 ± 7.5 | 74.9 ± 8.9 | 4.78 ± 1.86 | 7.16 ± 1.48 | 21.3 ± 3.9 | 17.6 ± 0.7 | 6.0 ± 0.8 | 14.0 ± 0.7 |
| 30 | mixed | MSF | 83.9 ± 10.1 | 70.8 ± 13.6 | 6.02 ± 1.90 | 13.58 ± 1.51 | 28.3 ± 5.9 | 16.6 ± 0.6 | 6.3 ± 1.7 | 17.9 ± 1.6 |
| 30 | mixed | Orchestra-17 | 33.0 ± 6.3 | 28.9 ± 5.4 | 2.53 ± 0.55 | 8.39 ± 1.53 | 37.6 ± 12.1 | 81.6 ± 24.5 | 75.2 ± 25.9 | 12.7 ± 1.4 |
| 30 | mixed | Orchestra-7 | 65.4 ± 9.3 | 60.5 ± 9.2 | 0.68 ± 0.07 | 3.05 ± 0.48 | 10.2 ± 2.6 | 75.1 ± 12.5 | 33.7 ± 10.5 | 5.9 ± 0.5 |
| 20 | telemetry | SCHC-aware | 98.8 ± 2.1 | — | 1.48 ± 0.34 | — | — | 16.1 ± 2.9 | 14.8 ± 2.6 | 9.3 ± 1.0 |
| 20 | telemetry | MSF | 98.8 ± 2.1 | — | 1.48 ± 0.34 | — | — | 16.1 ± 2.9 | 14.8 ± 2.6 | 9.3 ± 1.0 |
| 20 | telemetry | Orchestra-17 | 99.6 ± 0.2 | — | 0.61 ± 0.03 | — | — | 28.4 ± 0.0 | 26.0 ± 0.4 | 3.6 ± 0.2 |
| 20 | telemetry | Orchestra-7 | 100.0 ± 0.0 | — | 0.16 ± 0.02 | — | — | 52.5 ± 0.1 | 47.8 ± 0.8 | 1.3 ± 0.1 |
| 20 | burst | SCHC-aware | 93.8 ± 5.6 | 67.9 ± 9.9 | 3.51 ± 1.14 | 6.61 ± 1.37 | 22.8 ± 9.7 | 19.8 ± 1.3 | 3.0 ± 0.8 | 16.7 ± 0.6 |
| 20 | burst | MSF | 80.3 ± 11.2 | 55.6 ± 11.0 | 6.96 ± 1.38 | 12.33 ± 1.45 | 25.0 ± 4.3 | 17.1 ± 0.4 | 3.2 ± 0.8 | 24.0 ± 1.3 |
| 20 | burst | Orchestra-17 | 43.0 ± 5.6 | 35.9 ± 5.2 | 3.55 ± 0.59 | 8.91 ± 1.77 | 32.4 ± 9.2 | 82.1 ± 27.0 | 21.9 ± 4.9 | 17.5 ± 2.0 |
| 20 | burst | Orchestra-7 | 59.9 ± 17.9 | 54.5 ± 16.6 | 0.81 ± 0.17 | 3.61 ± 0.83 | 12.6 ± 3.6 | 79.0 ± 13.0 | 18.5 ± 9.4 | 9.7 ± 0.6 |

Full statistics: [`summary.csv`](../analysis/results/summary.csv) (mean, SD, median, p95, CI),
[`runs.csv`](../analysis/results/runs.csv) (one row per run) and
[`significance.csv`](../analysis/results/significance.csv) (Mann-Whitney U with Holm's correction over
126 tests, Welch, paired Wilcoxon). "Significant" in this document means a Holm-corrected
Mann-Whitney p < 0.05.

## 3. Figures

### 3.1 Delivery vs. network size
![Delivery](../analysis/figures/fig1_pdr_vs_size.png)

### 3.2 Latency
![Latency](../analysis/figures/fig2_latency.png)

The p95 bulk latency improves significantly over MSF only at 10 nodes. At 20 nodes a single seed
(58 s, against 13-21 s for the other nine) widens the interval.

### 3.3 Radio duty cycle
![Duty cycle](../analysis/figures/fig3_duty_cycle.png)

Orchestra's duty cycle rises in the scenarios where nodes leave the TSCH network (on average 4 to 26
departures per run, against at most 0.2 for the other two schedulers). Rejoining requires
continuous scanning, which probably explains part of the increase. This was not measured separately.

### 3.4 Cell use and ephemeral cell life cycle
![Cell use](../analysis/figures/fig4_cell_use.png)

RX cell use is *lower* than with MSF (13-14 % vs. 16-18 % at 20 and 30 nodes): burst cells trade
idle listening for latency. Over all 50 SCHC-aware runs, 73,652 allocations produced no RX/TX
overlap and left no leaked cell. 87 % were released by the last fragment. The rest ended by
idle time-out, deaf-receiver detection or the lifetime bound: 4 % at 10 nodes and 12-15 % at 20 and
30 nodes.

### 3.5 Traffic profile
![Traffic profiles](../analysis/figures/fig5_traffic_profiles.png)

SCHC awareness pays off in proportion to fragmentation: nothing for telemetry only, lower latency for
mixed traffic, and lower latency with a higher mean delivery for burst-heavy traffic.

## 4. Relay Collision Fix and ACK-on-Error Validation

- With slot classes (architecture, Section 4.3), a replay of all link events found 0 RX/TX overlaps
  at relays, in the lossy smoke test and in the matrix.
- Stock TSCH makes up to 8 transmission attempts per frame, which hides a 15 % channel loss from SCHC:
  the 6-node smoke test needed no fragment retransmission. With a single retry
  (`smoke_l2r1`), ACK-on-Error sessions recovered lost tiles and all 13 sessions succeeded, while No-ACK
  reassembly fell to 62 %.
- In the matrix, congestion losses trigger ACK-on-Error retransmissions. Mean bulk success
  (ACK-on-Error vs. No-ACK, SCHC-aware) is 90 % vs. 82 % at 20 nodes and 82 % vs. 74 % at 30 nodes, mixed
  traffic.

## 5. Limitations

- Parameters were fixed on a 6-node smoke test and on 30-node pilot runs. The pilots shared
  topologies 1 and 2 with the matrix, so those two seeds are not fully independent of the tuning.
- Orchestra's unicast period was swept; MSF and the SCHC-aware scheduler use one setting each.
- Orchestra runs with a corrected link-removal rule and MSF is a project implementation
  (architecture, Sections 6.2 and 6.4). The results do not describe the unmodified in-tree rule.
- Seeds vary topology and randomness together. Intervals are wide at 20 and 30 nodes, because
  results differ strongly between topologies (SCHC-aware bulk delivery at 20 nodes: 46-100 %).
- UDGM channel and simulated radio only. Energy is radio-on time, not charge.
