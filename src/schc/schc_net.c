#include "schc_net.h"
#include "schc_comp.h"
#include "net/ipv6/simple-udp.h"
#include "net/ipv6/uip-ds6.h"
#include "net/routing/routing.h"
#include "net/netstack.h"
#include "net/packetbuf.h"
#include "net/link-stats.h"
#include "net/mac/tsch/tsch.h"
#include <string.h>

static struct simple_udp_connection carrier;
static struct schc_endpoint ep;
static struct ctimer aoe_timer;
static schc_net_rx_cb_t app_cb;
static uint8_t depth = SCHC_NET_DEPTH_NONE;
static const uip_ipaddr_t *cur_sender;   /* sender of the frame being processed */

/*---------------------------------------------------------------------------*/
static uint64_t
iid_of(const uip_ipaddr_t *a)
{
  return schc_get_be64(&a->u8[8]);
}
/*---------------------------------------------------------------------------*/
static void
ep_send(void *ctx, const uint8_t *frame, uint16_t len)
{
  uip_ipaddr_t root;

  (void)ctx;
  if(NETSTACK_ROUTING.get_root_ipaddr(&root)) {
    simple_udp_sendto(&carrier, frame, len, &root);
  }
}
/*---------------------------------------------------------------------------*/
static void
ep_reply(void *ctx, uint64_t peer, const uint8_t *frame, uint16_t len)
{
  (void)ctx;
  (void)peer;
  if(cur_sender != NULL) {
    simple_udp_sendto(&carrier, frame, len, cur_sender);
  }
}
/*---------------------------------------------------------------------------*/
static void
ep_deliver(void *ctx, uint64_t peer, uint8_t rule_id, const uint8_t *pkt,
           uint16_t len, uint8_t frags)
{
  uip_ipaddr_t src;

  (void)ctx;
  (void)peer;
  if(len < SCHC_IPV6_UDP_HDR_LEN) {
    return;
  }
  memcpy(src.u8, &pkt[8], 16);
  SCHC_LOG("SCHC RX src=%u rule=%u len=%u frags=%u\n",
           src.u8[15], rule_id, len, frags);
  if(app_cb != NULL) {
    app_cb(&src, (uint16_t)((pkt[40] << 8) | pkt[41]), (uint16_t)((pkt[42] << 8) | pkt[43]),
           rule_id, &pkt[SCHC_IPV6_UDP_HDR_LEN], (uint16_t)(len - SCHC_IPV6_UDP_HDR_LEN),
           frags);
  }
}
/*---------------------------------------------------------------------------*/
static int
ep_next_hop(void *ctx, linkaddr_t *nh, uint16_t *etx_x128)
{
  struct tsch_neighbor *n = tsch_queue_get_time_source();
  const linkaddr_t *a;
  const struct link_stats *ls;

  (void)ctx;
  if(n == NULL || (a = tsch_queue_get_nbr_address(n)) == NULL) {
    return 0;
  }
  linkaddr_copy(nh, a);
  ls = link_stats_from_lladdr(a);
  *etx_x128 = (ls != NULL && ls->etx > 0) ? ls->etx : 128;
  return 1;
}
/*---------------------------------------------------------------------------*/
static void
aoe_timer_cb(void *ptr)
{
  (void)ptr;
  schc_ep_timeout(&ep);
  if(schc_ep_waiting(&ep)) {
    ctimer_restart(&aoe_timer);
  }
}
/*---------------------------------------------------------------------------*/
static void
carrier_rx(struct simple_udp_connection *c, const uip_ipaddr_t *sender_addr,
           uint16_t sender_port, const uip_ipaddr_t *receiver_addr,
           uint16_t receiver_port, const uint8_t *data, uint16_t datalen)
{
  uint8_t was_waiting = schc_ep_waiting(&ep);

  (void)c;
  (void)sender_port;
  (void)receiver_addr;
  (void)receiver_port;
  cur_sender = sender_addr;
  schc_ep_input(&ep, iid_of(sender_addr), data, datalen);
  cur_sender = NULL;
  if(was_waiting && !schc_ep_waiting(&ep)) {
    ctimer_stop(&aoe_timer);
  } else if(schc_ep_waiting(&ep)) {
    ctimer_restart(&aoe_timer);   /* progress: retransmissions were sent */
  }
}
/*---------------------------------------------------------------------------*/
/* Per-hop hook                                                               */
/*---------------------------------------------------------------------------*/
/* Locate the UDP payload of the packet in uip_buf; NULL if not a carrier frame. */
static const uint8_t *
carrier_payload(uint16_t *len)
{
  uint8_t nh = UIP_IP_BUF->proto;
  uint16_t off = UIP_IPH_LEN;
  uint16_t dport, ulen;

  while(nh == UIP_PROTO_HBHO || nh == UIP_PROTO_ROUTING || nh == UIP_PROTO_DESTO) {
    if(off + 2 > uip_len) {
      return NULL;
    }
    nh = uip_buf[off];
    off += (uint16_t)((uip_buf[off + 1] + 1) * 8);
  }
  if(nh != UIP_PROTO_UDP || off + UIP_UDPH_LEN + SCHC_BURST_HDR_LEN + 1 > uip_len) {
    return NULL;
  }
  dport = (uint16_t)((uip_buf[off + 2] << 8) | uip_buf[off + 3]);
  if(dport != SCHC_CARRIER_PORT) {
    return NULL;
  }
  ulen = (uint16_t)((uip_buf[off + 4] << 8) | uip_buf[off + 5]);
  *len = (uint16_t)(ulen - UIP_UDPH_LEN);
  return &uip_buf[off + UIP_UDPH_LEN];
}
/*---------------------------------------------------------------------------*/
static void
hop_notify(uint8_t event, const linkaddr_t *peer, const uint8_t *data, uint16_t len)
{
  struct schc_tsch_meta m;
  const struct link_stats *ls;
  uint8_t remaining;

  memset(&m, 0, sizeof(m));
  m.event = event;
  linkaddr_copy(&m.peer_addr, peer);
  m.slot_class = event == SCHC_TSCH_EV_HOP_RX ?
                 schc_tsch_tc_to_class((uint8_t)((UIP_IP_BUF->vtc << 4) |
                                                 (UIP_IP_BUF->tcflow >> 4))) :
                 SCHC_SLOT_CLASS_NONE;
  m.num_frags = data[0];
  m.frag_index = data[1];
  m.is_last_frag = (uint8_t)(data[1] + 1 >= data[0]);
  m.rule_id = data[SCHC_BURST_HDR_LEN];
  m.comp_len = (uint16_t)(len - SCHC_BURST_HDR_LEN);
  m.frag_mode = m.rule_id == SCHC_RULE_FRAG_NOACK ? SCHC_FRAG_NO_ACK :
                m.rule_id == SCHC_RULE_FRAG_AOE ? SCHC_FRAG_ACK_ON_ERROR : SCHC_FRAG_NONE;
  if(m.frag_mode == SCHC_FRAG_ACK_ON_ERROR) {
    m.window_size = SCHC_AOE_WINDOW_SIZE;
  }
  remaining = (uint8_t)(data[0] > data[1] ? data[0] - data[1] : 1);
  ls = link_stats_from_lladdr(peer);
  m.expected_burst_slots = schc_tsch_expected_slots(remaining,
                                                    (ls != NULL && ls->etx) ? ls->etx : 128, 0);
  schc_tsch_notify(&m);
}
/*---------------------------------------------------------------------------*/
/* Any unicast packet from the root (DAO-ACK, SCHC ACK), terminating here or
 * being forwarded, reveals this node's hop depth through its hop limit. */
static void
learn_depth(void)
{
  uip_ipaddr_t root;
  uint8_t d;

  if(!NETSTACK_ROUTING.get_root_ipaddr(&root) || NETSTACK_ROUTING.node_is_root() ||
     !uip_ipaddr_cmp(&UIP_IP_BUF->srcipaddr, &root) ||
     uip_is_addr_mcast(&UIP_IP_BUF->destipaddr) || UIP_IP_BUF->ttl > UIP_TTL) {
    return;
  }
  d = (uint8_t)(UIP_TTL - UIP_IP_BUF->ttl + 1);
  if(d != depth) {
    SCHC_LOG("SCHC DEPTH %u -> %u\n", depth == SCHC_NET_DEPTH_NONE ? 0 : depth, d);
    depth = d;
  }
}
/*---------------------------------------------------------------------------*/
/* Write the hop-by-hop slot class; no transport checksum covers this field. */
static void
signal_class(uint8_t slot_class)
{
  uint8_t tc = schc_tsch_class_to_tc(slot_class);

  UIP_IP_BUF->vtc = (uint8_t)((UIP_IP_BUF->vtc & 0xF0) | (tc >> 4));
  UIP_IP_BUF->tcflow = (uint8_t)((UIP_IP_BUF->tcflow & 0x0F) | (tc << 4));
}
/*---------------------------------------------------------------------------*/
static enum netstack_ip_action
hook_input(void)
{
  uint16_t len;
  const uint8_t *d = carrier_payload(&len);
  const linkaddr_t *sender = packetbuf_addr(PACKETBUF_ADDR_SENDER);

  learn_depth();
  if(d != NULL && sender != NULL && !linkaddr_cmp(sender, &linkaddr_null)) {
    hop_notify(SCHC_TSCH_EV_HOP_RX, sender, d, len);
  }
  return NETSTACK_IP_PROCESS;
}
/*---------------------------------------------------------------------------*/
static enum netstack_ip_action
hook_output(const linkaddr_t *localdest)
{
  uint16_t len;
  const uint8_t *d;

  if(localdest == NULL || linkaddr_cmp(localdest, &linkaddr_null)) {
    return NETSTACK_IP_PROCESS;
  }
  d = carrier_payload(&len);
  if(d != NULL) {
    hop_notify(SCHC_TSCH_EV_HOP_TX, localdest, d, len);
    signal_class(d[0] > 1 ? schc_tsch_tx_class(localdest) : SCHC_SLOT_CLASS_NONE);
  }
  return NETSTACK_IP_PROCESS;
}
/*---------------------------------------------------------------------------*/
static struct netstack_ip_packet_processor hook = {
  .process_input = hook_input,
  .process_output = hook_output,
};
/*---------------------------------------------------------------------------*/
void
schc_net_init(schc_net_rx_cb_t cb)
{
  uip_ds6_addr_t *own = uip_ds6_get_global(ADDR_PREFERRED);
  uint64_t iid = 0;

  app_cb = cb;
  if(own != NULL) {
    iid = iid_of(&own->ipaddr);
  } else {
    /* IID derived from the link-layer address (SLAAC), same as uIP does. */
    uip_ipaddr_t tmp;
    uip_ds6_set_addr_iid(&tmp, &uip_lladdr);
    iid = iid_of(&tmp);
  }
  schc_ep_init(&ep, iid, ep_send, ep_reply, ep_deliver, ep_next_hop, NULL);
  simple_udp_register(&carrier, SCHC_CARRIER_PORT, NULL, SCHC_CARRIER_PORT, carrier_rx);
  netstack_ip_packet_processor_add(&hook);
  ctimer_set(&aoe_timer, SCHC_NET_AOE_TIMEOUT, aoe_timer_cb, NULL);
  ctimer_stop(&aoe_timer);
}
/*---------------------------------------------------------------------------*/
int
schc_net_send(uint16_t src_port, uint16_t dst_port, const uint8_t *payload,
              uint16_t len, uint8_t frag_mode, uint8_t urgency)
{
  static uint8_t pkt[SCHC_MAX_PACKET];
  uip_ds6_addr_t *own = uip_ds6_get_global(ADDR_PREFERRED);
  uip_ipaddr_t root;
  int plen, n;

  if(own == NULL || !NETSTACK_ROUTING.get_root_ipaddr(&root)) {
    return SCHC_EP_ERR;
  }
  plen = schc_build_ipv6_udp(pkt, sizeof(pkt), own->ipaddr.u8, root.u8,
                             src_port, dst_port, 64, payload, len);
  if(plen < 0) {
    return SCHC_EP_ERR;
  }
  n = schc_ep_send(&ep, pkt, (uint16_t)plen, frag_mode, urgency);
  if(n > 0 && schc_ep_waiting(&ep)) {
    ctimer_restart(&aoe_timer);
  }
  return n;
}
/*---------------------------------------------------------------------------*/
uint8_t
schc_net_depth(void)
{
  return depth;
}
/*---------------------------------------------------------------------------*/
uint8_t
schc_net_busy(void)
{
  return schc_ep_waiting(&ep);
}
/*---------------------------------------------------------------------------*/
const struct schc_endpoint *
schc_net_endpoint(void)
{
  return &ep;
}
/*---------------------------------------------------------------------------*/
