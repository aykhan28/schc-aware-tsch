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
 Application datagram (IPv6/UDP, logical)     traffic profiles, metrics logging
 SCHC C/D + F/R endpoint  [this project]      src/schc/ (schc.c, schc_net.c)
 ---------------------------------------------------------------------------
 UDP carrier (port 0xF0BA, 1 frame/fragment)  os/net/ipv6 (stock)
 IPv6 / RPL-Lite (non-storing)                os/net/routing/rpl-lite
   + per-hop IP hook -> struct schc_tsch_meta (cross-layer, Section 3)
 6LoWPAN IPHC (FRAG disabled)                 os/net/ipv6/sicslowpan.c   (stock)
 ---------------------------------------------------------------------------
 Scheduling:  Orchestra | MSF | SCHC-aware    os/services/orchestra, src/sched/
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
- Phase 2: an RFC 9033 MSF is implemented in `src/sched/msf/` (Section 6.2). It includes autonomous
  cells (SAX hash) and negotiated cells adapted on `NumCellsUsed/NumCellsElapsed` with
  `LIM_NUMCELLSUSED_HIGH/LOW`. It serves as the reactive baseline. Housekeeping RELOCATE
  is not implemented.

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

*Design as implemented in Phase 2.* The initial plan was a `SICSLOWPAN_COMPRESSION_SCHC` mode
inside `sicslowpan.c`. That plan was replaced by an end-to-end **SCHC-over-UDP carrier**, so that
the pinned Contiki-NG tree (`third_party/`) stays unmodified:

- The device builds its logical IPv6/UDP datagram (source = its global address, destination =
  RPL root). The SCHC endpoint compresses and, if needed, fragments it. Each SCHC packet or
  fragment travels in one carrier UDP datagram on port `0xF0BA`. IPHC compresses that port to
  4 bits.
- Carrier frame = 2-byte **burst header** `[burst_len][burst_idx]` + one SCHC packet,
  fragment or ACK. The first SCHC byte is always the Rule ID.
- `SCHC_L2_MTU = 62` SCHC bytes per frame, and 6LoWPAN fragmentation is disabled
  (`SICSLOWPAN_CONF_FRAG 0`). One SCHC fragment is therefore exactly one 802.15.4 frame on every
  hop, so `num_frags` equals the number of L2 frames.
- **Dispatch separation:** SCHC traffic is identified by its UDP port. It never enters the
  6LoWPAN dispatch space, so it cannot collide with IPHC or with the IE-only 6P frames that
  stock Contiki-NG passes to `sicslowpan` (observation 2: `unknown dispatch 0x00`).
- Carrier overhead (MAC header, IPHC, UDP NHC, burst header) is the same for all three
  schedulers. It therefore does not bias the scheduling comparison. A native 802.15.4 SCHC
  dispatch remains possible future work.

### 2.2 Compression / Decompression (C/D)

- **Static context:** a compile-time rule table shared by all nodes
  (`src/schc/schc_rules.c`). Each rule has a Rule ID and 14 field descriptors
  (FID, FL, MO, MO argument, CDA, TV, mapping) for the IPv6 and UDP headers. Direction is
  implicit (uplink): Dev = source, App = sink.
- **Rule ID:** fixed-length (8 bit) in the first implementation.
  `rule_id = 0xFF` is reserved for the *no-compression* rule.
- **Matching:** first-match over the rule table. Supported MOs: `equal`, `ignore`,
  `MSB(x)`, `match-mapping`. Supported CDAs: `not-sent`, `value-sent`, `LSB`,
  `mapping-sent`, `compute` (IPv6 payload length, UDP length/checksum) and `DevIID`.
  `DevIID` derives the IID from the carrier source address. A rule matches only if computed
  fields can be reproduced exactly (valid lengths and checksum), which keeps C/D lossless.
- **Rules:** `1` sink-mapped: Dev port `MSB(12)` + 4-bit LSB, App port mapped to
  {5683, 5684} with a 1-bit index, so the residue is 5 bits. `2` sink-ports: both ports sent,
  32-bit residue. `0xFF`: no compression.
- **Output:** the SCHC packet is `Rule ID || compression residue || payload`, with
  `comp_len = bytes(rule_id + residue + payload)`.

Measured (unit tests): 16 B telemetry, 64 B IPv6/UDP datagram -> **18 B** SCHC packet, one frame.
400 B bulk, 448 B datagram -> 402 B SCHC packet -> 9 fragments.

### 2.3 Fragmentation / Reassembly (F/R)

Fragmentation is applied when `comp_len > SCHC_L2_MTU` (62 B). Tiles are 48 B. Header fields:
RuleID 8 bits, DTag `T=8`. No-ACK uses `N=1`. ACK-on-Error uses `M=2`, `N=3` and
`WINDOW_SIZE=7` (FCN 6..0, All-1 = 7). The RCS is a CRC32 carried in the All-1 fragment, which
also carries the last tile. ACK-on-Error ACKs use their own Rule ID (22), because the UDP
carrier is bidirectional. Formats and state machines are in `src/schc/schc_frag.[ch]`:

- *Receiver:* an All-0 with missing tiles triggers an ACK (ACK-on-Error). On All-1, it checks
  windows in order, then the RCS. Success gives `C=1`. Otherwise it returns the bitmap of the
  first incomplete window.
- *Sender:* on an ACK with `C=0` it retransmits the missing tiles, then re-sends All-1 as the ACK
  request. On timeout (12 s) it re-sends All-1. It sends a Sender-Abort after
  `MAX_ACK_REQUESTS = 4` attempts, or when the bitmap is complete but the RCS failed.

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

Defined in `src/schc/schc_tsch_if.h`:

```c
typedef enum {
  SCHC_TSCH_EV_SINGLE = 0,  /* compressed datagram fits one frame          */
  SCHC_TSCH_EV_BURST_START, /* fragmented datagram, before the first frame */
  SCHC_TSCH_EV_FRAG_TX,     /* origin handed one fragment to the stack     */
  SCHC_TSCH_EV_HOP_TX,      /* carrier frame leaving this node (any hop)   */
  SCHC_TSCH_EV_HOP_RX,      /* carrier frame received from a neighbor      */
  SCHC_TSCH_EV_BURST_END    /* F/R session finished (success or abort)     */
} schc_tsch_event_t;

struct schc_tsch_meta {
  linkaddr_t peer_addr;            /* L2 next hop (TX) or previous hop (RX)     */
  uint8_t    event;                /* schc_tsch_event_t                         */
  uint8_t    rule_id;              /* C/D rule (origin) or F/R rule (per hop)   */
  uint16_t   orig_len;             /* uncompressed IPv6 datagram length         */
  uint16_t   comp_len;             /* SCHC packet length after C/D              */
  uint8_t    num_frags;            /* frames in this burst (1 = unfragmented)   */
  uint8_t    frag_index;           /* index of this frame within the burst      */
  uint8_t    is_last_frag;         /* 1 if this is the last frame of the burst  */
  uint8_t    frag_mode;            /* NONE / NO_ACK / ACK_ON_ERROR              */
  uint8_t    window_size;          /* tiles per window (ACK-on-Error), else 0   */
  uint8_t    ack_frames;           /* expected reverse-direction ACK frames     */
  uint8_t    expected_burst_slots; /* ceil(n * ETX) + ack_frames                */
  uint8_t    urgency;              /* BEST_EFFORT / NORMAL / CRITICAL           */
  uint8_t    success;              /* BURST_END only                            */
  uint16_t   deadline_slots;       /* relative deadline in timeslots (0 = none) */
  uint64_t   asn_created;          /* ASN at notification (Contiki builds)      */
};

void schc_tsch_register(schc_tsch_handler_t handler);  /* single consumer */
void schc_tsch_notify(const struct schc_tsch_meta *meta);
```

### 3.2 Delivery Path

1. **Origin (SCHC endpoint, `schc.c`).** Before the first frame it emits `SINGLE`, with sizes
   and next hop, or `BURST_START`, with `num_frags`, mode, window, `ack_frames` and
   `expected_burst_slots`. It then emits one `FRAG_TX` per handed-down frame
   (`is_last_frag` set on the last one) and `BURST_END` when an F/R session finishes.
2. **Every hop (`schc_net.c`).** A `netstack_ip_packet_processor` inspects each carrier datagram
   that leaves or enters the node (origin, relay or sink). It turns the burst header into a
   `HOP_TX` record (peer = L2 next hop, from `tcpip_output`) or a `HOP_RX` record (peer =
   `PACKETBUF_ADDR_SENDER`). This lets relays act on bursts they only forward, with no
   per-packet packetbuf attribute and no change to Contiki-NG.
3. The registered consumer (`schc_aware.c`) allocates cells on `HOP_TX`/`HOP_RX` and only
   records the origin-level events. Orchestra and MSF builds register no consumer.
4. Unit test `[4]` in `tests/unit/test_schc.c` checks the origin event sequence
   (`BURST_START` -> 9 x `FRAG_TX` with a single `is_last_frag` -> `BURST_END(success)`).

---

## 4. SCHC-Aware Cell Allocation Algorithm

### 4.1 Positioning against the Baselines

| Aspect | MSF (RFC 9033) | Orchestra | SCHC-aware (proposed) |
|--------|----------------|-----------|-----------------------|
| Trigger | Reactive: cell usage over `MAX_NUM_CELLS` elapsed cells | None (static rules) | Proactive: per-datagram SCHC metadata |
| Granularity | Per neighbor, cell-by-cell 6P ADD/DELETE | Per neighbor, one cell per unicast slotframe | Per burst (fragment train) plus steady-state base cells |
| Fragment bursts | Seen only after queue build-up | Serialized in 1 cell / 17 slots | Ephemeral cells from the first fragment on, at every hop |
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

Phase 2 implementation: `expected_burst_slots = ceil(remaining * ETX) + ack_frames`, from
link-stats ETX. The cell count per hop is bounded by this value, by `remaining - 1` and by
`K_MAX` (Section 4.3). The `avail` term (existing base cells within `H`) is not yet subtracted.

### 4.3 Burst-Aware Temporary Allocation

A dedicated **burst slotframe** (handle 2, length `L_B = 23`) carries the ephemeral cells.
They are computed autonomously on both sides, with no 6P round trip on the critical path
(observation 1 in Section 1.9). Placement is a pure function in `sa_cells.c`:

```
slot(j) = 2 * ((H(tx, rx) + j) mod floor(L_B / 2)) + class      j = 0 .. k-1
channel = 1 + H(rx) mod 3                                       (0 = minimal cell)
k       = min(remaining - 1, expected_burst_slots - 1, K_MAX = 4)
```

- **Relay rule (slot classes).** Even and odd timeslots form two classes. A directed link uses
  one class only, and classes alternate from hop to hop. A relay therefore never holds RX and TX
  burst cells in the same timeslot. The sender takes its class from its hop depth (parity). If its
  own RX burst cells already use that class (stale depth after a topology change), it takes the
  other one. If both are taken, the burst stays on the base schedule.
- **Hop depth.** RPL rank is not a hop count under MRHOF. A node learns its depth from the hop
  limit of packets sent by the root (DAO-ACK, SCHC ACK), whether it receives or forwards them.
- **Class signalling.** The sender writes its class into the IPv6 Traffic Class of every burst
  frame, at every hop (DSCP `000011` or `000111`, local-use pool). No transport checksum covers
  this field. IPHC carries it in one byte. Both ends of a link thus agree even if a depth is
  stale. A receiver whose own TX cells use the signalled class refuses (`SA REFUSE`).
- **Shared receivers.** The channel offset depends on the receiver only. If cells of two children
  coincide, one RX cell serves both, and the TX cells are SHARED so that backoff resolves
  collisions.
- **Burst announcement:** the burst header `[burst_len][burst_idx]` in every carrier frame.
  The receiver installs its RX cells when it receives the first fragment (`HOP_RX`). The first
  frame of a burst travels on the base schedule.
- **Sender activation:** the sender installs its TX cells only once the link-layer ACK counter
  towards the peer increases (link-stats, polled every 20 ms), that is, once the receiver is known
  to listen.
- The CRITICAL-urgency fallback to 6P ADD is not implemented (Section 8).

### 4.4 Deallocation and Anti-Inflation

- **RX release:** on the last fragment (`is_last_frag`), after `SA_RX_IDLE = 2.5 s` without
  traffic, or after a lifetime of 8 s. The idle bound covers two base slotframes: if the L2 ACK
  of the first fragment is lost, the sender retries only on its next base cell, 1.01 s later.
- **TX release:** as soon as the last fragment has left the FIFO neighbor queue. Packets
  queued behind it are counted through MSF's `PACKET_READY` hook. This rule is needed because
  the receiver frees its RX cells on the last fragment. In the first Phase 2 run, a telemetry
  frame queued behind a burst was sent on a TX cell the receiver had already freed, and was
  dropped after 8 attempts.
- **Deaf receiver:** if one frame needs 4 attempts on burst cells, the sender releases them and
  falls back to base cells, before the MAC drops the frame after 8 attempts.
- **Single-frame compressed packets** (`num_frags == 1`) never cause burst cells. Every burst
  frame is subtracted from MSF's `NumCellsUsed` (`msf_exclude_tx()`), so only single-frame
  traffic drives the negotiated base allocation.

---

## 5. Experimental Evaluation

This is the Phase 3 matrix as executed. Results are in [`results_phase3.md`](results_phase3.md).

### 5.1 Schedulers Compared

1. **Orchestra**, rules `eb_per_time_source`, receiver-based unicast for RPL non-storing mode
   (with corrected link removal, Section 6.4) and `default_common`. Two variants: unicast period
   17 slots (default) and 7 slots.
2. **MSF**, project implementation of RFC 9033 with the recommended constants.
3. **SCHC-aware**, the proposed scheduler on top of the same MSF.

All variants run over the same SCHC C/D + F/R layer, so that only the scheduling policy differs.

### 5.2 Traffic Profiles

Per node (all nodes except the root), with random phases. Odd node IDs use ACK-on-Error, even
node IDs use No-ACK.

| Profile | Telemetry (16 B, 1 frame) | Bulk (400 B, 9 fragments) |
|---------|---------------------------|---------------------------|
| `telemetry` | every 10 s | none |
| `mixed` | every 20 s | every 120 s |
| `burst` | every 60 s | every 40 s |

### 5.3 Scenarios

- `mixed` at 10, 20 and 30 nodes. `telemetry` and `burst` at 20 nodes.
- Random multi-hop topologies at constant density (1300 m2 per node), 50 m range, 100 m
  interference range. The topology depends on size and seed only, so schedulers are compared on
  identical networks (`simulations/phase3_matrix/topology.py`).
- UDGM with `success_ratio_rx = 0.85`. In Cooja this is the reception probability at full range;
  at distance `d` it is `1 - (d / 50)^2 * 0.15`. ACKs are subject to the same loss.
- 1800 s per run, the first 300 s excluded. Seeds 1-10 cover all 5 scenarios x 4 variants (200 runs).
  Seeds 11-20 extend `mixed` at 20 and 30 nodes and `burst` at 20 nodes (120 runs), with frozen code.
- Primary results use seeds 3-20. Seeds 1-2 shared topologies with the tuning runs.

### 5.4 Metrics

| Metric | Definition |
|--------|------------|
| Delivery | Datagrams reassembled at the sink / datagrams **generated**, including those a node could not send because it had no route or its ACK-on-Error session was busy |
| PDR | Same numerator / datagrams handed to SCHC |
| Latency | Sink reassembly time minus send time (global Cooja clock), delivered datagrams only |
| Radio duty cycle | (Tx + Rx) / total time, mean over non-root nodes (`simple-energest`) |
| Radio time per byte | Radio-on time of all non-root nodes / delivered application bytes |
| RX cell use | Frames received / scheduled RX cell occurrences in the unicast slotframes |

### 5.5 Analysis Pipeline

`run_matrix.py` (parallel, resumable) -> `logs/phase3_matrix/*.log` -> `extract_matrix.py`
(one CSV row per run) -> `stats_matrix.py` (95 % CI, Mann-Whitney U, Welch, paired Wilcoxon,
Holm and Benjamini-Hochberg correction) -> `plot_matrix.py` (figures).

---

## 6. Phase 2 Implementation and Smoke Validation

### 6.1 Source Layout

| Path | Content |
|------|---------|
| `src/schc/schc_conf.h` | Rule IDs, MTU/tile sizes, F/R parameters, host/Contiki portability |
| `src/schc/schc_bitbuf.[ch]` | MSB-first bit buffer, CRC32 (RCS) |
| `src/schc/schc_rules.[ch]` | Static context: field descriptors and rules 1, 2 |
| `src/schc/schc_comp.[ch]` | C/D for IPv6/UDP, datagram builder, UDP checksum |
| `src/schc/schc_frag.[ch]` | No-ACK and ACK-on-Error sender/receiver state machines |
| `src/schc/schc_tsch_if.[ch]` | `struct schc_tsch_meta`, `schc_tsch_notify()` |
| `src/schc/schc.[ch]` | Platform-independent SCHC endpoint (C/D + F/R + metadata) |
| `src/schc/schc_net.[ch]` | Contiki-NG binding: UDP carrier, ACK-on-Error timer, per-hop IP hook |
| `src/sched/msf/msf.[ch]` | RFC 9033 MSF (6P SF, SFID 0) |
| `src/sched/schc-aware/schc_aware.[ch]` | SCHC-aware ephemeral burst cells on top of MSF |
| `src/sched/schc-aware/sa_cells.[ch]` | Cell placement and slot classes (host-testable) |
| `src/sched/orchestra/` | Orchestra unicast rule with corrected link removal (Section 6.4) |
| `tests/unit/` | Host unit tests (ASan/UBSan, `-Werror`) |
| `simulations/phase2_smoke/` | 3-scheduler Cooja smoke scenario |
| `analysis/parse_sim_log.py` | Metric extraction and comparison table |

All modules in `src/schc/` except `schc_net.c` compile on the host. The host unit tests
(`make -C tests/unit`) cover C/D round trips, No-ACK with and without loss, ACK-on-Error with
lost tiles, a lost All-0 and a lost All-1 plus abort, and the metadata emission:
**34/34 checks pass**. Phase 3 adds relay cell separation and class signalling (53/53).

### 6.2 MSF Implementation Notes

- Slotframe 0 is the RFC 8180 minimal cell (length 31). Slotframe 1 is MSF (length 101).
  AutoRxCell is at `1 + SAX(EUI-64) mod 100`, with channel offset `(SAX >> 8) mod 16`.
  AutoTxCell is TX|SHARED, permanent towards the parent and on demand otherwise. On-demand
  cells are installed in `TSCH_CALLBACK_PACKET_READY` and removed once the neighbor queue drains.
- Negotiated cells: one ADD after joining, then ADD/DELETE whenever `NumCellsElapsed >=
  MAX_NUM_CELLS`. `NumCellsUsed` counts L2 transmission attempts to the parent, capped by
  elapsed cells. Candidate list: 5 random free cells. The responder installs its RX cell only
  after the 6P response is ACKed at L2.
- **Orphan prevention:** a timeout of an own request or `RC_ERR_SEQNUM` triggers a CLEAR at the
  next housekeeping period. Negotiated RX cells whose child stays silent for 90 periods are
  garbage-collected. Only the child initiates transactions (RFC 9033, Section 8).
- **Corrections made in Phase 3.** Multi-hop lossy runs exposed errors that the Phase 2 smoke
  run had not triggered:
  1. CLEAR and error responses were never sent, because sixtop rejects a non-NULL body of
     length 0. Every CLEAR ended in a timeout.
  2. The 6P timeout was 15 s. It now follows RFC 9033, Section 9:
     `((2^MAXBE) - 1) * MAXRETRIES * SLOTFRAME_LENGTH`, about 219 s here. With 15 s, a request
     queued behind data timed out, and the CLEAR removed cells from a congested link.
  3. Two queue entries per neighbor are reserved for 6P frames, so a congested node can still
     ask for cells.
  4. `RC_ERR_BUSY` is retried after 30-60 s (waitretry), and a request lost at L2 is retried.
- Two Contiki-NG integration findings:
  1. `SIXTOP_MAX_TRANSACTIONS` defaults to **1** per node. A parent with several children then
     fails with `sixp_trans_alloc() ... lack of memory`. Set to 6.
  2. `link_stats.cnt_total` is refreshed only on the link-stats freshness period. Current
     counters are `cnt_total + cnt_current`. Without this fix `NumCellsUsed` stayed at 0, and
     relays overflowed their queues (15/16).
- `MAX_NUM_CELLS` is the RFC default (100). The Phase 2 smoke run in Section 6.3 used 32 to show
  adaptation within 300 s.

### 6.3 Phase 2 Smoke Results

Scenario `simulations/phase2_smoke/`: 1 root/sink + 5 senders, 2-hop UDGM (lossless), 300 s,
seed 123456. Traffic is 16 B telemetry every 10 s plus 400 B bulk every 60 s (9 SCHC fragments;
odd node IDs use ACK-on-Error, even node IDs use No-ACK). Duty cycle is the mean over non-root
nodes, counting only energest periods after the node joined. The table comes from
`analysis/parse_sim_log.py`; an independent log review (`agy`) agreed.

| Metric | Orchestra | MSF | SCHC-aware |
|--------|-----------|-----|------------|
| Telemetry PDR | 1.00 | 1.00 | 1.00 |
| Telemetry latency, mean (ms) | 189 | 1373 | 718 |
| Bulk PDR (SCHC reassembly) | 1.00 | 1.00 | 1.00 |
| Bulk latency, mean / p95 (ms) | 1657 / 2041 | 6472 / 8869 | 1271 / 1795 |
| No-ACK / ACK-on-Error reassembly | 1.00 / 1.00 | 1.00 / 1.00 | 1.00 / 1.00 |
| Radio duty cycle Tx+Rx (‰) | 28.9 | 15.2 | 15.3 |
| Cells per non-root node (last dump) | 6.8 | 4.6 | 4.6 (+0 burst cells at rest) |
| Ephemeral allocations (TX / RX) | — | — | 27 / 27, all released (`done` / `last`) |

Reading: SCHC-aware keeps MSF's energy level. Its duty cycle is 47 % below Orchestra. It cuts
bulk latency by 80 % against MSF and by 23 % against Orchestra, and halves telemetry latency
against MSF, because bursts no longer occupy the base cells. Orchestra keeps the lowest
telemetry latency, thanks to its dedicated per-neighbor unicast slotframe (length 17). This
single-seed, lossless smoke run only validates the implementation. Statistical claims are
deferred to Phase 3.

### 6.4 Network Configuration for Phase 3

These settings are the same for all schedulers, unless stated otherwise:

- **RPL DAO timing:** retransmission timeout 20 s and 8 retries (RPL-lite defaults: 5 s, 5). With
  the defaults a fragment burst delays the DAO-ACK long enough to trigger a local repair, which
  detaches the whole sub-tree.
- **Orchestra unicast rule.** The in-tree `unicast_per_neighbor_rpl_ns` rule removes the TX link
  of the old parent on every parent switch. The old parent often stays an IPv6 neighbor, so its
  packets are still assigned to a timeslot that has no link. They are never sent and fill the
  shared packet buffer. `src/sched/orchestra/` contains the same rule with corrected removal.
  `make ORCHESTRA_STOCK=1` selects the in-tree rule.
- **Orchestra unicast period.** A sweep over {7, 11, 17, 31} slots at 30 nodes gave the best
  delivery with 7. Phase 3 reports both 7 slots and the default 17 slots.
- **Tables:** 32 neighbors, 40 routes, 96 links, 32 SCHC reassembly contexts.

## 7. Threats to Validity

- Cooja native motes give no CPU/LPM energy breakdown, so energy is reported as radio time only.
- UDGM is an idealised channel. Results are checked against lossy UDGM settings.
- Per-slot TSCH logging adds CPU time on the motes. It does not change slot timing in Cooja native,
  but is disabled for timing-sensitive hardware runs.
- The MSF baseline is a project implementation. Its behaviour (one negotiated cell after
  joining, usage-driven ADD/DELETE, CLEAR on timeout) is checked through the 6P events in the
  Cooja logs. It has not been formally conformance-tested against RFC 9033.
- SCHC runs end-to-end over a UDP carrier, not as a native 802.15.4 dispatch (Section 2.1).
  The carrier overhead is the same for all schedulers, but absolute frame sizes are larger
  than with link-layer SCHC.

## 8. Open Questions and Phase 3 Items

- Choice of `L_B` and `K_max`, and the burst slotframe's priority relative to the MSF
  slotframes.
- CRITICAL-urgency 6P fallback and MSF RELOCATE are not implemented.
- Interaction of temporary burst cells with RPL parent switches during a fragment train.
