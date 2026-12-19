/*
 * Copyright (c) 2016, Inria.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the Institute nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE INSTITUTE AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE INSTITUTE OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 */
/*
 * Derived from Contiki-NG os/services/orchestra/
 * orchestra-rule-unicast-per-neighbor-rpl-ns.c (S. Duquennoy, A. Elsts).
 *
 * Receiver-based unicast slotframe for RPL non-storing mode; same schedule
 * and packet selection as the in-tree rule. Only link removal differs. The
 * in-tree rule removes the TX link of the old parent on every parent switch:
 *   - the old parent usually stays an IPv6 neighbor, and select_packet() keeps
 *     assigning packets for it to a timeslot without any link, so they are
 *     never sent and fill the shared packet buffer;
 *   - the link is also lost for other neighbors with the same hash.
 * Here a TX link is kept while any neighbor hashes to its timeslot.
 */
#include "contiki.h"
#include "orchestra.h"
#include "net/ipv6/uip-ds6-nbr.h"
#include "net/packetbuf.h"

static uint16_t slotframe_handle;
static struct tsch_slotframe *sf_unicast;

/*---------------------------------------------------------------------------*/
static uint16_t
node_timeslot(const linkaddr_t *addr)
{
  return ORCHESTRA_LINKADDR_HASH(addr) % ORCHESTRA_UNICAST_PERIOD;
}
/*---------------------------------------------------------------------------*/
static uint16_t
node_channel_offset(const linkaddr_t *addr)
{
  return ORCHESTRA_LINKADDR_HASH(addr) %
         (ORCHESTRA_UNICAST_MAX_CHANNEL_OFFSET - ORCHESTRA_UNICAST_MIN_CHANNEL_OFFSET + 1) +
         ORCHESTRA_UNICAST_MIN_CHANNEL_OFFSET;
}
/*---------------------------------------------------------------------------*/
static struct tsch_link *
find_tx_link(uint16_t timeslot)
{
  struct tsch_link *l;

  for(l = list_head(sf_unicast->links_list); l != NULL; l = list_item_next(l)) {
    if(l->timeslot == timeslot && (l->link_options & LINK_OPTION_TX)) {
      return l;
    }
  }
  return NULL;
}
/*---------------------------------------------------------------------------*/
static void
add_uc_link(const linkaddr_t *addr)
{
  if(addr != NULL && find_tx_link(node_timeslot(addr)) == NULL) {
    /* select_packet() sets the channel offset per packet. */
    tsch_schedule_add_link(sf_unicast, LINK_OPTION_SHARED | LINK_OPTION_TX,
                           LINK_TYPE_NORMAL, &tsch_broadcast_address,
                           node_timeslot(addr), 0, 0);
  }
}
/*---------------------------------------------------------------------------*/
static uint8_t
timeslot_needed(uint16_t timeslot)
{
  uip_ds6_nbr_t *nbr;
  const linkaddr_t *ts_addr = tsch_queue_get_nbr_address(tsch_queue_get_time_source());

  if(ts_addr != NULL && node_timeslot(ts_addr) == timeslot) {
    return 1;
  }
  for(nbr = uip_ds6_nbr_head(); nbr != NULL; nbr = uip_ds6_nbr_next(nbr)) {
    const linkaddr_t *a = (const linkaddr_t *)uip_ds6_nbr_get_ll(nbr);
    if(a != NULL && node_timeslot(a) == timeslot) {
      return 1;
    }
  }
  return 0;
}
/*---------------------------------------------------------------------------*/
static void
neighbor_updated(const linkaddr_t *addr, uint8_t is_added)
{
  struct tsch_link *l;

  if(addr == NULL) {
    return;
  }
  if(is_added) {
    add_uc_link(addr);
    return;
  }
  /* Called after the neighbor left the table. */
  if(!timeslot_needed(node_timeslot(addr)) &&
     (l = find_tx_link(node_timeslot(addr))) != NULL) {
    tsch_schedule_remove_link(sf_unicast, l);
  }
  tsch_queue_free_packets_to(addr);
}
/*---------------------------------------------------------------------------*/
static void
new_time_source(const struct tsch_neighbor *old, const struct tsch_neighbor *new)
{
  if(new != old && new != NULL) {
    add_uc_link(tsch_queue_get_nbr_address(new));
  }
}
/*---------------------------------------------------------------------------*/
static int
select_packet(uint16_t *slotframe, uint16_t *timeslot, uint16_t *channel_offset)
{
  const linkaddr_t *dest = packetbuf_addr(PACKETBUF_ADDR_RECEIVER);

  if(packetbuf_attr(PACKETBUF_ATTR_FRAME_TYPE) != FRAME802154_DATAFRAME ||
     orchestra_is_root_schedule_active(dest) ||
     linkaddr_cmp(dest, &linkaddr_null)) {
    return 0;
  }
  /* A unicast destination outside the neighbor table still needs a link. */
  add_uc_link(dest);
  if(slotframe != NULL) {
    *slotframe = slotframe_handle;
  }
  if(timeslot != NULL) {
    *timeslot = node_timeslot(dest);
  }
  if(channel_offset != NULL) {
    *channel_offset = node_channel_offset(dest);
  }
  return 1;
}
/*---------------------------------------------------------------------------*/
static void
init(uint16_t sf_handle)
{
  slotframe_handle = sf_handle;
  sf_unicast = tsch_schedule_add_slotframe(slotframe_handle, ORCHESTRA_UNICAST_PERIOD);
  tsch_schedule_add_link(sf_unicast, LINK_OPTION_RX, LINK_TYPE_NORMAL,
                         &tsch_broadcast_address, node_timeslot(&linkaddr_node_addr),
                         node_channel_offset(&linkaddr_node_addr), 1);
}
/*---------------------------------------------------------------------------*/
struct orchestra_rule unicast_ns_fixed = {
  init,
  new_time_source,
  select_packet,
  NULL,
  NULL,
  neighbor_updated,
  NULL,
  "unicast per neighbor non-storing (fixed)",
  ORCHESTRA_UNICAST_PERIOD,
};
