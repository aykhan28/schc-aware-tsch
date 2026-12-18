#include "schc_frag.h"
#include "schc_tsch_if.h"
#include "schc_bitbuf.h"
#include <string.h>

#define WS                 SCHC_AOE_WINDOW_SIZE
#define FULL_WINDOW        ((1u << WS) - 1)
#define AOE_HDR_BITS       (SCHC_RULE_ID_BITS + SCHC_DTAG_BITS + SCHC_AOE_W_BITS + SCHC_AOE_FCN_BITS)
#define NOACK_HDR_BITS     (SCHC_RULE_ID_BITS + SCHC_DTAG_BITS + SCHC_NOACK_FCN_BITS)
#define ACK_HDR_BITS       (SCHC_RULE_ID_BITS + SCHC_DTAG_BITS + SCHC_AOE_W_BITS + 1)
#define W_ALL1             ((1u << SCHC_AOE_W_BITS) - 1)
#define MAX_ROUNDS         8

/*---------------------------------------------------------------------------*/
uint8_t
schc_frag_num_tiles(uint16_t pkt_len)
{
  return (uint8_t)((pkt_len + SCHC_TILE_SIZE - 1) / SCHC_TILE_SIZE);
}
/*---------------------------------------------------------------------------*/
static uint16_t
tile_len(const struct schc_frag_tx *tx, uint8_t t)
{
  if(t + 1 < tx->num_tiles) {
    return SCHC_TILE_SIZE;
  }
  return (uint16_t)(tx->pkt_len - (uint16_t)(tx->num_tiles - 1) * SCHC_TILE_SIZE);
}
/*---------------------------------------------------------------------------*/
/* Build fragment carrying tile t (the last tile is always sent as All-1). */
static uint16_t
build_fragment(const struct schc_frag_tx *tx, uint8_t t, uint8_t *frame)
{
  struct schc_bitbuf bb;
  uint8_t is_last = (t + 1 == tx->num_tiles);

  schc_bb_init_write(&bb, frame, SCHC_FRAG_MAX_FRAME);
  if(tx->mode == SCHC_FRAG_NO_ACK) {
    schc_bb_put(&bb, SCHC_RULE_FRAG_NOACK, SCHC_RULE_ID_BITS);
    schc_bb_put(&bb, tx->dtag, SCHC_DTAG_BITS);
    schc_bb_put(&bb, is_last ? 1 : 0, SCHC_NOACK_FCN_BITS);
  } else {
    schc_bb_put(&bb, SCHC_RULE_FRAG_AOE, SCHC_RULE_ID_BITS);
    schc_bb_put(&bb, tx->dtag, SCHC_DTAG_BITS);
    schc_bb_put(&bb, t / WS, SCHC_AOE_W_BITS);
    schc_bb_put(&bb, is_last ? SCHC_AOE_FCN_ALL1 : (uint64_t)(WS - 1 - (t % WS)),
                SCHC_AOE_FCN_BITS);
  }
  if(is_last) {
    schc_bb_put(&bb, tx->rcs, SCHC_RCS_BITS);
  }
  if(schc_bb_put_bytes(&bb, &tx->pkt[(uint16_t)t * SCHC_TILE_SIZE], tile_len(tx, t)) < 0) {
    return 0;
  }
  return schc_bb_bytes(&bb);
}
/*---------------------------------------------------------------------------*/
static void
emit_tile(struct schc_frag_tx *tx, uint8_t t, uint8_t burst_len, uint8_t idx)
{
  uint8_t frame[SCHC_FRAG_MAX_FRAME];
  uint16_t len = build_fragment(tx, t, frame);

  if(len > 0 && tx->out != NULL) {
    tx->out(tx->ctx, frame, len, burst_len, idx);
    tx->frames_sent++;
  }
}
/*---------------------------------------------------------------------------*/
int
schc_frag_tx_start(struct schc_frag_tx *tx, uint8_t mode,
                   const uint8_t *pkt, uint16_t pkt_len, uint8_t dtag,
                   schc_frame_out_fn out, void *ctx)
{
  uint8_t t;

  if(pkt_len == 0 || pkt_len > SCHC_MAX_PACKET ||
     (mode != SCHC_FRAG_NO_ACK && mode != SCHC_FRAG_ACK_ON_ERROR)) {
    return -1;
  }
  memset(tx, 0, sizeof(*tx));
  tx->num_tiles = schc_frag_num_tiles(pkt_len);
  if(mode == SCHC_FRAG_ACK_ON_ERROR && tx->num_tiles > SCHC_AOE_MAX_TILES) {
    return -1;
  }
  memcpy(tx->pkt, pkt, pkt_len);
  tx->pkt_len = pkt_len;
  tx->mode = mode;
  tx->dtag = dtag;
  tx->out = out;
  tx->ctx = ctx;
  tx->rcs = schc_crc32(pkt, pkt_len);

  for(t = 0; t < tx->num_tiles; t++) {
    emit_tile(tx, t, tx->num_tiles, t);
  }
  tx->state = (mode == SCHC_FRAG_NO_ACK) ? SCHC_TX_DONE_OK : SCHC_TX_WAIT_ACK;
  return tx->num_tiles;
}
/*---------------------------------------------------------------------------*/
static void
send_sender_abort(struct schc_frag_tx *tx)
{
  uint8_t frame[4];
  struct schc_bitbuf bb;

  schc_bb_init_write(&bb, frame, sizeof(frame));
  schc_bb_put(&bb, SCHC_RULE_FRAG_AOE, SCHC_RULE_ID_BITS);
  schc_bb_put(&bb, tx->dtag, SCHC_DTAG_BITS);
  schc_bb_put(&bb, W_ALL1, SCHC_AOE_W_BITS);
  schc_bb_put(&bb, SCHC_AOE_FCN_ALL1, SCHC_AOE_FCN_BITS);
  schc_bb_put(&bb, 0x7, 3);   /* pad with 1s */
  schc_bb_put(&bb, 0xFF, 8);
  if(tx->out != NULL) {
    tx->out(tx->ctx, frame, 4, 1, 0);
  }
}
/*---------------------------------------------------------------------------*/
schc_tx_state_t
schc_frag_tx_ack_input(struct schc_frag_tx *tx, const uint8_t *msg, uint16_t len)
{
  struct schc_bitbuf bb;
  uint64_t rule, dtag, w, c, bitmap = 0;
  uint8_t i, missing[WS], m = 0, w_last;

  if(tx->state != SCHC_TX_WAIT_ACK) {
    return (schc_tx_state_t)tx->state;
  }
  schc_bb_init_read(&bb, msg, len);
  if(schc_bb_get(&bb, &rule, SCHC_RULE_ID_BITS) < 0 || rule != SCHC_RULE_FRAG_AOE_ACK ||
     schc_bb_get(&bb, &dtag, SCHC_DTAG_BITS) < 0 || dtag != tx->dtag ||
     schc_bb_get(&bb, &w, SCHC_AOE_W_BITS) < 0 ||
     schc_bb_get(&bb, &c, 1) < 0) {
    return (schc_tx_state_t)tx->state;
  }
  if(c == 1) {
    /* Receiver-Abort is a 4-byte message with W all-1s; plain C=1 ACK is 3 bytes. */
    tx->state = (w == W_ALL1 && len == 4) ? SCHC_TX_DONE_FAIL : SCHC_TX_DONE_OK;
    return (schc_tx_state_t)tx->state;
  }
  if(schc_bb_get(&bb, &bitmap, WS) < 0) {
    return (schc_tx_state_t)tx->state;
  }

  w_last = (uint8_t)((tx->num_tiles - 1) / WS);
  for(i = 0; i < WS; i++) {
    uint8_t t = (uint8_t)(w * WS + i);
    if(t + 1 >= tx->num_tiles) {
      break;  /* last tile travels in All-1, re-sent below */
    }
    if(!((bitmap >> (WS - 1 - i)) & 1)) {
      missing[m++] = t;
    }
  }

  if(m == 0) {
    if(w == w_last) {
      /* Every tile is acknowledged but the RCS check failed: give up. */
      send_sender_abort(tx);
      tx->state = SCHC_TX_DONE_FAIL;
    }
    return (schc_tx_state_t)tx->state;
  }
  if(++tx->rounds > MAX_ROUNDS) {
    send_sender_abort(tx);
    tx->state = SCHC_TX_DONE_FAIL;
    return (schc_tx_state_t)tx->state;
  }
  tx->ack_req = 0;
  /* Retransmit the missing tiles, then the All-1 fragment as ACK request. */
  for(i = 0; i < m; i++) {
    emit_tile(tx, missing[i], (uint8_t)(m + 1), i);
    tx->tiles_retx++;
  }
  emit_tile(tx, (uint8_t)(tx->num_tiles - 1), (uint8_t)(m + 1), m);
  return (schc_tx_state_t)tx->state;
}
/*---------------------------------------------------------------------------*/
schc_tx_state_t
schc_frag_tx_timeout(struct schc_frag_tx *tx)
{
  if(tx->state != SCHC_TX_WAIT_ACK) {
    return (schc_tx_state_t)tx->state;
  }
  if(++tx->ack_req > SCHC_MAX_ACK_REQUESTS) {
    send_sender_abort(tx);
    tx->state = SCHC_TX_DONE_FAIL;
    return (schc_tx_state_t)tx->state;
  }
  /* Re-sending All-1 (with RCS and last tile) doubles as an ACK request and
   * recovers a lost All-1 in a single frame. */
  emit_tile(tx, (uint8_t)(tx->num_tiles - 1), 1, 0);
  return (schc_tx_state_t)tx->state;
}
/*---------------------------------------------------------------------------*/
/* Receiver                                                                   */
/*---------------------------------------------------------------------------*/
void
schc_frag_rx_init(struct schc_frag_rx *rx)
{
  memset(rx, 0, sizeof(*rx));
}
/*---------------------------------------------------------------------------*/
static struct schc_frag_rx_ctx *
get_ctx(struct schc_frag_rx *rx, uint64_t peer, uint8_t mode, uint8_t dtag, int *is_new)
{
  struct schc_frag_rx_ctx *c, *victim = NULL;
  uint8_t i;

  *is_new = 0;
  for(i = 0; i < SCHC_RX_CONTEXTS; i++) {
    c = &rx->c[i];
    if(c->used && c->peer == peer && c->mode == mode) {
      if(c->dtag != dtag) {
        victim = c;   /* new datagram from the same sender replaces the old one */
        break;
      }
      c->lru = ++rx->clock;
      return c;
    }
  }
  if(victim == NULL) {
    for(i = 0; i < SCHC_RX_CONTEXTS; i++) {
      c = &rx->c[i];
      if(!c->used) {
        victim = c;
        break;
      }
      if(victim == NULL || c->lru < victim->lru) {
        victim = c;
      }
    }
  }
  memset(victim, 0, offsetof(struct schc_frag_rx_ctx, last_tile));
  victim->used = 1;
  victim->peer = peer;
  victim->mode = mode;
  victim->dtag = dtag;
  victim->lru = ++rx->clock;
  *is_new = 1;
  return victim;
}
/*---------------------------------------------------------------------------*/
static void
send_ack(const struct schc_frag_rx_ctx *c, uint8_t w, uint8_t complete, uint8_t bitmap,
         schc_reply_fn reply, void *rctx)
{
  uint8_t msg[4];
  struct schc_bitbuf bb;

  if(reply == NULL) {
    return;
  }
  schc_bb_init_write(&bb, msg, sizeof(msg));
  schc_bb_put(&bb, SCHC_RULE_FRAG_AOE_ACK, SCHC_RULE_ID_BITS);
  schc_bb_put(&bb, c->dtag, SCHC_DTAG_BITS);
  schc_bb_put(&bb, w, SCHC_AOE_W_BITS);
  schc_bb_put(&bb, complete ? 1 : 0, 1);
  if(!complete) {
    schc_bb_put(&bb, bitmap, WS);
  }
  reply(rctx, msg, schc_bb_bytes(&bb));
}
/*---------------------------------------------------------------------------*/
static uint8_t
window_bitmap(const struct schc_frag_rx_ctx *c, uint8_t w)
{
  uint8_t i, bm = 0;

  for(i = 0; i < WS; i++) {
    if((c->have >> (w * WS + i)) & 1) {
      bm |= (uint8_t)(1 << (WS - 1 - i));
    }
  }
  return bm;
}
/*---------------------------------------------------------------------------*/
/* AoE completeness check, run on All-1 reception. */
static schc_rx_status_t
aoe_check(struct schc_frag_rx_ctx *c, schc_reply_fn reply, void *rctx,
          uint8_t *out, uint16_t out_cap, uint16_t *out_len)
{
  uint8_t w, k = 0, bm;
  uint16_t n_tiles, len;

  for(w = 0; w < c->w_last; w++) {
    bm = window_bitmap(c, w);
    if(bm != FULL_WINDOW) {
      send_ack(c, w, 0, bm, reply, rctx);
      return SCHC_RX_PENDING;
    }
  }
  bm = window_bitmap(c, c->w_last);
  while(k < WS && ((bm >> (WS - 1 - k)) & 1)) {
    k++;
  }
  if((uint8_t)(bm << k) & FULL_WINDOW) {
    /* A later tile arrived but an earlier one is missing. */
    send_ack(c, c->w_last, 0, bm, reply, rctx);
    return SCHC_RX_PENDING;
  }
  n_tiles = (uint16_t)(c->w_last * WS + k + 1);
  len = (uint16_t)((n_tiles - 1) * SCHC_TILE_SIZE + c->last_len);
  if(len > out_cap || len > SCHC_MAX_PACKET) {
    return SCHC_RX_FAILED;
  }
  memcpy(&c->buf[(n_tiles - 1) * SCHC_TILE_SIZE], c->last_tile, c->last_len);
  if(schc_crc32(c->buf, len) != c->rcs) {
    send_ack(c, c->w_last, 0, bm, reply, rctx);
    return SCHC_RX_PENDING;
  }
  memcpy(out, c->buf, len);
  *out_len = len;
  c->complete = 1;
  send_ack(c, c->w_last, 1, 0, reply, rctx);
  return SCHC_RX_COMPLETE;
}
/*---------------------------------------------------------------------------*/
static schc_rx_status_t
aoe_input(struct schc_frag_rx *rx, uint64_t peer, struct schc_bitbuf *bb, uint16_t len,
          schc_reply_fn reply, void *rctx, uint8_t *out, uint16_t out_cap,
          uint16_t *out_len, uint8_t *frags_rx)
{
  struct schc_frag_rx_ctx *c;
  uint64_t dtag, w, fcn, rcs;
  uint32_t payload_bits;
  int is_new;

  if(schc_bb_get(bb, &dtag, SCHC_DTAG_BITS) < 0 ||
     schc_bb_get(bb, &w, SCHC_AOE_W_BITS) < 0 ||
     schc_bb_get(bb, &fcn, SCHC_AOE_FCN_BITS) < 0) {
    return SCHC_RX_FAILED;
  }
  payload_bits = schc_bb_remaining(bb);
  c = get_ctx(rx, peer, SCHC_FRAG_ACK_ON_ERROR, (uint8_t)dtag, &is_new);
  c->frags_rx++;
  *frags_rx = c->frags_rx;

  if(fcn == SCHC_AOE_FCN_ALL1) {
    if(w == W_ALL1 && len == 4) {
      c->used = 0;          /* Sender-Abort */
      return SCHC_RX_FAILED;
    }
    if(payload_bits < SCHC_RCS_BITS + 8) {
      return SCHC_RX_PENDING;
    }
    if(c->complete) {
      send_ack(c, (uint8_t)w, 1, 0, reply, rctx);
      return SCHC_RX_DUPLICATE;
    }
    schc_bb_get(bb, &rcs, SCHC_RCS_BITS);
    c->rcs = (uint32_t)rcs;
    c->w_last = (uint8_t)w;
    c->last_len = (uint8_t)((payload_bits - SCHC_RCS_BITS) / 8);
    if(c->last_len > SCHC_TILE_SIZE) {
      return SCHC_RX_FAILED;
    }
    schc_bb_get_bytes(bb, c->last_tile, c->last_len);
    c->got_all1 = 1;
    return aoe_check(c, reply, rctx, out, out_cap, out_len);
  }

  /* Regular fragment: exactly one tile. */
  if(c->complete) {
    return SCHC_RX_DUPLICATE;
  }
  {
    uint8_t t = (uint8_t)(w * WS + (WS - 1 - fcn));
    if(payload_bits / 8 != SCHC_TILE_SIZE ||
       (uint32_t)(t + 1) * SCHC_TILE_SIZE > sizeof(c->buf)) {
      return SCHC_RX_FAILED;
    }
    schc_bb_get_bytes(bb, &c->buf[(uint16_t)t * SCHC_TILE_SIZE], SCHC_TILE_SIZE);
    c->have |= (1u << t);
    if(fcn == 0 && !c->got_all1) {
      /* End of a window (All-0): ACK only on error (missing tiles). */
      uint8_t bm = window_bitmap(c, (uint8_t)w);
      if(bm != FULL_WINDOW) {
        send_ack(c, (uint8_t)w, 0, bm, reply, rctx);
      }
    }
  }
  return SCHC_RX_PENDING;
}
/*---------------------------------------------------------------------------*/
static schc_rx_status_t
noack_input(struct schc_frag_rx *rx, uint64_t peer, struct schc_bitbuf *bb,
            uint8_t *out, uint16_t out_cap, uint16_t *out_len, uint8_t *frags_rx)
{
  struct schc_frag_rx_ctx *c;
  uint64_t dtag, fcn, rcs = 0;
  uint16_t n;
  int is_new;

  if(schc_bb_get(bb, &dtag, SCHC_DTAG_BITS) < 0 ||
     schc_bb_get(bb, &fcn, SCHC_NOACK_FCN_BITS) < 0) {
    return SCHC_RX_FAILED;
  }
  c = get_ctx(rx, peer, SCHC_FRAG_NO_ACK, (uint8_t)dtag, &is_new);
  if(c->complete) {
    return SCHC_RX_DUPLICATE;
  }
  c->frags_rx++;
  *frags_rx = c->frags_rx;
  if(fcn == 1) {
    if(schc_bb_get(bb, &rcs, SCHC_RCS_BITS) < 0) {
      return SCHC_RX_FAILED;
    }
  }
  n = (uint16_t)(schc_bb_remaining(bb) / 8);
  if(c->noack_len + n > SCHC_MAX_PACKET) {
    c->used = 0;
    return SCHC_RX_FAILED;
  }
  schc_bb_get_bytes(bb, &c->buf[c->noack_len], n);
  c->noack_len += n;
  if(fcn != 1) {
    return SCHC_RX_PENDING;
  }
  /* All-1: verify the RCS; any lost fragment shows up as a mismatch. */
  if(schc_crc32(c->buf, c->noack_len) != (uint32_t)rcs || c->noack_len > out_cap) {
    c->used = 0;
    return SCHC_RX_FAILED;
  }
  memcpy(out, c->buf, c->noack_len);
  *out_len = c->noack_len;
  c->complete = 1;
  return SCHC_RX_COMPLETE;
}
/*---------------------------------------------------------------------------*/
schc_rx_status_t
schc_frag_rx_input(struct schc_frag_rx *rx, uint64_t peer,
                   const uint8_t *frame, uint16_t len,
                   schc_reply_fn reply, void *rctx,
                   uint8_t *out, uint16_t out_cap,
                   uint16_t *out_len, uint8_t *frags_rx)
{
  struct schc_bitbuf bb;
  uint64_t rule;

  *frags_rx = 0;
  schc_bb_init_read(&bb, frame, len);
  if(schc_bb_get(&bb, &rule, SCHC_RULE_ID_BITS) < 0) {
    return SCHC_RX_FAILED;
  }
  if(rule == SCHC_RULE_FRAG_NOACK) {
    return noack_input(rx, peer, &bb, out, out_cap, out_len, frags_rx);
  }
  if(rule == SCHC_RULE_FRAG_AOE) {
    return aoe_input(rx, peer, &bb, len, reply, rctx, out, out_cap, out_len, frags_rx);
  }
  return SCHC_RX_FAILED;
}
/*---------------------------------------------------------------------------*/
