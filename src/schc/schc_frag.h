/*
 * SCHC Fragmentation/Reassembly (RFC 8724 Section 8): No-ACK and
 * ACK-on-Error modes. Platform-independent state machines; timers and
 * frame transport are provided by the caller.
 *
 * Fragment formats (bit-packed, MSB first, zero padding to a byte):
 *   No-ACK  regular : RuleID(8) DTag(8) FCN(1)=0           tile
 *   No-ACK  All-1   : RuleID(8) DTag(8) FCN(1)=1  RCS(32)  last tile
 *   AoE     regular : RuleID(8) DTag(8) W(2) FCN(3)        tile
 *   AoE     All-1   : RuleID(8) DTag(8) W(2) FCN(3)=7 RCS(32) last tile
 *   AoE Sender-Abort: RuleID(8) DTag(8) W=3 FCN=7 + 0xFF   (4 bytes)
 *   AoE     ACK     : RuleID(8) DTag(8) W(2) C(1) [Bitmap(7) if C=0]
 *   AoE Recv-Abort  : RuleID(8) DTag(8) W=3 C=1 pad(1s)  + 0xFF   (4 bytes)
 * ACKs travel on their own rule ID (SCHC_RULE_FRAG_AOE_ACK) because the
 * UDP carrier is bidirectional.
 */
#ifndef SCHC_FRAG_H_
#define SCHC_FRAG_H_

#include "schc_conf.h"

#define SCHC_FRAG_MAX_TILES ((SCHC_MAX_PACKET + SCHC_TILE_SIZE - 1) / SCHC_TILE_SIZE)
#define SCHC_FRAG_MAX_FRAME (SCHC_L2_MTU)

/* Frame output: one SCHC fragment, with its position in the current burst. */
typedef void (*schc_frame_out_fn)(void *ctx, const uint8_t *frame, uint16_t len,
                                  uint8_t burst_len, uint8_t burst_idx);
/* Reply output (receiver to sender): ACK / Receiver-Abort. */
typedef void (*schc_reply_fn)(void *ctx, const uint8_t *msg, uint16_t len);

typedef enum {
  SCHC_TX_IDLE = 0,
  SCHC_TX_WAIT_ACK,   /* AoE: all fragments sent, waiting for ACK */
  SCHC_TX_DONE_OK,
  SCHC_TX_DONE_FAIL
} schc_tx_state_t;

struct schc_frag_tx {
  uint8_t state;
  uint8_t mode;               /* SCHC_FRAG_NO_ACK / SCHC_FRAG_ACK_ON_ERROR */
  uint8_t dtag;
  uint8_t num_tiles;
  uint8_t ack_req;            /* ACK requests since last progress */
  uint8_t rounds;             /* retransmission rounds */
  uint16_t pkt_len;
  uint16_t frames_sent;
  uint16_t tiles_retx;
  uint32_t rcs;
  uint8_t pkt[SCHC_MAX_PACKET];
  schc_frame_out_fn out;
  void *ctx;
};

typedef enum {
  SCHC_RX_PENDING = 0,
  SCHC_RX_COMPLETE = 1,
  SCHC_RX_DUPLICATE = 2,      /* already reassembled, ACK repeated */
  SCHC_RX_FAILED = -1
} schc_rx_status_t;

struct schc_frag_rx_ctx {
  uint8_t used;
  uint8_t mode;
  uint8_t dtag;
  uint8_t complete;
  uint8_t got_all1;
  uint8_t w_last;
  uint8_t last_len;
  uint8_t frags_rx;
  uint64_t peer;
  uint32_t have;              /* AoE tile bitmap (bit t = tile t received) */
  uint32_t rcs;
  uint32_t lru;
  uint16_t noack_len;
  uint8_t last_tile[SCHC_TILE_SIZE];
  uint8_t buf[SCHC_MAX_PACKET + SCHC_TILE_SIZE];
};

struct schc_frag_rx {
  struct schc_frag_rx_ctx c[SCHC_RX_CONTEXTS];
  uint32_t clock;
};

/* Number of tiles needed for a SCHC packet. */
uint8_t schc_frag_num_tiles(uint16_t pkt_len);

/*
 * Sender. start() copies the SCHC packet and emits every fragment as one
 * burst. Returns the number of frames emitted, or -1.
 */
int schc_frag_tx_start(struct schc_frag_tx *tx, uint8_t mode,
                       const uint8_t *pkt, uint16_t pkt_len, uint8_t dtag,
                       schc_frame_out_fn out, void *ctx);
/* AoE: process an ACK / Receiver-Abort. Returns the new state. */
schc_tx_state_t schc_frag_tx_ack_input(struct schc_frag_tx *tx,
                                       const uint8_t *msg, uint16_t len);
/* AoE: retransmission timer expired. Returns the new state. */
schc_tx_state_t schc_frag_tx_timeout(struct schc_frag_tx *tx);

/* Receiver: process one fragment from peer (key). */
schc_rx_status_t schc_frag_rx_input(struct schc_frag_rx *rx, uint64_t peer,
                                    const uint8_t *frame, uint16_t len,
                                    schc_reply_fn reply, void *rctx,
                                    uint8_t *out, uint16_t out_cap,
                                    uint16_t *out_len, uint8_t *frags_rx);

void schc_frag_rx_init(struct schc_frag_rx *rx);

#endif /* SCHC_FRAG_H_ */
