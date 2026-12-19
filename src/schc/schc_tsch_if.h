/*
 * Cross-layer SCHC-to-TSCH interface (docs/architecture.md, Section 3).
 *
 * Two producers emit struct schc_tsch_meta records:
 *  - the SCHC endpoint (schc.c) at the origin, once per datagram
 *    (SINGLE / BURST_START, rich metadata) and once per frame handed down
 *    (FRAG_TX, with is_last_frag);
 *  - the per-hop carrier hook (schc_net.c) at every node, for each carrier
 *    frame leaving (HOP_TX, peer = L2 next hop) or arriving (HOP_RX,
 *    peer = L2 previous hop). This lets relays act on bursts they forward.
 *
 * A single consumer (the scheduling function) registers a handler.
 */
#ifndef SCHC_TSCH_IF_H_
#define SCHC_TSCH_IF_H_

#include "schc_conf.h"

typedef enum {
  SCHC_TSCH_EV_SINGLE = 0,  /* compressed datagram fits one frame          */
  SCHC_TSCH_EV_BURST_START, /* fragmented datagram, before the first frame */
  SCHC_TSCH_EV_FRAG_TX,     /* origin handed one fragment to the stack     */
  SCHC_TSCH_EV_HOP_TX,      /* carrier frame leaving this node (any hop)   */
  SCHC_TSCH_EV_HOP_RX,      /* carrier frame received from a neighbor      */
  SCHC_TSCH_EV_BURST_END    /* F/R session finished (success or abort)     */
} schc_tsch_event_t;

typedef enum {
  SCHC_FRAG_NONE = 0,       /* compressed, single frame */
  SCHC_FRAG_NO_ACK,
  SCHC_FRAG_ACK_ON_ERROR,
  SCHC_FRAG_ACK_ALWAYS      /* not implemented */
} schc_frag_mode_t;

typedef enum {
  SCHC_URGENCY_BEST_EFFORT = 0,
  SCHC_URGENCY_NORMAL,
  SCHC_URGENCY_CRITICAL
} schc_urgency_t;

struct schc_tsch_meta {
  linkaddr_t peer_addr;          /* L2 next hop (TX) or previous hop (RX)     */
  uint8_t    event;              /* schc_tsch_event_t                         */
  uint8_t    rule_id;            /* C/D rule (origin) or F/R rule (per hop)   */
  uint16_t   orig_len;           /* uncompressed IPv6 datagram length         */
  uint16_t   comp_len;           /* SCHC packet length after C/D              */
  uint8_t    num_frags;          /* frames in this burst (1 = unfragmented)   */
  uint8_t    frag_index;         /* index of this frame within the burst      */
  uint8_t    is_last_frag;       /* 1 if this is the last frame of the burst  */
  uint8_t    frag_mode;          /* schc_frag_mode_t                          */
  uint8_t    window_size;        /* tiles per window (ACK-on-Error), else 0   */
  uint8_t    ack_frames;         /* expected reverse-direction ACK frames     */
  uint8_t    expected_burst_slots; /* TX cells needed incl. ETX margin        */
  uint8_t    urgency;            /* schc_urgency_t                            */
  uint8_t    success;            /* BURST_END only: 1 = delivered             */
  uint8_t    slot_class;         /* HOP_RX: class signalled by the previous hop */
  uint16_t   deadline_slots;     /* relative deadline in timeslots (0 = none) */
  uint64_t   asn_created;        /* ASN at creation (0 on host builds)        */
};

/* Hop-by-hop slot class, carried in the IPv6 Traffic Class of burst frames
 * (DSCP from the local-use pool, so the UDP payload is never modified). */
#define SCHC_SLOT_CLASS_NONE  0xFF

typedef void (*schc_tsch_handler_t)(const struct schc_tsch_meta *meta);

/* Register the (single) consumer; NULL unregisters. */
void schc_tsch_register(schc_tsch_handler_t handler);

/* Deliver a metadata record to the registered consumer, if any. */
void schc_tsch_notify(const struct schc_tsch_meta *meta);

/* Slot class the scheduler wants signalled to peer with the current burst
 * frame. Queried right after the HOP_TX notification. */
typedef uint8_t (*schc_tsch_class_fn_t)(const linkaddr_t *peer);
void schc_tsch_register_class(schc_tsch_class_fn_t fn);
uint8_t schc_tsch_tx_class(const linkaddr_t *peer);

/* Traffic Class codec: 0 = not signalled. */
uint8_t schc_tsch_class_to_tc(uint8_t slot_class);
uint8_t schc_tsch_tc_to_class(uint8_t tc);

/* Number of records delivered since boot (diagnostics / unit tests). */
uint32_t schc_tsch_notify_count(void);

/* Expected TX cells for n frames given ETX (fixed point, x128) and ACKs. */
uint8_t schc_tsch_expected_slots(uint8_t n_frames, uint16_t etx_x128, uint8_t ack_frames);

#endif /* SCHC_TSCH_IF_H_ */
