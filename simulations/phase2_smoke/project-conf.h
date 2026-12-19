#ifndef PROJECT_CONF_H_
#define PROJECT_CONF_H_

/* TSCH is started explicitly by the application (after root_start()). */
#define TSCH_CONF_AUTOSTART 0
#define IEEE802154_CONF_PANID 0x5c4c

/* Per-slot TSCH log: one line per TX/RX cell activity (cell usage metric). */
#define TSCH_LOG_CONF_PER_SLOT 1

/* Energy accounting (simple-energest periodic summaries). */
#define ENERGEST_CONF_ON 1
#define SIMPLE_ENERGEST_CONF_PERIOD (60 * CLOCK_SECOND)

/* Per-neighbor TX/ACK/RX counters (MSF NumCellsUsed, SCHC-aware activation). */
#define LINK_STATS_CONF_PACKET_COUNTERS 1

/* Room for a 9-fragment burst plus control traffic. */
#define QUEUEBUF_CONF_NUM 32
#define TSCH_QUEUE_CONF_NUM_PER_NEIGHBOR 16

/* Tables sized for 30-node networks, identical for all schedulers. */
#define NBR_TABLE_CONF_MAX_NEIGHBORS 32
#define NETSTACK_MAX_ROUTE_ENTRIES 40
#define TSCH_SCHEDULE_CONF_MAX_LINKS 96
#define SCHC_CONF_RX_CONTEXTS 32

/* A DAO / DAO-ACK round trip over several TSCH hops takes seconds. With the
 * RPL-lite defaults (5 s, 5 tries) a fragment burst makes it time out, which
 * triggers a local repair and detaches the whole sub-tree. */
#define RPL_CONF_DAO_RETRANSMISSION_TIMEOUT (20 * CLOCK_SECOND)
#define RPL_CONF_DAO_MAX_RETRANSMISSIONS 8

/* SCHC performs all fragmentation; carrier frames never need 6LoWPAN FRAG. */
#define SICSLOWPAN_CONF_FRAG 0

#if SCHED_MSF
/* RFC 8180 minimal cell (slotframe 0) + MSF slotframe (1) [+ burst sf (2)]. */
#define TSCH_CONF_WITH_SIXTOP 1
/* Contiki-NG default is a single 6P transaction per node, which blocks a
 * parent serving several children (Phase 1/2 "sixp_trans_alloc" errors). */
#define SIXTOP_CONF_MAX_TRANSACTIONS 6
#define TSCH_SCHEDULE_CONF_DEFAULT_LENGTH 31
/* MAX_NUM_CELLS keeps the RFC 9033 default (100, msf.h); override with
 * -DMSF_CONF_MAX_NUM_CELLS=<n>. */
struct tsch_neighbor;
void msf_callback_new_time_source(const struct tsch_neighbor *old,
                                  const struct tsch_neighbor *new);
int msf_callback_packet_ready(void);
#define TSCH_CALLBACK_NEW_TIME_SOURCE msf_callback_new_time_source
#define TSCH_CALLBACK_PACKET_READY msf_callback_packet_ready
#endif

#if SCHED_ORCHESTRA
#define TSCH_SCHEDULE_CONF_WITH_6TISCH_MINIMAL 0
#ifdef ORCHESTRA_UC_RULE_DECL
struct orchestra_rule;
extern struct orchestra_rule ORCHESTRA_UC_RULE_DECL;
#endif
#endif

#define LOG_CONF_LEVEL_RPL     LOG_LEVEL_WARN
#define LOG_CONF_LEVEL_TCPIP   LOG_LEVEL_WARN
#define LOG_CONF_LEVEL_IPV6    LOG_LEVEL_WARN
#define LOG_CONF_LEVEL_6LOWPAN LOG_LEVEL_WARN
#define LOG_CONF_LEVEL_MAC     LOG_LEVEL_INFO
#define LOG_CONF_LEVEL_FRAMER  LOG_LEVEL_WARN
#define LOG_CONF_LEVEL_6TOP    LOG_LEVEL_WARN

#endif /* PROJECT_CONF_H_ */
