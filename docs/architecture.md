# Architecture: SCHC-Aware TSCH Cell Allocation

This document describes the system design of the SCHC-aware cell allocation scheme and
the experimental setup used to compare it against MSF and Orchestra. All statements about
Contiki-NG refer to the pinned revision below. They were checked against that source tree and
against the Phase 1 baseline smoke simulations.

---

## 1. System Overview and Contiki-NG Baseline

### 1.1 Pinned Toolchain

| Component | Version / Revision |
|-----------|--------------------|
| Contiki-NG | `b6492b297e14e47917571023c278bf1c2e39e133` (`develop`, 2026-12-09, merge of PR #3311) |
| Cooja (submodule `tools/cooja`) | `fabff3ee41eeeb6f3de7bd11f7c9cdf0a7d7dfc4`, built with `./gradlew jar`; run headless with `--no-gui` through `gradlew run` (Gradle-provisioned JDK 25 toolchain) |
| Cooja mote type | `ContikiMoteType` (native `TARGET=cooja`) |
| Host compilers | `gcc` (Cooja native), `arm-none-eabi-gcc` (available for later hardware ports) |
| Analysis | Python 3.12 virtual environment (`./.venv`, see `requirements.txt`) |

Contiki-NG is cloned into `third_party/contiki-ng` (not tracked). To reproduce it:

```bash
git clone --recursive https://github.com/contiki-ng/contiki-ng.git third_party/contiki-ng
git -C third_party/contiki-ng checkout b6492b297e14e47917571023c278bf1c2e39e133
git -C third_party/contiki-ng submodule update --init --recursive
```

### 1.2 Stack Overview

```
 Application (UDP/CoAP)                       traffic profiles, metrics logging
 ---------------------------------------------------------------------------
 IPv6 / RPL-Lite (non-storing)                os/net/ipv6, os/net/routing/rpl-lite
 ---------------------------------------------------------------------------
 Adaptation: 6LoWPAN IPHC + FRAG1/FRAGN       os/net/ipv6/sicslowpan.c   (stock)
             SCHC C/D + F/R  [this project]   src/schc/                  (new)
                  |  struct schc_tsch_meta   (cross-layer, Section 3)
                  v
 Scheduling:  Orchestra | MSF | SCHC-aware SF os/services/orchestra, src/sched/
 ---------------------------------------------------------------------------
 6top / 6P                                    os/net/mac/tsch/sixtop/
 IEEE 802.15.4e TSCH                          os/net/mac/tsch/
 ---------------------------------------------------------------------------
 Radio (Cooja UDGM)
```

### 1.3 TSCH Schedule API (`os/net/mac/tsch/tsch-schedule.h`)

- Slotframes: `tsch_schedule_add_slotframe(handle, size)`,
  `tsch_schedule_get_slotframe_by_handle()`, `tsch_schedule_remove_slotframe()`.
- Cells (links): `tsch_schedule_add_link(slotframe, link_options, link_type, addr,
  timeslot, channel_offset, do_remove)`, `tsch_schedule_remove_link()`,
  `tsch_schedule_remove_link_by_offsets()`, `tsch_schedule_get_link_by_offsets()`.
- Iteration: `tsch_schedule_slotframe_head()` / `_next()`, `sf->links_list`.
- Link options: `LINK_OPTION_TX`, `LINK_OPTION_RX`, `LINK_OPTION_SHARED`,
  `LINK_OPTION_TIME_KEEPING`.
- Queue: `tsch_queue_add_packet(addr, max_transmissions, sent, ptr)` (`tsch-queue.c`),
  `tsch_queue_nbr_packet_count()`, `tsch_queue_get_time_source()`.
- Cross-layer callbacks (macro hooks in `tsch.h`):
  `TSCH_CALLBACK_PACKET_READY` (from `tsch_queue_add_packet`, used for per-packet
  slotframe/timeslot selection), `TSCH_CALLBACK_NEW_TIME_SOURCE`,
  `TSCH_CALLBACK_JOINING_NETWORK`, `TSCH_CALLBACK_LEAVING_NETWORK`,
  `TSCH_CALLBACK_KA_SENT`, `TSCH_CALLBACK_ROOT_NODE_UPDATED`, `TSCH_CALLBACK_DO_NACK`,
  `TSCH_CALLBACK_CHANNEL_STATS_UPDATED`, `TSCH_CALLBACK_SELECT_CHANNELS`.

### 1.4 6top / 6P (`os/net/mac/tsch/sixtop/`)

- `sixtop.h`: `sixtop_sf_t { sfid, timeout_interval, init, input, timeout, error }`,
  `sixtop_add_sf()`, `sixtop_find_sf()`, `sixtop_output()`.
- `sixp.h`: `sixp_output(type, code, sfid, body, body_len, dest_addr, func, arg, arg_len)`,
  `sixp_input()`. `sixp-trans.h`: transaction state machine (`sixp_trans_alloc/find/free`,
  `sixp_trans_transit_state`, callbacks). `sixp-pkt.h`: body builders/parsers (cell lists,
  `num_cells`, `cell_options`, `metadata`).
- Enabled with `TSCH_CONF_WITH_SIXTOP=1` and `MODULES += os/net/mac/tsch/sixtop`.

### 1.5 MSF Status

**Contiki-NG does not include RFC 9033 MSF.** No in-tree source file references MSF.
The only in-tree scheduling function is the example `sf-simple`
(`examples/6tisch/sixtop/sf-simple.[ch]`, SFID `0xf0`, at most 3 cells). It runs 6P ADD/DELETE
only on explicit application calls (`sf_simple_add_links()`, `sf_simple_remove_links()`),
operates on slotframe 0 (6TiSCH minimal, length 11), and has no traffic adaptation.

- Phase 1 smoke baseline: `sf-simple` stands in for MSF and is labelled as such.
- Phase 2+: an RFC 9033-conformant MSF is implemented in `src/sched/msf/`. It includes autonomous
  cells (SAX hash), negotiated cells adapted on `NumCellsUsed/NumCellsElapsed` with
  `LIM_NUMCELLSUSED_HIGH/LOW`, and housekeeping relocation. It serves as the reactive baseline.

### 1.6 Orchestra (`os/services/orchestra/`)

- Rule interface `struct orchestra_rule { init, new_time_source, select_packet,
  child_added, child_removed, neighbor_updated, root_node_updated, name, slotframe_size }`.
- Rules: `eb_per_time_source`, `default_common`, `unicast_per_neighbor_rpl_ns`,
  `unicast_per_neighbor_rpl_storing`, `unicast_per_neighbor_link_based`, `special_for_root`.
  Selected with `ORCHESTRA_CONF_RULES`.
- Packet mapping: `TSCH_CALLBACK_PACKET_READY -> orchestra_callback_packet_ready()`, which asks
  each rule's `select_packet(&slotframe, &timeslot, &channel_offset)`.
- Defaults: `ORCHESTRA_EBSF_PERIOD=397`, `ORCHESTRA_COMMON_SHARED_PERIOD=31`,
  `ORCHESTRA_UNICAST_PERIOD=17`, `ORCHESTRA_ROOT_PERIOD=7`.

### 1.7 6LoWPAN and SCHC Status

**Stock Contiki-NG does not support SCHC.** `os/net/ipv6/sicslowpan.c` provides:

- Compression: IPHC (`compress_hdr_iphc()`, `uncompress_hdr_iphc()`), 6LoRH paging
  (`add_paging_dispatch()`, `digest_paging_dispatch()`), selected by
  `SICSLOWPAN_CONF_COMPRESSION` (default `SICSLOWPAN_COMPRESSION_IPHC`).
- Fragmentation: RFC 4944 `FRAG1`/`FRAGN` (`SICSLOWPAN_CONF_FRAG=1`,
  `SICSLOWPAN_CONF_FRAGMENT_BUFFERS=12`, `SICSLOWPAN_CONF_REASS_CONTEXTS=2`), reassembly
  via `store_fragment()`/`add_fragment()`/`copy_frags2uip()`.
- Output path: `output()` -> `compress_hdr_iphc()` -> (if needed) FRAG1 +
  `fragment_copy_payload_and_send()` + FRAGN loop -> `send_packet()` ->
  `NETSTACK_MAC.send()`. Each fragment therefore enters the TSCH queue as a separate
  `tsch_queue_add_packet()` call, triggering `TSCH_CALLBACK_PACKET_READY` once per fragment.
- In this pipeline the total fragment count is known before the first `NETSTACK_MAC.send()`.
  This is the anchor point for the cross-layer interface in Section 3.

### 1.8 ENERGEST (`os/sys/energest.h`, `os/services/simple-energest/`)

- `ENERGEST_CONF_ON=1`; types `ENERGEST_TYPE_CPU`, `_LPM`, `_DEEP_LPM`, `_TRANSMIT`, `_LISTEN`.
- API: `energest_flush()`, `energest_type_time(type)`, `ENERGEST_GET_TOTAL_TIME()`.
- `simple-energest` logs periodic summaries (`SIMPLE_ENERGEST_CONF_PERIOD`):
  `Radio Tx`, `Radio Rx`, `Radio total` as `ticks/total (permil)`.
- Cooja native motes report `CPU=1000 permil, LPM=0`. Only radio TX/RX ticks are meaningful
  there, so the energy model uses radio time (Section 5.4).

### 1.9 Phase 1 Baseline Smoke Results

Scenario: `simulations/baseline_smoke/` (1 root + 5 senders, 2-hop UDGM, 180 s, UDP every
10 s, seed 123456). Metrics come from `analysis/parse_smoke_log.py` and were cross-checked
by an independent log review.

| Metric | Orchestra | 6P / sf-simple (MSF stand-in) |
|--------|-----------|-------------------------------|
| PDR (eligible TX) | 40/40 = 1.00 | 44/44 = 1.00 |
| Latency mean / median / max (ms) | 209 / 173 / 734 | 258 / 99 / 3849 |
| 6P ADD success | n/a | 3/10 |
| Final cells (non-root) | sf1 (unicast, 17): 3-5 links | sf0 (minimal, 11): 1-5 links |

Observations that inform the design:

1. **6P negotiation is fragile under bursts.** In the sf-simple run, 7 of 10 ADD
   transactions failed: shared-cell collisions, timeouts, and one `sixp_trans_alloc()`
   memory failure. Three of them left orphaned RX-only cells, and one fragment-free datagram
   reached 3.8 s latency. A burst-aware scheduler cannot depend only on reactive 6P round
   trips while a fragment train is already queued.
2. **6P frames are passed up to 6LoWPAN.** Every received 6P request produced
   `[ERR : 6LoWPAN] uncompression: unknown dispatch: 0x00`. This is harmless for the
   baseline, but the SCHC dispatch handling must explicitly ignore IE-only frames.
3. **Warm-up skews energy.** Late association (up to 108 s) means long radio-on scanning,
   which dominates the first energest periods. Evaluation runs exclude a warm-up interval.

---

## 2. SCHC Layer Design (RFC 8724, Lightweight Adaptation)

### 2.1 Placement

SCHC is implemented as an alternative compression mode inside the 6LoWPAN adaptation
layer (`SICSLOWPAN_COMPRESSION_SCHC`), selected at build time. It replaces IPHC and RFC 4944
fragmentation on the output and input paths of `sicslowpan.c`. All other layers are left
unchanged. SCHC packets carry a dedicated dispatch / page value, following
the SCHC-over-IEEE 802.15.4 approach, so that SCHC and IPHC frames can be told apart, and so can
IE-only 6P frames (observation 2).

### 2.2 Compression / Decompression (C/D)

- **Static context:** a compile-time rule table shared by all nodes
  (`src/schc/schc-rules.c`). Each rule has a Rule ID and a list of field descriptors
  (FID, FL, FP, DI, TV, MO, CDA) for IPv6, UDP and, optionally, CoAP.
- **Rule ID:** fixed-length (8 bit) in the first implementation.
  `rule_id = 0xFF` is reserved for the *no-compression* rule.
- **Matching:** first-match over the rule table. Supported MOs: `equal`, `ignore`,
  `MSB(x)`, `match-mapping`. Supported CDAs: `not-sent`, `value-sent`, `LSB`,
  `mapping-sent`, `compute-*` (IPv6 payload length, UDP length/checksum).
- **Output:** the SCHC packet is `Rule ID || compression residue || payload`, with
  `comp_len = bytes(rule_id + residue + payload)`.

Target behaviour: periodic telemetry (UDP to a fixed sink port, link-local or prefix-derived
addresses) compresses to 2-4 header bytes and fits into a single 802.15.4 frame.

### 2.3 Fragmentation / Reassembly (F/R)

Fragmentation is applied when `comp_len` exceeds the per-frame SCHC payload budget
`L2_MTU_SCHC` (127 bytes minus the MAC header/footer and IE overhead, computed at run time
through the framer, the same way `sicslowpan` does).

| Mode | Use | Parameters |
|------|-----|------------|
| No-ACK | Default for small multi-fragment datagrams, lowest overhead | `N` bit FCN, single window, RCS (CRC32) in the All-1 fragment |
| ACK-on-Error | Large payloads (firmware/image chunks) | `WINDOW_SIZE` tiles per window, `M` bit window field, bitmap ACK per window, bounded retransmission (`MAX_ACK_REQUESTS`) |
| ACK-Always | Not used in the evaluation | — |

Derived quantities, all known *before* the first fragment is enqueued:

- `num_frags = ceil(comp_len / tile_size)`, where `tile_size = L2_MTU_SCHC - frag_header_len`.
- `num_windows = ceil(num_frags / WINDOW_SIZE)` (ACK-on-Error).
- `ack_frames = num_windows` (ACK-on-Error, receiver to sender), `0` (No-ACK).
- **Burst indicator:** `burst = (num_frags > 1)`. The burst length in TX opportunities is
  estimated from `num_frags`, the link ETX and `ack_frames` (Section 4.2).

---

## 3. Cross-Layer SCHC-to-TSCH Interface

### 3.1 Metadata Structure

The SCHC layer fills one metadata record per outgoing datagram, before the first frame is
handed to `NETSTACK_MAC.send()`.

```c
/* src/schc/schc-tsch-meta.h */
typedef enum {
  SCHC_FRAG_NONE = 0,        /* compressed, single frame */
  SCHC_FRAG_NO_ACK,
  SCHC_FRAG_ACK_ON_ERROR,
  SCHC_FRAG_ACK_ALWAYS
} schc_frag_mode_t;

typedef enum {
  SCHC_URGENCY_BEST_EFFORT = 0,
  SCHC_URGENCY_NORMAL,
  SCHC_URGENCY_CRITICAL
} schc_urgency_t;

struct schc_tsch_meta {
  linkaddr_t next_hop;           /* MAC destination of all fragments            */
  uint8_t    rule_id;            /* SCHC Rule ID (0xFF = no compression)        */
  uint16_t   orig_len;           /* uncompressed IPv6 datagram length (bytes)   */
  uint16_t   comp_len;           /* SCHC packet length after C/D (bytes)        */
  uint8_t    num_frags;          /* number of L2 frames (1 = unfragmented)      */
  uint8_t    frag_mode;          /* schc_frag_mode_t                            */
  uint8_t    window_size;        /* tiles per window (ACK-on-Error), else 0     */
  uint8_t    ack_frames;         /* expected reverse-direction ACK frames       */
  uint8_t    expected_burst_slots; /* TX cells needed incl. ETX margin (Sec. 4.2) */
  uint8_t    urgency;            /* schc_urgency_t                              */
  uint16_t   deadline_slots;     /* relative deadline in timeslots (0 = none)   */
  uint64_t   asn_created;        /* ASN at creation (for deadline tracking)     */
};
```

### 3.2 Delivery Path

1. `sicslowpan.c output()` (SCHC mode) computes C/D and F/R, fills `struct schc_tsch_meta`,
   and calls `schc_tsch_notify(&meta)` **before** enqueuing the first fragment.
2. `schc_tsch_notify()` is a weak hook, a no-op for MSF and Orchestra. The SCHC-aware
   scheduling function implements it and makes its allocation decision (Section 4).
3. Every fragment is tagged with `PACKETBUF_ATTR_SCHC_BURST_ID` (new packetbuf attribute)
   so that `TSCH_CALLBACK_PACKET_READY` can map fragments of the same burst to the temporary
   burst cells. This is the same mechanism Orchestra uses through `select_packet`.
4. Fragment completion is reported through the MAC `sent` callback. After the last fragment
   (No-ACK), or after the final window ACK (ACK-on-Error), `schc_tsch_burst_done(burst_id)`
   triggers deallocation.

Metadata for single-frame compressed packets is also passed on, so that the scheduler can
keep them out of its traffic estimator (Section 4.4).

---

## 4. SCHC-Aware Cell Allocation Algorithm

### 4.1 Positioning against the Baselines

| Aspect | MSF (RFC 9033) | Orchestra | SCHC-aware (proposed) |
|--------|----------------|-----------|-----------------------|
| Trigger | Reactive: cell usage over `MAX_NUM_CELLS` elapsed cells | None (static rules) | Proactive: per-datagram SCHC metadata |
| Granularity | Per neighbor, cell-by-cell 6P ADD/DELETE | Per neighbor, one cell per unicast slotframe | Per burst (fragment train) plus steady-state base cells |
| Fragment bursts | Seen only after queue build-up | Serialized in 1 cell / 17 slots | Reserved before the first fragment |
| Small compressed packets | Raise the usage estimate | — | Excluded from burst provisioning |

### 4.2 Demand Estimation

For a datagram with metadata `m` towards next hop `p`:

```
tx_needed   = ceil(m.num_frags * ETX(p))          // expected TX attempts
rx_needed   = m.ack_frames                        // ACK-on-Error windows
avail       = free TX opportunities to p in the next H slots on existing cells
burst_slots = max(0, tx_needed - avail)           // = m.expected_burst_slots
```

`H` is the scheduling horizon: `m.deadline_slots` when set, otherwise one unicast
slotframe length.

### 4.3 Burst-Aware Temporary Allocation

A dedicated **burst slotframe** (handle 3, length `L_B`, a prime such as 23) carries temporary
cells. Cells are computed autonomously on both sides, with no 6P round trip on the critical path
(observation 1 in Section 1.9):

- Sender and receiver derive `k = burst_slots` timeslots from
  `hash(sender, receiver, burst_seq)` (SAX hash as in MSF autonomous cells), with
  contiguous-first placement to minimise inter-fragment gaps.
- The burst announcement (`burst_seq`, `k`) is piggybacked in the first fragment, as a
  header IE or a SCHC residue extension. The receiver installs matching RX cells when it
  receives it. Later fragments use the cells right away.
- If `m.urgency == CRITICAL` and `k` exceeds the autonomous budget `K_max`, the scheduler
  falls back to a 6P ADD with `cell_options = TX` and a lifetime set in the 6P metadata field.

### 4.4 Deallocation and Anti-Inflation

- **Fast release:** burst cells are removed on `schc_tsch_burst_done()`, or after
  `T_idle = 2 x L_B` slots without traffic, or when `asn_created + deadline_slots` has
  passed. Orphaned cells (observed with sf-simple) are thus bounded by `T_idle`.
- **Single-frame compressed packets** (`num_frags == 1`) never cause burst cells. They use
  the base cells, which come from the minimal/autonomous schedule. They are counted in a
  separate EWMA, so periodic telemetry does not inflate the negotiated cell count the way
  MSF's `NumCellsUsed` does.
- **Hysteresis:** the base allocation grows only when the single-frame EWMA load exceeds
  `LIM_HIGH` for `N_up` consecutive slotframes, and shrinks below `LIM_LOW`.

---

## 5. Experimental Evaluation Plan

### 5.1 Schedulers Compared

1. **Orchestra:** `eb_per_time_source`, `unicast_per_neighbor_rpl_ns`, `default_common`
   (stock, pinned revision).
2. **MSF:** project implementation of RFC 9033 (`src/sched/msf/`). `sf-simple` is reported
   only as the Phase 1 smoke stand-in.
3. **SCHC-aware TSCH:** proposed scheduling function (`src/sched/schc-aware/`) with the
   SCHC layer (`src/schc/`).

All three run over the same SCHC C/D + F/R layer, so that only the scheduling policy differs.
An IPHC-only Orchestra run is kept as a stock reference.

### 5.2 Traffic Profiles

| Profile | Payload | SCHC outcome | Pattern |
|---------|---------|--------------|---------|
| T1 Telemetry | 8-40 B UDP | Compressed, single frame | Periodic, 10-60 s |
| T2 Bulk | 300-1200 B | 3-12 fragments (No-ACK / ACK-on-Error) | Periodic or Poisson bursts |
| T3 Mixed | 80 % T1 + 20 % T2 | Both | Concurrent per node |

### 5.3 Scenarios

- Topologies: 10, 20 and 30 nodes, grid and random, 2-5 hops, UDGM with
  `success_ratio_rx` in {1.0, 0.9, 0.8}.
- Duration: 30 min simulated time, with the first 5 min excluded as warm-up.
- Repetitions: 10 random seeds per configuration. Results are given as mean ± 95 % CI.

### 5.4 Metrics

| Metric | Definition | Source |
|--------|------------|--------|
| Energy | Radio duty cycle `(Tx + Rx ticks) / total ticks` per node, converted to charge with a CC2420-class current model | `simple-energest` |
| PDR | Datagrams reassembled at the sink / datagrams sent (application layer, after SCHC reassembly) | `APP TX` / `APP RX` logs |
| End-to-end latency | Sink reassembly time minus source send time, from the global Cooja clock | `APP` logs |
| Cell utilization efficiency | Dedicated cells used for TX/RX / dedicated cells allocated, per slotframe cycle | `TSCH-LOG` per-slot + `CELLS` dumps |
| Control overhead | 6P transactions (and failures), IE bytes for burst announcements | 6top logs |

### 5.5 Analysis Pipeline

`simulations/*/run_*.sh` (headless Cooja) -> `logs/*.log` ->
`analysis/parse_*.py` (JSON per run) -> aggregation and plots (`analysis/`, `.venv`).

---

## 6. Threats to Validity

- Cooja native motes give no CPU/LPM energy breakdown, so energy is reported as radio time only.
- UDGM is an idealised channel. Results are checked against lossy UDGM settings.
- Per-slot TSCH logging adds CPU time on the motes. It does not change slot timing in Cooja native,
  but is disabled for timing-sensitive hardware runs.
- The MSF baseline is a project implementation. Conformance to RFC 9033 is checked with
  dedicated unit scenarios.

## 7. Open Questions

- Burst announcement encoding: header IE vs. SCHC residue extension.
- Choice of `L_B`, `K_max` and the burst slotframe's priority relative to Orchestra/MSF
  slotframes.
- Interaction of temporary burst cells with RPL parent switches during a fragment train.
