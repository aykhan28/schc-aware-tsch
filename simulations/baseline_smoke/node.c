/*
 * Baseline smoke-test firmware for the schc-aware-tsch project.
 *
 * One binary, two scheduler baselines selected at build time:
 *   SCHED=orchestra : Orchestra (eb_per_time_source, unicast_per_neighbor_rpl_ns,
 *                     default_common)
 *   SCHED=sixtop    : 6TiSCH minimal schedule + 6P negotiated cells through the
 *                     in-tree "sf-simple" scheduling function (stand-in for MSF,
 *                     which is not shipped with Contiki-NG).
 *
 * Node 1 is the RPL/TSCH root and UDP sink. All other nodes periodically send
 * a small UDP datagram (node id + sequence number) to the root.
 *
 * Log lines parsed by analysis/parse_smoke_log.py:
 *   "APP TX seq=<n>"                      sender side (PDR / latency)
 *   "APP RX src=<id> seq=<n> len=<l>"     root side   (PDR / latency)
 *   "CELLS sf=<h> size=<s> links=<n> tx=<n> rx=<n> shared=<n>"  allocation
 *   TSCH-LOG per-slot lines                cell usage
 *   simple-energest period summaries       energy / radio duty cycle
 */

#include "contiki.h"
#include "sys/node-id.h"
#include "sys/log.h"
#include "lib/random.h"
#include "net/netstack.h"
#include "net/routing/routing.h"
#include "net/ipv6/simple-udp.h"
#include "net/mac/tsch/tsch.h"
#include <string.h>
#include <inttypes.h>

#if WITH_SIXTOP
#include "net/mac/tsch/sixtop/sixtop.h"
#include "sf-simple.h"
#endif

#define LOG_MODULE "App"
#define LOG_LEVEL LOG_LEVEL_INFO

#define ROOT_ID          1
#define UDP_PORT         5678
#ifndef SEND_INTERVAL
#define SEND_INTERVAL    (10 * CLOCK_SECOND)
#endif
#define CELLS_INTERVAL   (30 * CLOCK_SECOND)
#define SIXTOP_MAX_CELLS 2

struct app_msg {
  uint16_t src_id;
  uint32_t seq;
} __attribute__((packed));

static struct simple_udp_connection udp_conn;

PROCESS(node_process, "Baseline smoke node");
AUTOSTART_PROCESSES(&node_process);

/*---------------------------------------------------------------------------*/
static void
udp_rx_callback(struct simple_udp_connection *c,
                const uip_ipaddr_t *sender_addr, uint16_t sender_port,
                const uip_ipaddr_t *receiver_addr, uint16_t receiver_port,
                const uint8_t *data, uint16_t datalen)
{
  struct app_msg msg;

  if(datalen < sizeof(msg)) {
    return;
  }
  memcpy(&msg, data, sizeof(msg));
  LOG_INFO("APP RX src=%u seq=%" PRIu32 " len=%u\n",
           msg.src_id, msg.seq, datalen);
}
/*---------------------------------------------------------------------------*/
/* Dump the number of scheduled cells per slotframe (cell allocation). */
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
  static struct etimer send_timer;
  static struct etimer cells_timer;
  static uint32_t seq;
  static uint8_t is_root;
#if WITH_SIXTOP
  static uint8_t sixtop_cells;
#endif
  uip_ipaddr_t dest;
  struct app_msg msg;

  PROCESS_BEGIN();

  is_root = (node_id == ROOT_ID);
  if(is_root) {
    NETSTACK_ROUTING.root_start();
  }
#if WITH_SIXTOP
  sixtop_add_sf(&sf_simple_driver);
#endif
  NETSTACK_MAC.on();

  simple_udp_register(&udp_conn, UDP_PORT, NULL, UDP_PORT, udp_rx_callback);

  etimer_set(&send_timer, SEND_INTERVAL + (random_rand() % SEND_INTERVAL));
  etimer_set(&cells_timer, CELLS_INTERVAL);

  while(1) {
    PROCESS_WAIT_EVENT_UNTIL(ev == PROCESS_EVENT_TIMER);

    if(etimer_expired(&cells_timer)) {
      etimer_reset(&cells_timer);
      log_schedule();
#if WITH_SIXTOP
      /* Negotiate dedicated TX cells towards the TSCH time source via 6P. */
      if(!is_root && tsch_is_associated && sixtop_cells < SIXTOP_MAX_CELLS) {
        struct tsch_neighbor *n = tsch_queue_get_time_source();
        if(n != NULL) {
          LOG_INFO("SIXP ADD request #%u\n", sixtop_cells + 1);
          if(sf_simple_add_links(tsch_queue_get_nbr_address(n), 1) == 0) {
            sixtop_cells++;
          }
        }
      }
#endif
    }

    if(!is_root && etimer_expired(&send_timer)) {
      etimer_reset(&send_timer);
      if(NETSTACK_ROUTING.node_is_reachable() &&
         NETSTACK_ROUTING.get_root_ipaddr(&dest)) {
        msg.src_id = node_id;
        msg.seq = ++seq;
        LOG_INFO("APP TX seq=%" PRIu32 "\n", msg.seq);
        simple_udp_sendto(&udp_conn, &msg, sizeof(msg), &dest);
      } else {
        LOG_INFO("APP NOTJOINED\n");
      }
    }
  }

  PROCESS_END();
}
/*---------------------------------------------------------------------------*/
