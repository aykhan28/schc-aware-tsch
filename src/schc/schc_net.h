/*
 * Contiki-NG binding of the SCHC endpoint.
 *
 * - SCHC carrier: UDP port SCHC_CARRIER_PORT (0xF0BA, IPHC-compressible to
 *   4 bits), device <-> RPL root. One carrier frame per L2 frame.
 * - Per-hop hook: a netstack IP packet processor inspects every carrier
 *   frame entering or leaving the node (origin, relay or sink) and emits
 *   HOP_TX / HOP_RX metadata with the exact L2 neighbor.
 * - ACK-on-Error retransmission timer (ctimer).
 */
#ifndef SCHC_NET_H_
#define SCHC_NET_H_

#include "contiki.h"
#include "net/ipv6/uip.h"
#include "schc.h"

#define SCHC_CARRIER_PORT 0xF0BA

#ifndef SCHC_NET_CONF_AOE_TIMEOUT
#define SCHC_NET_AOE_TIMEOUT (12 * CLOCK_SECOND)
#else
#define SCHC_NET_AOE_TIMEOUT SCHC_NET_CONF_AOE_TIMEOUT
#endif

/* Hop depth of this node (1 = child of the root), learned from the hop limit
 * of packets sent by the root. */
#define SCHC_NET_DEPTH_NONE 0xFF
uint8_t schc_net_depth(void);

/* Application callback at the sink: decompressed UDP payload of a datagram. */
typedef void (*schc_net_rx_cb_t)(const uip_ipaddr_t *src, uint16_t src_port,
                                 uint16_t dst_port, uint8_t rule_id,
                                 const uint8_t *payload, uint16_t len, uint8_t frags);

void schc_net_init(schc_net_rx_cb_t cb);

/*
 * Send a UDP datagram to the RPL root through SCHC. frag_mode is used when
 * fragmentation is needed (SCHC_FRAG_NO_ACK or SCHC_FRAG_ACK_ON_ERROR).
 * Returns the number of carrier frames, SCHC_EP_BUSY or SCHC_EP_ERR.
 */
int schc_net_send(uint16_t src_port, uint16_t dst_port,
                  const uint8_t *payload, uint16_t len,
                  uint8_t frag_mode, uint8_t urgency);

/* 1 while an ACK-on-Error session is in progress. */
uint8_t schc_net_busy(void);

const struct schc_endpoint *schc_net_endpoint(void);

#endif /* SCHC_NET_H_ */
