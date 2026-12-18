/*
 * SCHC-aware TSCH cell allocation (docs/architecture.md, Section 4).
 *
 * Runs on top of MSF (base schedule: minimal cell, autonomous cells and
 * negotiated cells) and adds a burst slotframe with ephemeral cells:
 *
 *  - single-frame (compressed) traffic: no extra cells; it uses the base
 *    schedule and is the only traffic MSF's NumCellsUsed accounts for;
 *  - fragment trains (num_frags > 1): sender and receiver of every hop
 *    compute the same k = min(remaining - 1, SA_K_MAX) contiguous cells
 *    from hash(tx EUI-64, rx EUI-64), with no 6P handshake:
 *      receiver: installs RX cells on the first fragment it receives;
 *      sender:   installs TX cells once the first fragment is ACKed at L2
 *                (link-stats ACK counter), i.e. once the receiver listens;
 *  - fast release: RX cells on the last fragment (is_last_frag) or after
 *    SA_RX_IDLE without traffic; TX cells as soon as the last fragment has
 *    left the FIFO neighbor queue; a lifetime bound covers lost bursts.
 *
 * Log lines (parsed by analysis/parse_sim_log.py):
 *   SA ALLOC role=<tx|rx> peer=<id> frames=<n> cells=<installed>/<k> base=<ts> ch=<c>
 *   SA ACTIVE peer=<id> wait_ms=<t>
 *   SA FREE role=<tx|rx> peer=<id> reason=<done|last|idle|lifetime> cells=<n> held_ms=<t> used=<n>
 */
#ifndef SCHC_AWARE_H_
#define SCHC_AWARE_H_

#include "contiki.h"

#ifndef SA_CONF_SLOTFRAME_HANDLE
#define SA_SLOTFRAME_HANDLE   2
#else
#define SA_SLOTFRAME_HANDLE   SA_CONF_SLOTFRAME_HANDLE
#endif
#ifndef SA_CONF_SLOTFRAME_LENGTH
#define SA_SLOTFRAME_LENGTH   23
#else
#define SA_SLOTFRAME_LENGTH   SA_CONF_SLOTFRAME_LENGTH
#endif
#ifndef SA_CONF_K_MAX
#define SA_K_MAX              4     /* max ephemeral cells per link and burst */
#else
#define SA_K_MAX              SA_CONF_K_MAX
#endif
#ifndef SA_CONF_NUM_CH
#define SA_NUM_CH             3     /* channel offsets 1..SA_NUM_CH (0 = minimal) */
#else
#define SA_NUM_CH             SA_CONF_NUM_CH
#endif
#define SA_MAX_TX_PEERS       2
#define SA_MAX_RX_PEERS       6
#define SA_POLL_PERIOD        (CLOCK_SECOND / 50)           /* 20 ms */
#define SA_RX_IDLE            (CLOCK_SECOND)                /* ~4 burst slotframes */
#define SA_MAX_LIFETIME       (8 * CLOCK_SECOND)

/* Create the burst slotframe and register as the schc_tsch consumer. */
void schc_aware_start(void);

#endif /* SCHC_AWARE_H_ */
