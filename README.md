# schc-aware-tsch

**SCHC-Aware Cell Allocation for TSCH Scheduling Optimization in 6TiSCH Networks**

An experimental study, implemented on Contiki-NG and evaluated in the Cooja simulator,
of a TSCH cell-allocation strategy that is aware of Static Context Header Compression
and Fragmentation (SCHC, RFC 8724 / RFC 8824). Its performance is compared against
the 6TiSCH Minimal Scheduling Function (MSF, RFC 9033) and the autonomous Orchestra scheduler.

---

## 1. Overview

In 6TiSCH networks, IEEE 802.15.4 Time-Slotted Channel Hopping (TSCH) provides
deterministic, energy-efficient medium access, while the 6TiSCH Operation Sublayer (6top)
and scheduling functions decide *how many* cells each link receives and *where* they are
placed in the slotframe. Conventional schedulers (MSF, Orchestra) are agnostic of the
upper-layer header compression state. They provision cells from observed queue or cell
usage, or from a static mapping of node identifiers.

SCHC compresses IPv6/UDP/CoAP headers to a short rule ID plus residue. When a packet
cannot be compressed (no matching rule), or is too large, it is fragmented. This changes the number of
frames (and therefore TSCH cells) needed per application datagram. This project
investigates a scheduler that uses SCHC compression and fragmentation information when it
allocates cells.

## 2. Motivation

- **Frame-count variability:** The number of link-layer frames per datagram depends on the
  SCHC rule match (compressed vs. uncompressed) and fragmentation mode
  (No-ACK / ACK-on-Error / ACK-Always).
- **Over- and under-provisioning:** Traffic-agnostic schedulers either waste energy on idle
  cells or suffer queue build-up and fragment loss when bursts of SCHC fragments occur.
- **Cross-layer opportunity:** Exposing the SCHC rule and fragment count to the scheduling function enables
  proactive, right-sized cell reservation (e.g. contiguous cells for fragment trains).

## 3. Baselines

| Scheduler | Type | Description |
|-----------|------|-------------|
| **MSF** (RFC 9033) | Distributed, negotiated (6P) | Adapts the number of negotiated cells to measured cell usage. |
| **Orchestra** | Autonomous | Builds slotframes from rules (EB, broadcast/default, unicast) derived from node and neighbor identifiers. |
| **SCHC-aware (proposed)** | Cross-layer | Sizes and places cells from SCHC compression/fragmentation state. |

## 4. Evaluation Metrics

- **Energy:** Radio and CPU consumption from Contiki-NG ENERGEST (TX/RX/CPU/LPM), radio duty cycle.
- **PDR:** End-to-end Packet Delivery Ratio at the application layer (after SCHC reassembly).
- **Latency:** End-to-end delay of each application datagram, including fragmentation and reassembly.
- **Cell Utilization:** Ratio of used to allocated scheduled cells. Also 6P signaling overhead where applicable.

## 5. Setup and Reproducibility

| Component | Pinned version |
|-----------|----------------|
| Contiki-NG | `b6492b297e14e47917571023c278bf1c2e39e133` |
| Cooja | submodule `fabff3ee41eeeb6f3de7bd11f7c9cdf0a7d7dfc4` (headless, `--no-gui`) |
| Python | 3.12, packages pinned in `requirements.txt` |

```bash
# Isolated Contiki-NG checkout (not tracked by git)
git clone --recursive https://github.com/contiki-ng/contiki-ng.git third_party/contiki-ng
git -C third_party/contiki-ng checkout b6492b297e14e47917571023c278bf1c2e39e133
git -C third_party/contiki-ng submodule update --init --recursive
(cd third_party/contiki-ng/tools/cooja && ./gradlew jar)

# Python analysis environment
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
#   (if ensurepip is unavailable: python3 -m venv --without-pip .venv &&
#    python3 -m pip --python .venv/bin/python install -r requirements.txt)

# Phase 1 baseline smoke simulations (Orchestra and 6P/sf-simple), headless Cooja
simulations/baseline_smoke/run_smoke.sh
.venv/bin/python analysis/parse_smoke_log.py logs/smoke_orchestra.log

# Phase 2: SCHC host unit tests, then the 3-scheduler smoke test
make -C tests/unit
simulations/phase2_smoke/run_phase2.sh
.venv/bin/python analysis/parse_sim_log.py logs/phase2_*.log --table

# Phase 3: lossy smoke test, full matrix (resumable, about 2 h on 8 cores), analysis
# (needs a JDK 25 in third_party/jdk-25, the version used to build Cooja)
simulations/phase3_matrix/run_matrix.py --smoke
simulations/phase3_matrix/run_matrix.py --jobs 7
.venv/bin/python analysis/extract_matrix.py
.venv/bin/python analysis/stats_matrix.py
.venv/bin/python analysis/plot_matrix.py
```

Contiki-NG does not ship RFC 9033 MSF or SCHC. Section 1 of
[`docs/architecture.md`](docs/architecture.md) maps the in-tree TSCH, 6top, Orchestra,
6LoWPAN and ENERGEST hooks used by this project. Section 6 describes the implementation
of the SCHC layer, MSF and the SCHC-aware scheduler.

## Key Findings (Phase 3)

320 Cooja runs (10-30 nodes, lossy channel). Results use 18 seeds (8 for 10 nodes and for telemetry
only) that were not used for tuning:

- Compared with RFC 9033 MSF, SCHC-aware allocation cuts mean bulk latency by 48-79 %, with a 3-7 %
  higher mean duty cycle.
- Mean delivery is higher than with MSF, but the primary significance test does not confirm it. A paired
  test does for burst-heavy traffic (+9 to +10 points).
- Compared with Orchestra tuned for delivery (7-slot period), it uses 68-74 % less radio time, but its
  latency is several times higher. Orchestra is the better choice if energy does not matter and
  the network is small.
- With telemetry only, it behaves exactly like MSF: no fragments, no extra cells.

**Seed Independence & Tuning Bias Elimination:** seeds 1-2 shared topologies with the tuning runs and are
excluded. Seeds 11-20 were run with frozen code. Details are in
[`docs/results_phase3.md`](docs/results_phase3.md).

![Latency](analysis/figures/fig2_latency.png)

## 6. Repository Layout

```
schc-aware-tsch/
├── src/
│   ├── schc/       # RFC 8724 SCHC: C/D, No-ACK / ACK-on-Error F/R, SCHC-TSCH interface
│   └── sched/
│       ├── msf/        # RFC 9033 MSF (6P scheduling function)
│       ├── orchestra/  # Orchestra unicast rule with corrected link removal
│       └── schc-aware/ # Proposed SCHC-aware ephemeral burst-cell scheduler
├── tests/unit/     # Host unit tests of the SCHC layer
├── simulations/    # Cooja .csc scenarios and automation scripts
├── analysis/       # Python scripts for metric extraction and plotting
├── requirements.txt # Pinned Python analysis dependencies
├── docs/           # Architecture and experiment design documents
├── third_party/    # Isolated Contiki-NG checkout (local only, not tracked)
└── logs/           # Build, simulation and trace outputs (local only, not tracked)
```

## 7. Status

- [x] Phase 0: Isolated project skeleton, tooling and documentation.
- [x] Phase 1: Pinned Contiki-NG/Cooja toolchain, source mapping, baseline smoke
  simulations (Orchestra, 6P/sf-simple) and architecture design.
- [x] Phase 2: SCHC layer, RFC 9033 MSF, SCHC-aware scheduler, unit tests and
  3-scheduler Cooja smoke validation. Results are in `docs/architecture.md`, Section 6.3.
- [x] Phase 3: Relay slot collision fix, 320-run multi-seed evaluation and statistical analysis.
  Results are in [`docs/results_phase3.md`](docs/results_phase3.md).
- [ ] Phase 4: Paper / final report.

## 8. References

- RFC 8180: Minimal IPv6 over the TSCH Mode of IEEE 802.15.4e (6TiSCH) Configuration
- RFC 8480: 6TiSCH Operation Sublayer (6top) Protocol (6P)
- RFC 8724: SCHC: Generic Framework for Static Context Header Compression and Fragmentation
- RFC 8824: Static Context Header Compression (SCHC) for CoAP
- RFC 9033: 6TiSCH Minimal Scheduling Function (MSF)
- S. Duquennoy et al., "Orchestra: Robust Mesh Networks Through Autonomously Scheduled TSCH," ACM SenSys 2015.
