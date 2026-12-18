/*
 * SCHC endpoint: C/D + F/R + cross-layer metadata, platform independent.
 *
 * Carrier frame = burst header [burst_len][burst_idx] + one SCHC packet or
 * one SCHC fragment/ACK. The first SCHC byte is always the Rule ID, which
 * dispatches between C/D (1, 2, 0xFF) and F/R (20, 21, 22). SCHC traffic is
 * identified by its UDP carrier port, so it never shares the 6LoWPAN
 * dispatch space with IPHC or with IE-only 6P frames.
 */
#ifndef SCHC_H_
#define SCHC_H_

#include "schc_conf.h"
#include "schc_frag.h"
#include "schc_tsch_if.h"

/* Uplink carrier frame towards the sink. */
typedef void (*schc_ep_send_fn)(void *ctx, const uint8_t *frame, uint16_t len);
/* Downlink carrier frame (ACK) towards a device identified by its IID. */
typedef void (*schc_ep_reply_fn)(void *ctx, uint64_t peer, const uint8_t *frame, uint16_t len);
/* Reassembled and decompressed IPv6/UDP datagram from a device. */
typedef void (*schc_ep_deliver_fn)(void *ctx, uint64_t peer, uint8_t rule_id,
                                   const uint8_t *pkt, uint16_t len, uint8_t frags);
/* Current L2 next hop and its ETX (x128); returns 0 if unknown. */
typedef int (*schc_ep_next_hop_fn)(void *ctx, linkaddr_t *next_hop, uint16_t *etx_x128);

struct schc_endpoint {
  uint64_t dev_iid;
  uint8_t next_dtag;
  struct schc_frag_tx tx;
  struct schc_frag_rx rx;
  struct schc_tsch_meta cur;   /* metadata of the ongoing F/R session */
  schc_ep_send_fn send;
  schc_ep_reply_fn reply;
  schc_ep_deliver_fn deliver;
  schc_ep_next_hop_fn next_hop;
  void *ctx;
  uint64_t reply_peer;         /* scratch: peer of the frame being processed */
  /* statistics */
  uint32_t tx_single;
  uint32_t tx_bursts;
  uint32_t tx_frames;
  uint32_t rx_ok;
  uint32_t rx_fail;
};

#define SCHC_EP_ERR      (-1)
#define SCHC_EP_BUSY     (-2)

void schc_ep_init(struct schc_endpoint *ep, uint64_t dev_iid,
                  schc_ep_send_fn send, schc_ep_reply_fn reply,
                  schc_ep_deliver_fn deliver, schc_ep_next_hop_fn next_hop,
                  void *ctx);

/*
 * Compress and send an IPv6/UDP datagram. frag_mode selects the F/R mode
 * used if the SCHC packet does not fit one frame. Returns the number of
 * carrier frames emitted, SCHC_EP_BUSY if an F/R session is ongoing, or
 * SCHC_EP_ERR.
 */
int schc_ep_send(struct schc_endpoint *ep, const uint8_t *pkt, uint16_t len,
                 uint8_t frag_mode, uint8_t urgency);

/* Process a received carrier payload (burst header included). */
void schc_ep_input(struct schc_endpoint *ep, uint64_t peer,
                   const uint8_t *data, uint16_t len);

/* ACK-on-Error retransmission timer expired. */
void schc_ep_timeout(struct schc_endpoint *ep);

/* 1 while an ACK-on-Error session waits for its ACK. */
uint8_t schc_ep_waiting(const struct schc_endpoint *ep);

#endif /* SCHC_H_ */
