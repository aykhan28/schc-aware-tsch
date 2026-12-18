#include "schc.h"
#include "schc_comp.h"
#include <string.h>

/*---------------------------------------------------------------------------*/
void
schc_ep_init(struct schc_endpoint *ep, uint64_t dev_iid,
             schc_ep_send_fn send, schc_ep_reply_fn reply,
             schc_ep_deliver_fn deliver, schc_ep_next_hop_fn next_hop,
             void *ctx)
{
  memset(ep, 0, sizeof(*ep));
  ep->dev_iid = dev_iid;
  ep->send = send;
  ep->reply = reply;
  ep->deliver = deliver;
  ep->next_hop = next_hop;
  ep->ctx = ctx;
  schc_frag_rx_init(&ep->rx);
}
/*---------------------------------------------------------------------------*/
static void
fill_peer(struct schc_endpoint *ep, struct schc_tsch_meta *m, uint16_t *etx)
{
  *etx = 128;
  if(ep->next_hop == NULL || !ep->next_hop(ep->ctx, &m->peer_addr, etx)) {
    memset(&m->peer_addr, 0, sizeof(m->peer_addr));
  }
}
/*---------------------------------------------------------------------------*/
static void
emit_carrier(struct schc_endpoint *ep, const uint8_t *schc, uint16_t len,
             uint8_t burst_len, uint8_t burst_idx)
{
  uint8_t frame[SCHC_BURST_HDR_LEN + SCHC_L2_MTU];

  if(len > SCHC_L2_MTU) {
    return;
  }
  frame[0] = burst_len;
  frame[1] = burst_idx;
  memcpy(&frame[SCHC_BURST_HDR_LEN], schc, len);
  ep->tx_frames++;
  ep->send(ep->ctx, frame, (uint16_t)(len + SCHC_BURST_HDR_LEN));
}
/*---------------------------------------------------------------------------*/
/* Fragment output: emit the frame and report it to the scheduler. */
static void
frag_out(void *ctx, const uint8_t *frame, uint16_t len, uint8_t burst_len, uint8_t idx)
{
  struct schc_endpoint *ep = (struct schc_endpoint *)ctx;
  struct schc_tsch_meta m;

  memcpy(&m, &ep->cur, sizeof(m));
  m.event = SCHC_TSCH_EV_FRAG_TX;
  m.num_frags = burst_len;
  m.frag_index = idx;
  m.is_last_frag = (uint8_t)(idx + 1 == burst_len);
  schc_tsch_notify(&m);
  emit_carrier(ep, frame, len, burst_len, idx);
}
/*---------------------------------------------------------------------------*/
static void
finish_session(struct schc_endpoint *ep)
{
  struct schc_tsch_meta m;

  if(ep->tx.state != SCHC_TX_DONE_OK && ep->tx.state != SCHC_TX_DONE_FAIL) {
    return;
  }
  memcpy(&m, &ep->cur, sizeof(m));
  m.event = SCHC_TSCH_EV_BURST_END;
  m.success = (uint8_t)(ep->tx.state == SCHC_TX_DONE_OK);
  schc_tsch_notify(&m);
  SCHC_LOG("SCHC DONE dtag=%u mode=%s ok=%u frames=%u retx=%u\n",
           ep->tx.dtag, ep->tx.mode == SCHC_FRAG_NO_ACK ? "noack" : "aoe",
           m.success, ep->tx.frames_sent, ep->tx.tiles_retx);
  ep->tx.state = SCHC_TX_IDLE;
}
/*---------------------------------------------------------------------------*/
int
schc_ep_send(struct schc_endpoint *ep, const uint8_t *pkt, uint16_t len,
             uint8_t frag_mode, uint8_t urgency)
{
  uint8_t comp[SCHC_MAX_PACKET];
  uint8_t rule_id;
  uint16_t etx;
  int clen, n;
  struct schc_tsch_meta *m = &ep->cur;

  clen = schc_compress(pkt, len, ep->dev_iid, comp, sizeof(comp), &rule_id);
  if(clen < 0) {
    return SCHC_EP_ERR;
  }

  if(clen <= SCHC_L2_MTU) {
    struct schc_tsch_meta s;
    memset(&s, 0, sizeof(s));
    s.event = SCHC_TSCH_EV_SINGLE;
    s.rule_id = rule_id;
    s.orig_len = len;
    s.comp_len = (uint16_t)clen;
    s.num_frags = 1;
    s.is_last_frag = 1;
    s.frag_mode = SCHC_FRAG_NONE;
    s.urgency = urgency;
    fill_peer(ep, &s, &etx);
    s.expected_burst_slots = schc_tsch_expected_slots(1, etx, 0);
    schc_tsch_notify(&s);
    SCHC_LOG("SCHC TX rule=%u orig=%u comp=%u frags=1 mode=none\n", rule_id, len, clen);
    ep->tx_single++;
    emit_carrier(ep, comp, (uint16_t)clen, 1, 0);
    return 1;
  }

  if(ep->tx.state == SCHC_TX_WAIT_ACK) {
    return SCHC_EP_BUSY;
  }
  if(frag_mode != SCHC_FRAG_ACK_ON_ERROR) {
    frag_mode = SCHC_FRAG_NO_ACK;
  }
  n = schc_frag_num_tiles((uint16_t)clen);

  memset(m, 0, sizeof(*m));
  m->event = SCHC_TSCH_EV_BURST_START;
  m->rule_id = rule_id;
  m->orig_len = len;
  m->comp_len = (uint16_t)clen;
  m->num_frags = (uint8_t)n;
  m->frag_mode = frag_mode;
  m->urgency = urgency;
  if(frag_mode == SCHC_FRAG_ACK_ON_ERROR) {
    m->window_size = SCHC_AOE_WINDOW_SIZE;
    m->ack_frames = (uint8_t)((n + SCHC_AOE_WINDOW_SIZE - 1) / SCHC_AOE_WINDOW_SIZE);
  }
  fill_peer(ep, m, &etx);
  m->expected_burst_slots = schc_tsch_expected_slots((uint8_t)n, etx, m->ack_frames);
  schc_tsch_notify(m);

  SCHC_LOG("SCHC TX rule=%u orig=%u comp=%u frags=%u mode=%s dtag=%u\n",
           rule_id, len, clen, n,
           frag_mode == SCHC_FRAG_NO_ACK ? "noack" : "aoe", ep->next_dtag);
  ep->tx_bursts++;
  n = schc_frag_tx_start(&ep->tx, frag_mode, comp, (uint16_t)clen, ep->next_dtag++,
                         frag_out, ep);
  if(n < 0) {
    return SCHC_EP_ERR;
  }
  finish_session(ep);   /* No-ACK completes immediately */
  return n;
}
/*---------------------------------------------------------------------------*/
static void
reply_out(void *ctx, const uint8_t *msg, uint16_t len)
{
  struct schc_endpoint *ep = (struct schc_endpoint *)ctx;
  uint8_t frame[SCHC_BURST_HDR_LEN + 8];

  if(ep->reply == NULL || len > 8) {
    return;
  }
  frame[0] = 1;
  frame[1] = 0;
  memcpy(&frame[SCHC_BURST_HDR_LEN], msg, len);
  ep->reply(ep->ctx, ep->reply_peer, frame, (uint16_t)(len + SCHC_BURST_HDR_LEN));
}
/*---------------------------------------------------------------------------*/
void
schc_ep_input(struct schc_endpoint *ep, uint64_t peer, const uint8_t *data, uint16_t len)
{
  static uint8_t pkt[SCHC_MAX_PACKET + SCHC_IPV6_UDP_HDR_LEN];
  static uint8_t reasm[SCHC_MAX_PACKET];
  const uint8_t *schc;
  uint16_t slen, rlen = 0;
  uint8_t rule_id, frags = 1;
  int plen;
  schc_rx_status_t st;

  if(len <= SCHC_BURST_HDR_LEN) {
    return;
  }
  schc = &data[SCHC_BURST_HDR_LEN];
  slen = (uint16_t)(len - SCHC_BURST_HDR_LEN);

  switch(schc[0]) {
  case SCHC_RULE_FRAG_AOE_ACK:
    schc_frag_tx_ack_input(&ep->tx, schc, slen);
    finish_session(ep);
    return;
  case SCHC_RULE_FRAG_NOACK:
  case SCHC_RULE_FRAG_AOE:
    ep->reply_peer = peer;
    st = schc_frag_rx_input(&ep->rx, peer, schc, slen, reply_out, ep,
                            reasm, sizeof(reasm), &rlen, &frags);
    if(st == SCHC_RX_FAILED) {
      ep->rx_fail++;
      SCHC_LOG("SCHC RXFAIL rule=%u frags=%u\n", schc[0], frags);
      return;
    }
    if(st != SCHC_RX_COMPLETE) {
      return;
    }
    schc = reasm;
    slen = rlen;
    break;
  default:
    break;
  }

  plen = schc_decompress(schc, slen, peer, pkt, sizeof(pkt), &rule_id);
  if(plen < 0) {
    ep->rx_fail++;
    SCHC_LOG("SCHC RXFAIL rule=%u decompress\n", schc[0]);
    return;
  }
  ep->rx_ok++;
  if(ep->deliver != NULL) {
    ep->deliver(ep->ctx, peer, rule_id, pkt, (uint16_t)plen, frags);
  }
}
/*---------------------------------------------------------------------------*/
void
schc_ep_timeout(struct schc_endpoint *ep)
{
  schc_frag_tx_timeout(&ep->tx);
  finish_session(ep);
}
/*---------------------------------------------------------------------------*/
uint8_t
schc_ep_waiting(const struct schc_endpoint *ep)
{
  return (uint8_t)(ep->tx.state == SCHC_TX_WAIT_ACK);
}
/*---------------------------------------------------------------------------*/
