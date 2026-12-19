/*
 * Host unit tests for the SCHC layer (src/schc/).
 *   1. Compression/decompression round trips (rules 1, 2, no-compression)
 *   2. No-ACK fragmentation/reassembly (lossless and with a lost fragment)
 *   3. ACK-on-Error with artificial fragment loss and selective retransmission
 *   4. schc_tsch_notify() metadata emission
 *   5. Ephemeral cell placement: no RX/TX overlap at relays
 *   6. Hop-by-hop slot class signalling
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "schc.h"
#include "schc_comp.h"
#include "schc_rules.h"
#include "sa_cells.h"

static int passed, failed;

#define CHECK(cond, msg) do {                                   \
    if(cond) { passed++; }                                      \
    else { failed++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); } \
  } while(0)

/*---------------------------------------------------------------------------*/
/* Test network: device IID of node 2, sink = RPL root (node 1). */
#define DEV_IID 0x0202000200020002ULL

static void
make_addr(uint8_t a[16], uint64_t prefix, uint64_t iid)
{
  int i;
  for(i = 0; i < 8; i++) {
    a[i] = (uint8_t)(prefix >> (56 - 8 * i));
    a[8 + i] = (uint8_t)(iid >> (56 - 8 * i));
  }
}

static int
make_datagram(uint8_t *out, uint16_t cap, uint64_t dst_iid, uint16_t sport,
              uint16_t dport, uint16_t payload_len, uint8_t seed)
{
  uint8_t src[16], dst[16], payload[SCHC_MAX_PACKET];
  uint16_t i;

  make_addr(src, SCHC_NET_PREFIX, DEV_IID);
  make_addr(dst, SCHC_NET_PREFIX, dst_iid);
  for(i = 0; i < payload_len; i++) {
    payload[i] = (uint8_t)(seed + i * 7);
  }
  return schc_build_ipv6_udp(out, cap, src, dst, sport, dport, 64, payload, payload_len);
}

/*---------------------------------------------------------------------------*/
/* In-memory lossy link between a device endpoint and a sink endpoint.      */
#define QLEN 64
struct frame { uint8_t d[SCHC_BURST_HDR_LEN + SCHC_L2_MTU + 8]; uint16_t len; };
static struct frame upq[QLEN], downq[QLEN];
static int up_n, down_n, up_seen;
static int drop_up[16];            /* uplink frame ordinals to drop (1-based) */
static int n_drop_up;

static uint8_t delivered[SCHC_MAX_PACKET + 64];
static uint16_t delivered_len;
static uint8_t delivered_rule, delivered_frags;
static int deliveries;

static void
dev_send(void *ctx, const uint8_t *frame, uint16_t len)
{
  int i;
  (void)ctx;
  up_seen++;
  for(i = 0; i < n_drop_up; i++) {
    if(drop_up[i] == up_seen) {
      return;
    }
  }
  memcpy(upq[up_n].d, frame, len);
  upq[up_n++].len = len;
}

static void
sink_reply(void *ctx, uint64_t peer, const uint8_t *frame, uint16_t len)
{
  (void)ctx; (void)peer;
  memcpy(downq[down_n].d, frame, len);
  downq[down_n++].len = len;
}

static void
sink_deliver(void *ctx, uint64_t peer, uint8_t rule_id, const uint8_t *pkt,
             uint16_t len, uint8_t frags)
{
  (void)ctx; (void)peer;
  memcpy(delivered, pkt, len);
  delivered_len = len;
  delivered_rule = rule_id;
  delivered_frags = frags;
  deliveries++;
}

static int
dev_next_hop(void *ctx, linkaddr_t *nh, uint16_t *etx)
{
  (void)ctx;
  memset(nh, 0, sizeof(*nh));
  nh->u8[7] = 1;
  *etx = 128;
  return 1;
}

static struct schc_endpoint dev, sink;

static void
link_reset(void)
{
  up_n = down_n = up_seen = n_drop_up = 0;
  deliveries = 0;
  delivered_len = 0;
  schc_ep_init(&dev, DEV_IID, dev_send, NULL, NULL, dev_next_hop, NULL);
  schc_ep_init(&sink, SCHC_SINK_IID, NULL, sink_reply, sink_deliver, NULL, NULL);
}

/* Run the link until both queues drain; fire the sender timer when idle. */
static void
link_run(int max_timeouts)
{
  int i, guard = 0;

  while(guard++ < 100) {
    if(up_n > 0) {
      struct frame q[QLEN];
      int n = up_n;
      memcpy(q, upq, sizeof(struct frame) * n);
      up_n = 0;
      for(i = 0; i < n; i++) {
        schc_ep_input(&sink, DEV_IID, q[i].d, q[i].len);
      }
      continue;
    }
    if(down_n > 0) {
      struct frame q[QLEN];
      int n = down_n;
      memcpy(q, downq, sizeof(struct frame) * n);
      down_n = 0;
      for(i = 0; i < n; i++) {
        schc_ep_input(&dev, SCHC_SINK_IID, q[i].d, q[i].len);
      }
      continue;
    }
    if(schc_ep_waiting(&dev) && max_timeouts-- > 0) {
      schc_ep_timeout(&dev);
      continue;
    }
    break;
  }
}

/*---------------------------------------------------------------------------*/
static void
test_compression(void)
{
  uint8_t pkt[SCHC_MAX_PACKET], comp[SCHC_MAX_PACKET], back[SCHC_MAX_PACKET];
  uint8_t rule, rule2;
  int len, clen, blen;

  printf("[1] SCHC compression / decompression\n");

  /* Telemetry: 16-byte payload, mapped app port -> rule 1, 5-bit residue. */
  len = make_datagram(pkt, sizeof(pkt), SCHC_SINK_IID, 0xF0B3, SCHC_APP_PORT_TELEM, 16, 1);
  clen = schc_compress(pkt, (uint16_t)len, DEV_IID, comp, sizeof(comp), &rule);
  CHECK(rule == SCHC_RULE_SINK_MAPPED, "telemetry uses rule 1");
  CHECK(clen == 18, "telemetry 64 B -> 18 B (RuleID + 5-bit residue + 16 B payload)");
  CHECK(clen <= SCHC_L2_MTU, "compressed telemetry fits one frame");
  blen = schc_decompress(comp, (uint16_t)clen, DEV_IID, back, sizeof(back), &rule2);
  CHECK(blen == len && memcmp(back, pkt, len) == 0, "rule 1 round trip is lossless");

  /* Bulk on the second mapped port. */
  len = make_datagram(pkt, sizeof(pkt), SCHC_SINK_IID, 0xF0BF, SCHC_APP_PORT_BULK, 400, 9);
  clen = schc_compress(pkt, (uint16_t)len, DEV_IID, comp, sizeof(comp), &rule);
  CHECK(rule == SCHC_RULE_SINK_MAPPED && clen == 402, "bulk 448 B -> 402 B with rule 1");
  blen = schc_decompress(comp, (uint16_t)clen, DEV_IID, back, sizeof(back), &rule2);
  CHECK(blen == len && memcmp(back, pkt, len) == 0, "bulk round trip is lossless");

  /* Unmapped ports -> rule 2 (ports sent). */
  len = make_datagram(pkt, sizeof(pkt), SCHC_SINK_IID, 40000, 9999, 10, 3);
  clen = schc_compress(pkt, (uint16_t)len, DEV_IID, comp, sizeof(comp), &rule);
  CHECK(rule == SCHC_RULE_SINK_PORTS && clen == 15, "unmapped ports use rule 2 (32-bit residue)");
  blen = schc_decompress(comp, (uint16_t)clen, DEV_IID, back, sizeof(back), &rule2);
  CHECK(blen == len && memcmp(back, pkt, len) == 0, "rule 2 round trip is lossless");

  /* Destination is not the sink -> no-compression rule. */
  len = make_datagram(pkt, sizeof(pkt), 0x1122334455667788ULL, 0xF0B1, 5683, 8, 5);
  clen = schc_compress(pkt, (uint16_t)len, DEV_IID, comp, sizeof(comp), &rule);
  CHECK(rule == SCHC_RULE_NO_COMPRESSION && clen == len + 1, "fallback to no-compression");
  blen = schc_decompress(comp, (uint16_t)clen, DEV_IID, back, sizeof(back), &rule2);
  CHECK(blen == len && memcmp(back, pkt, len) == 0, "no-compression round trip");

  /* Corrupted checksum cannot be recomputed -> must not use a COMPUTE rule. */
  len = make_datagram(pkt, sizeof(pkt), SCHC_SINK_IID, 0xF0B1, 5683, 8, 5);
  pkt[47] ^= 0x5A;
  clen = schc_compress(pkt, (uint16_t)len, DEV_IID, comp, sizeof(comp), &rule);
  CHECK(rule == SCHC_RULE_NO_COMPRESSION, "bad checksum falls back (lossless C/D)");
}
/*---------------------------------------------------------------------------*/
static void
test_noack(void)
{
  uint8_t pkt[SCHC_MAX_PACKET];
  int len, n;

  printf("[2] No-ACK fragmentation / reassembly\n");
  link_reset();
  len = make_datagram(pkt, sizeof(pkt), SCHC_SINK_IID, 0xF0B2, SCHC_APP_PORT_BULK, 400, 11);
  n = schc_ep_send(&dev, pkt, (uint16_t)len, SCHC_FRAG_NO_ACK, SCHC_URGENCY_NORMAL);
  CHECK(n == 9, "402 B SCHC packet -> 9 fragments (48 B tiles)");
  CHECK(!schc_ep_waiting(&dev), "No-ACK sender does not wait for ACKs");
  link_run(0);
  CHECK(deliveries == 1 && delivered_len == len && memcmp(delivered, pkt, len) == 0,
        "reassembled datagram identical to the original");
  CHECK(delivered_frags == 9 && delivered_rule == SCHC_RULE_SINK_MAPPED,
        "receiver reports 9 fragments and C/D rule 1");
  CHECK(down_n == 0, "No-ACK receiver sends no ACK");

  /* Lose fragment #4: RCS mismatch, datagram discarded. */
  link_reset();
  drop_up[n_drop_up++] = 4;
  schc_ep_send(&dev, pkt, (uint16_t)len, SCHC_FRAG_NO_ACK, SCHC_URGENCY_NORMAL);
  link_run(0);
  CHECK(deliveries == 0 && sink.rx_fail == 1, "lost No-ACK fragment detected by RCS");

  /* Next datagram (new DTag) from the same device is received correctly. */
  schc_ep_send(&dev, pkt, (uint16_t)len, SCHC_FRAG_NO_ACK, SCHC_URGENCY_NORMAL);
  link_run(0);
  CHECK(deliveries == 1, "receiver recovers on the next DTag");
}
/*---------------------------------------------------------------------------*/
static void
test_aoe(void)
{
  uint8_t pkt[SCHC_MAX_PACKET];
  int len, n;

  printf("[3] ACK-on-Error with fragment loss and retransmission\n");

  /* (a) lossless: single C=1 ACK */
  link_reset();
  len = make_datagram(pkt, sizeof(pkt), SCHC_SINK_IID, 0xF0B2, SCHC_APP_PORT_BULK, 400, 21);
  n = schc_ep_send(&dev, pkt, (uint16_t)len, SCHC_FRAG_ACK_ON_ERROR, SCHC_URGENCY_NORMAL);
  CHECK(n == 9 && schc_ep_waiting(&dev), "AoE sends 9 fragments and waits");
  link_run(0);
  CHECK(deliveries == 1 && memcmp(delivered, pkt, len) == 0, "lossless AoE delivery");
  CHECK(!schc_ep_waiting(&dev) && dev.tx.tiles_retx == 0, "C=1 ACK closes the session");

  /* (b) lose tile 2 (window 0, detected at its All-0), tile 7 (window 1)
   *     and the first All-1 carrying tile 8 (re-sent after the window-0 ACK). */
  link_reset();
  drop_up[n_drop_up++] = 3;   /* tile 2 */
  drop_up[n_drop_up++] = 9;   /* All-1 (tile 8) */
  drop_up[n_drop_up++] = 8;   /* tile 7 */
  schc_ep_send(&dev, pkt, (uint16_t)len, SCHC_FRAG_ACK_ON_ERROR, SCHC_URGENCY_NORMAL);
  link_run(SCHC_MAX_ACK_REQUESTS);
  CHECK(deliveries == 1 && delivered_len == len && memcmp(delivered, pkt, len) == 0,
        "full reassembly after selective retransmission");
  CHECK(dev.tx.tiles_retx == 2, "exactly the two lost regular tiles retransmitted");
  CHECK(!schc_ep_waiting(&dev), "session completed");

  /* (c) lose the All-0 fragment of window 0 (tile 6); the gap is reported
   *     by the completeness check triggered by All-1. */
  link_reset();
  drop_up[n_drop_up++] = 7;   /* tile 6 = FCN 0 of window 0 */
  schc_ep_send(&dev, pkt, (uint16_t)len, SCHC_FRAG_ACK_ON_ERROR, SCHC_URGENCY_NORMAL);
  link_run(SCHC_MAX_ACK_REQUESTS);
  CHECK(deliveries == 1 && dev.tx.tiles_retx == 1, "lost All-0 recovered");

  /* (d) all downlink lost: sender aborts after MAX_ACK_REQUESTS. */
  link_reset();
  for(n = 1; n <= 16; n++) {
    drop_up[n_drop_up++] = n;
  }
  schc_ep_send(&dev, pkt, (uint16_t)len, SCHC_FRAG_ACK_ON_ERROR, SCHC_URGENCY_NORMAL);
  link_run(SCHC_MAX_ACK_REQUESTS + 2);
  CHECK(deliveries == 0 && !schc_ep_waiting(&dev), "sender aborts when nothing gets through");
}
/*---------------------------------------------------------------------------*/
static struct schc_tsch_meta events[64];
static int n_events;

static void
capture(const struct schc_tsch_meta *m)
{
  if(n_events < 64) {
    events[n_events++] = *m;
  }
}

static void
test_notify(void)
{
  uint8_t pkt[SCHC_MAX_PACKET];
  int len, i, frag_tx = 0, last_flags = 0, start = -1, end = -1;

  printf("[4] schc_tsch_notify() metadata\n");
  link_reset();
  schc_tsch_register(capture);
  n_events = 0;

  len = make_datagram(pkt, sizeof(pkt), SCHC_SINK_IID, 0xF0B4, SCHC_APP_PORT_TELEM, 16, 2);
  schc_ep_send(&dev, pkt, (uint16_t)len, SCHC_FRAG_NO_ACK, SCHC_URGENCY_BEST_EFFORT);
  CHECK(n_events == 1 && events[0].event == SCHC_TSCH_EV_SINGLE, "telemetry -> one SINGLE event");
  CHECK(events[0].num_frags == 1 && events[0].comp_len == 18 && events[0].orig_len == 64 &&
        events[0].frag_mode == SCHC_FRAG_NONE, "SINGLE carries sizes and no F/R mode");
  CHECK(events[0].peer_addr.u8[7] == 1 && events[0].expected_burst_slots == 1,
        "SINGLE carries next hop and 1 expected slot");

  n_events = 0;
  len = make_datagram(pkt, sizeof(pkt), SCHC_SINK_IID, 0xF0B4, SCHC_APP_PORT_BULK, 400, 2);
  schc_ep_send(&dev, pkt, (uint16_t)len, SCHC_FRAG_ACK_ON_ERROR, SCHC_URGENCY_NORMAL);
  link_run(SCHC_MAX_ACK_REQUESTS);
  for(i = 0; i < n_events; i++) {
    if(events[i].event == SCHC_TSCH_EV_BURST_START) start = i;
    if(events[i].event == SCHC_TSCH_EV_BURST_END) end = i;
    if(events[i].event == SCHC_TSCH_EV_FRAG_TX) {
      frag_tx++;
      last_flags += events[i].is_last_frag;
    }
  }
  CHECK(start == 0, "BURST_START emitted before the first fragment");
  CHECK(events[0].num_frags == 9 && events[0].frag_mode == SCHC_FRAG_ACK_ON_ERROR &&
        events[0].window_size == 7 && events[0].ack_frames == 2,
        "BURST_START: 9 frags, AoE, window 7, 2 ACK windows");
  CHECK(events[0].expected_burst_slots == 11 && events[0].comp_len == 402 &&
        events[0].rule_id == SCHC_RULE_SINK_MAPPED, "BURST_START: 11 expected slots, 402 B, rule 1");
  CHECK(frag_tx == 9 && last_flags == 1 && events[9].is_last_frag && events[9].frag_index == 8,
        "9 FRAG_TX events, is_last_frag only on the last one");
  CHECK(end == n_events - 1 && events[end].success == 1, "BURST_END reports success");
  schc_tsch_register(NULL);
}
/*---------------------------------------------------------------------------*/
#define L_B   23
#define K_MAX 4
#define N_CH  3

/* Cooja EUI-64 of a node: the node ID repeated in each 16-bit group. */
static void
eui(uint8_t a[8], uint16_t id)
{
  int i;
  for(i = 0; i < 4; i++) {
    a[2 * i] = (uint8_t)(id >> 8);
    a[2 * i + 1] = (uint8_t)id;
  }
}

static uint32_t
cells_mask(uint16_t tx, uint16_t rx, uint8_t cls, uint8_t k, struct sa_placement *p)
{
  uint8_t a[8], b[8], n, j;
  uint16_t ts[L_B];
  uint32_t m = 0;

  eui(a, tx);
  eui(b, rx);
  n = sa_cells_place(a, b, 8, cls, k, L_B, N_CH, p, ts);
  for(j = 0; j < n; j++) {
    m |= 1UL << ts[j];
  }
  return m;
}

static int
popcount(uint32_t x)
{
  int n = 0;
  for(; x != 0; x &= x - 1) n++;
  return n;
}

static void
test_relay_cells(void)
{
  struct sa_placement p, q;
  uint32_t rx, tx;
  int child, relay, parent, depth, overlap = 0, same_cls_overlap = 0, short_alloc = 0;
  int bad_range = 0, ch_mismatch = 0, asymmetric = 0;
  uint8_t cr, ct;

  printf("[5] relay RX/TX ephemeral cell separation\n");

  /* Phase 2 regression: child 4 -> relay 2 -> root 1. */
  rx = cells_mask(4, 2, sa_cells_tx_class(2, 0), K_MAX, &p);
  tx = cells_mask(2, 1, sa_cells_tx_class(1, 0), K_MAX, &q);
  CHECK((rx & tx) == 0, "4 -> 2 -> 1: RX and TX cells are disjoint at relay 2");
  CHECK(popcount(rx) == K_MAX && popcount(tx) == K_MAX, "4 -> 2 -> 1: all 4/4 cells usable");

  /* Exhaustive: every child/relay/parent triple of 30 nodes, depths 2..6. */
  for(child = 1; child <= 30; child++) {
    for(relay = 1; relay <= 30; relay++) {
      for(parent = 1; parent <= 30; parent++) {
        if(child == relay || relay == parent || child == parent) {
          continue;
        }
        for(depth = 2; depth <= 6; depth++) {
          cr = sa_cells_tx_class((uint8_t)depth, 0);
          ct = sa_cells_tx_class((uint8_t)(depth - 1), (uint8_t)(1 << cr));
          rx = cells_mask((uint16_t)child, (uint16_t)relay, cr, K_MAX, &p);
          tx = cells_mask((uint16_t)relay, (uint16_t)parent, ct, K_MAX, &q);
          overlap += (rx & tx) != 0;
          short_alloc += popcount(rx) != K_MAX || popcount(tx) != K_MAX;
          bad_range += (rx | tx) >> L_B != 0 || p.ch < 1 || p.ch > N_CH;
        }
        /* Same class on both hops (no parity rule) does collide. */
        same_cls_overlap += (cells_mask((uint16_t)child, (uint16_t)relay, 0, K_MAX, &p) &
                             cells_mask((uint16_t)relay, (uint16_t)parent, 0, K_MAX, &q)) != 0;
        /* Children of one receiver share its channel offset. */
        cells_mask((uint16_t)child, (uint16_t)relay, 0, K_MAX, &p);
        cells_mask((uint16_t)parent, (uint16_t)relay, 0, K_MAX, &q);
        ch_mismatch += p.ch != q.ch;
      }
      if(child != relay) {
        asymmetric += cells_mask((uint16_t)child, (uint16_t)relay, 0, K_MAX, &p) !=
                      cells_mask((uint16_t)relay, (uint16_t)child, 0, K_MAX, &q);
      }
    }
  }
  CHECK(overlap == 0, "no RX/TX overlap for any relay triple and depth");
  CHECK(short_alloc == 0, "every link always gets its k distinct cells");
  CHECK(bad_range == 0, "timeslots and channel offsets in range");
  CHECK(same_cls_overlap > 0, "the test detects overlaps when the class rule is absent");
  CHECK(ch_mismatch == 0, "channel offset depends on the receiver only");
  CHECK(asymmetric > 0, "placement is direction-aware (src, dst)");

  /* Stale depth: secondary class, or no burst cells at all. */
  CHECK(sa_cells_tx_class(3, 0) == 1 && sa_cells_tx_class(2, 0) == 0, "class = depth parity");
  CHECK(sa_cells_tx_class(1, 1 << 1) == 0, "preferred class busy with RX -> other class");
  CHECK(sa_cells_tx_class(1, 3) == SA_CLASS_NONE, "both classes busy with RX -> no burst cells");
  CHECK(sa_cells_tx_class(SA_DEPTH_NONE, 0) == SA_CLASS_NONE, "unknown depth -> no burst cells");
  CHECK(cells_mask(4, 2, SA_CLASS_NONE, K_MAX, &p) == 0, "invalid class places no cell");
  CHECK(popcount(cells_mask(4, 2, 0, 200, &p)) == L_B / 2, "k is clipped to the class size");
}
/*---------------------------------------------------------------------------*/
static uint8_t
fixed_class(const linkaddr_t *peer)
{
  return peer->u8[7] & 1;
}

static void
test_class_signalling(void)
{
  linkaddr_t peer;

  printf("[6] hop-by-hop slot class signalling\n");
  CHECK(schc_tsch_class_to_tc(0) == 0x0C && schc_tsch_class_to_tc(1) == 0x1C,
        "classes use local-use DSCPs 000011 / 000111, ECN = 0");
  CHECK(schc_tsch_tc_to_class(schc_tsch_class_to_tc(0)) == 0 &&
        schc_tsch_tc_to_class(schc_tsch_class_to_tc(1)) == 1, "codec round trip");
  CHECK(schc_tsch_tc_to_class(schc_tsch_class_to_tc(SCHC_SLOT_CLASS_NONE)) ==
        SCHC_SLOT_CLASS_NONE && schc_tsch_tc_to_class(0xB8) == SCHC_SLOT_CLASS_NONE,
        "default and foreign traffic classes decode to 'not signalled'");
  memset(&peer, 0, sizeof(peer));
  peer.u8[7] = 3;
  CHECK(schc_tsch_tx_class(&peer) == SCHC_SLOT_CLASS_NONE, "no scheduler -> not signalled");
  schc_tsch_register_class(fixed_class);
  CHECK(schc_tsch_tx_class(&peer) == 1, "registered scheduler provides the class");
  schc_tsch_register_class(NULL);
}
/*---------------------------------------------------------------------------*/
int
main(void)
{
  test_compression();
  test_noack();
  test_aoe();
  test_notify();
  test_relay_cells();
  test_class_signalling();
  printf("\nSCHC unit tests: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
