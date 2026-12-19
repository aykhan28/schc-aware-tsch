/*
 * Phase 2 smoke-test firmware: mixed SCHC traffic over three schedulers.
 *
 *   SCHED=orchestra   stock Orchestra
 *   SCHED=msf         RFC 9033 MSF (src/sched/msf)
 *   SCHED=schc_aware  MSF base + SCHC-aware ephemeral burst cells
 *
 * Node 1: RPL root and SCHC sink. Other nodes send through SCHC:
 *   - telemetry: 16 B every 10 s, compressed to one frame (rule 1);
 *   - bulk: 400 B every 60 s, fragmented into 9 SCHC fragments;
 *     odd node IDs use ACK-on-Error, even node IDs use No-ACK.
 *
 * Log lines parsed by analysis/parse_sim_log.py:
 *   APP TX type=<tel|bulk> seq=<n> len=<l> frames=<f> [mode=<noack|aoe>]
 *   APP BUSY type=bulk seq=<n>
 *   APP RX src=<id> type=<tel|bulk> seq=<n> len=<l> frags=<f> rule=<r>
 *   CELLS sf=<h> size=<s> links=<n> tx=<n> rx=<n> shared=<n>
 */
#include "contiki.h"
#include "sys/node-id.h"
#include "sys/log.h"
#include "lib/random.h"
#include "net/netstack.h"
#include "net/routing/routing.h"
#include "net/mac/tsch/tsch.h"
#include "schc_net.h"
#include "schc_rules.h"
#include <string.h>
#include <inttypes.h>

#if SCHED_MSF
#include "net/mac/tsch/sixtop/sixtop.h"
#include "msf.h"
#endif
#if SCHED_SCHC_AWARE
#include "schc_aware.h"
#endif

#define LOG_MODULE "App"
#define LOG_LEVEL LOG_LEVEL_INFO

#define ROOT_ID           1
/* Traffic profile; BULK_S = 0 disables bulk traffic. */
#ifndef TELEM_S
#define TELEM_S           10
#endif
#ifndef BULK_S
#define BULK_S            60
#endif
#ifndef BULK_FIRST_S
#define BULK_FIRST_S      (45 + node_id * 7)
#endif
#define TELEM_INTERVAL    (TELEM_S * CLOCK_SECOND)
#define BULK_INTERVAL     ((clock_time_t)BULK_S * CLOCK_SECOND)
#define CELLS_INTERVAL    (30 * CLOCK_SECOND)
#define TELEM_LEN         16
#define BULK_LEN          400
#define TYPE_TELEM        'T'
#define TYPE_BULK         'B'
#define HDR_LEN           7      /* type(1) src(2) seq(4) */

PROCESS(node_process, "Phase 2 smoke node");
AUTOSTART_PROCESSES(&node_process);

/*---------------------------------------------------------------------------*/
static void
put_hdr(uint8_t *p, uint8_t type, uint32_t seq)
{
  p[0] = type;
  p[1] = (uint8_t)(node_id >> 8);
  p[2] = (uint8_t)node_id;
  p[3] = (uint8_t)(seq >> 24);
  p[4] = (uint8_t)(seq >> 16);
  p[5] = (uint8_t)(seq >> 8);
  p[6] = (uint8_t)seq;
}
/*---------------------------------------------------------------------------*/
/* Sink: decompressed datagram delivered by SCHC. */
static void
sink_rx(const uip_ipaddr_t *src, uint16_t src_port, uint16_t dst_port, uint8_t rule_id,
        const uint8_t *payload, uint16_t len, uint8_t frags)
{
  uint16_t i, src_id;
  uint32_t seq;
  uint8_t ok = 1;

  (void)src;
  (void)src_port;
  (void)dst_port;
  if(len < HDR_LEN) {
    return;
  }
  src_id = (uint16_t)((payload[1] << 8) | payload[2]);
  seq = ((uint32_t)payload[3] << 24) | ((uint32_t)payload[4] << 16) |
        ((uint32_t)payload[5] << 8) | payload[6];
  /* Verify the deterministic payload pattern end to end. */
  for(i = HDR_LEN; i < len; i++) {
    ok &= (payload[i] == (uint8_t)(src_id + seq + i));
  }
  LOG_INFO("APP RX src=%u type=%s seq=%" PRIu32 " len=%u frags=%u rule=%u ok=%u\n",
           src_id, payload[0] == TYPE_BULK ? "bulk" : "tel", seq, len, frags, rule_id, ok);
}
/*---------------------------------------------------------------------------*/
static int
send_app(uint8_t type, uint32_t seq, uint16_t len, uint8_t mode)
{
  static uint8_t buf[BULK_LEN];
  uint16_t i;

  put_hdr(buf, type, seq);
  for(i = HDR_LEN; i < len; i++) {
    buf[i] = (uint8_t)(node_id + seq + i);
  }
  return schc_net_send((uint16_t)(SCHC_DEV_PORT_BASE | (node_id & 0x0F)),
                       type == TYPE_BULK ? SCHC_APP_PORT_BULK : SCHC_APP_PORT_TELEM,
                       buf, len, mode, SCHC_URGENCY_NORMAL);
}
/*---------------------------------------------------------------------------*/
static void
log_schedule(void)
{
  struct tsch_slotframe *sf = tsch_schedule_slotframe_head();

  while(sf != NULL) {
    unsigned n = 0, tx = 0, rx = 0, sh = 0;
    struct tsch_link *l = list_head(sf->links_list);
    while(l != NULL) {
      n++;
      tx += (l->link_options & LINK_OPTION_TX) ? 1 : 0;
      rx += (l->link_options & LINK_OPTION_RX) ? 1 : 0;
      sh += (l->link_options & LINK_OPTION_SHARED) ? 1 : 0;
      l = list_item_next(l);
    }
    LOG_INFO("CELLS sf=%u size=%u links=%u tx=%u rx=%u shared=%u\n",
             sf->handle, sf->size.val, n, tx, rx, sh);
    sf = tsch_schedule_slotframe_next(sf);
  }
}
/*---------------------------------------------------------------------------*/
PROCESS_THREAD(node_process, ev, data)
{
  static struct etimer telem_timer, bulk_timer, cells_timer;
  static uint32_t telem_seq, bulk_seq;
  static uint8_t is_root, bulk_mode;
  int n;

  PROCESS_BEGIN();

  is_root = (node_id == ROOT_ID);
  bulk_mode = (node_id & 1) ? SCHC_FRAG_ACK_ON_ERROR : SCHC_FRAG_NO_ACK;
  if(is_root) {
    NETSTACK_ROUTING.root_start();
  }
#if SCHED_MSF
  sixtop_add_sf(&msf_sf);
  msf_start();
#endif
#if SCHED_SCHC_AWARE
  schc_aware_start();
#endif
  NETSTACK_MAC.on();
  schc_net_init(is_root ? sink_rx : NULL);

  etimer_set(&telem_timer, TELEM_INTERVAL + (random_rand() % TELEM_INTERVAL));
#if BULK_S > 0
  etimer_set(&bulk_timer, (clock_time_t)(BULK_FIRST_S) * CLOCK_SECOND);
#endif
  etimer_set(&cells_timer, CELLS_INTERVAL);

  while(1) {
    PROCESS_WAIT_EVENT_UNTIL(ev == PROCESS_EVENT_TIMER);

    if(etimer_expired(&cells_timer)) {
      etimer_reset(&cells_timer);
      log_schedule();
    }
    if(is_root) {
      continue;
    }

    if(etimer_expired(&telem_timer)) {
      etimer_reset(&telem_timer);
      if(NETSTACK_ROUTING.node_is_reachable()) {
        n = send_app(TYPE_TELEM, ++telem_seq, TELEM_LEN, SCHC_FRAG_NO_ACK);
        LOG_INFO("APP TX type=tel seq=%" PRIu32 " len=%u frames=%d\n", telem_seq, TELEM_LEN, n);
      } else {
        LOG_INFO("APP NOTJOINED type=tel\n");
      }
    }

    if(BULK_S > 0 && ev == PROCESS_EVENT_TIMER && data == &bulk_timer) {
      etimer_set(&bulk_timer, BULK_INTERVAL);
      if(NETSTACK_ROUTING.node_is_reachable()) {
        if(schc_net_busy()) {
          LOG_INFO("APP BUSY type=bulk seq=%" PRIu32 "\n", bulk_seq + 1);
        } else {
          n = send_app(TYPE_BULK, ++bulk_seq, BULK_LEN, bulk_mode);
          LOG_INFO("APP TX type=bulk seq=%" PRIu32 " len=%u frames=%d mode=%s\n", bulk_seq,
                   BULK_LEN, n, bulk_mode == SCHC_FRAG_ACK_ON_ERROR ? "aoe" : "noack");
        }
      } else {
        LOG_INFO("APP NOTJOINED type=bulk\n");
      }
    }
  }

  PROCESS_END();
}
/*---------------------------------------------------------------------------*/
