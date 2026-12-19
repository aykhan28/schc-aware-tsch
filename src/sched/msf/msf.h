/*
 * 6TiSCH Minimal Scheduling Function (MSF, RFC 9033) for Contiki-NG.
 *
 * Schedule (on top of the RFC 8180 minimal cell in slotframe 0):
 *  - slotframe MSF_SLOTFRAME_HANDLE of length MSF_SLOTFRAME_LENGTH holding
 *  - AutoRxCell : RX, at hash(own EUI-64)
 *  - AutoTxCell : TX|SHARED to a neighbor, at hash(neighbor EUI-64);
 *                 permanent towards the preferred parent, on demand otherwise
 *  - negotiated : dedicated TX cells to the preferred parent (RX at the
 *                 parent), added/deleted through 6P according to
 *                 NumCellsUsed / NumCellsElapsed over MAX_NUM_CELLS.
 *
 * 6P transactions are only initiated towards the parent (Section 8).
 *
 * Robustness additions:
 *  - a timeout of an own request or RC_ERR_SEQNUM triggers a CLEAR,
 *  - MSF_QUEUE_RESERVE queue entries are kept free for 6P frames,
 *  - negotiated RX cells whose child stays silent for MSF_RX_IDLE_TICKS
 *    housekeeping periods are garbage-collected (orphan cells).
 *
 * Not implemented: RELOCATE-based housekeeping of colliding cells.
 */
#ifndef MSF_H_
#define MSF_H_

#include "contiki.h"
#include "msf_hash.h"
#include "net/linkaddr.h"
#include "net/mac/tsch/tsch.h"
#include "net/mac/tsch/sixtop/sixtop.h"

#ifndef MSF_CONF_SFID
#define MSF_SFID                 0x00   /* IANA: MSF */
#else
#define MSF_SFID                 MSF_CONF_SFID
#endif
#ifndef MSF_CONF_SLOTFRAME_HANDLE
#define MSF_SLOTFRAME_HANDLE     1
#else
#define MSF_SLOTFRAME_HANDLE     MSF_CONF_SLOTFRAME_HANDLE
#endif
#ifndef MSF_CONF_SLOTFRAME_LENGTH
#define MSF_SLOTFRAME_LENGTH     101
#else
#define MSF_SLOTFRAME_LENGTH     MSF_CONF_SLOTFRAME_LENGTH
#endif
#ifndef MSF_CONF_NUM_CH_OFFSET
#define MSF_NUM_CH_OFFSET        16
#else
#define MSF_NUM_CH_OFFSET        MSF_CONF_NUM_CH_OFFSET
#endif
#ifndef MSF_CONF_MAX_NUM_CELLS
#define MSF_MAX_NUM_CELLS        100
#else
#define MSF_MAX_NUM_CELLS        MSF_CONF_MAX_NUM_CELLS
#endif
#ifndef MSF_CONF_LIM_NUMCELLSUSED_HIGH
#define MSF_LIM_NUMCELLSUSED_HIGH 75    /* percent */
#else
#define MSF_LIM_NUMCELLSUSED_HIGH MSF_CONF_LIM_NUMCELLSUSED_HIGH
#endif
#ifndef MSF_CONF_LIM_NUMCELLSUSED_LOW
#define MSF_LIM_NUMCELLSUSED_LOW 25     /* percent */
#else
#define MSF_LIM_NUMCELLSUSED_LOW MSF_CONF_LIM_NUMCELLSUSED_LOW
#endif
#ifndef MSF_CONF_MAX_NEG_TX_CELLS
#define MSF_MAX_NEG_TX_CELLS     8
#else
#define MSF_MAX_NEG_TX_CELLS     MSF_CONF_MAX_NEG_TX_CELLS
#endif
#ifndef MSF_CONF_MAX_NEG_RX_CELLS
#define MSF_MAX_NEG_RX_CELLS     24
#else
#define MSF_MAX_NEG_RX_CELLS     MSF_CONF_MAX_NEG_RX_CELLS
#endif
#define MSF_CELL_LIST_SIZE       5
/* RFC 9033, Section 9: ((2^MAXBE) - 1) * MAXRETRIES * SLOTFRAME_LENGTH
 * (10 ms slots). A shorter value expires while the request still waits behind
 * data in a congested queue; the resulting CLEAR then removes capacity. */
#ifndef MSF_CONF_6P_TIMEOUT
#define MSF_6P_TIMEOUT           ((clock_time_t)((1UL << TSCH_MAC_MAX_BE) - 1) * \
                                  TSCH_MAC_MAX_FRAME_RETRIES * \
                                  MSF_SLOTFRAME_LENGTH * CLOCK_SECOND / 100)
#else
#define MSF_6P_TIMEOUT           MSF_CONF_6P_TIMEOUT
#endif
/* RFC 9033, Table 2: wait before retrying after RC_ERR_BUSY / RC_ERR_LOCKED. */
#define MSF_WAIT_DURATION_MIN    (30 * CLOCK_SECOND)
#define MSF_WAIT_DURATION_MAX    (60 * CLOCK_SECOND)
/* Queue entries data frames may not use, so that 6P requests can still be
 * enqueued (and capacity added) while a neighbor queue is congested. */
#define MSF_QUEUE_RESERVE        2
#ifndef MSF_CONF_RX_IDLE_TICKS
#define MSF_RX_IDLE_TICKS        90     /* housekeeping periods (~1 slotframe) */
#else
#define MSF_RX_IDLE_TICKS        MSF_CONF_RX_IDLE_TICKS
#endif

extern const sixtop_sf_t msf_sf;

/* Start MSF: creates the MSF slotframe and the AutoRxCell. Call after
 * sixtop_add_sf(&msf_sf). */
void msf_start(void);

/* TSCH callbacks (bind with TSCH_CALLBACK_NEW_TIME_SOURCE / _PACKET_READY). */
void msf_callback_new_time_source(const struct tsch_neighbor *old,
                                  const struct tsch_neighbor *new);
int msf_callback_packet_ready(void);

/* Exclude n transmissions to peer from NumCellsUsed (frames that were
 * served by cells MSF does not own, e.g. SCHC-aware burst cells). */
void msf_exclude_tx(const linkaddr_t *peer, uint16_t n);

/* Optional observer of every unicast packet entering the TSCH queue
 * (called from msf_callback_packet_ready, before the enqueue). */
typedef void (*msf_packet_ready_hook_t)(const linkaddr_t *dest);
void msf_set_packet_ready_hook(msf_packet_ready_hook_t hook);

/* Number of negotiated TX cells to the preferred parent. */
uint8_t msf_num_negotiated_tx(void);

#endif /* MSF_H_ */
