#include "schc_aware.h"
#include "schc_tsch_if.h"
#include "msf.h"
#include "sa_cells.h"
#include "schc_net.h"
#include "net/mac/tsch/tsch.h"
#include "net/link-stats.h"
#include "sys/log.h"
#include <string.h>

#define LOG_MODULE "SA"
#define LOG_LEVEL LOG_LEVEL_INFO

#define ID(a) ((a)->u8[LINKADDR_SIZE - 1])

enum { ROLE_TX = 0, ROLE_RX = 1 };

struct sa_entry {
  uint8_t used;
  uint8_t role;
  uint8_t active;          /* cells installed */
  uint8_t last_enqueued;   /* TX: last fragment of the burst handed down */
  uint8_t await_last;      /* TX: last fragment not yet in the TSCH queue */
  uint8_t behind;          /* TX: packets queued behind the last fragment */
  uint8_t cls;             /* slot class (parity) */
  uint8_t k;               /* planned cells */
  uint8_t n_ts;            /* installed cells */
  linkaddr_t peer;
  uint16_t plan[SA_K_MAX];
  uint16_t ts[SA_K_MAX];
  uint16_t ch;
  uint16_t base;
  uint16_t ack_base;       /* TX: L2 ACK counter at allocation / activation */
  uint16_t frames;         /* frames seen while allocated */
  clock_time_t t_alloc;
  clock_time_t t_active;
  clock_time_t t_last;
};

static struct sa_entry tx_tab[SA_MAX_TX_PEERS];
static struct sa_entry rx_tab[SA_MAX_RX_PEERS];
static struct ctimer poll_timer;
static uint8_t polling;

/*---------------------------------------------------------------------------*/
static struct tsch_slotframe *
ensure_sf(void)
{
  struct tsch_slotframe *sf = tsch_schedule_get_slotframe_by_handle(SA_SLOTFRAME_HANDLE);

  if(sf == NULL && tsch_is_associated) {
    sf = tsch_schedule_add_slotframe(SA_SLOTFRAME_HANDLE, SA_SLOTFRAME_LENGTH);
    if(sf != NULL) {
      /* Any previous ephemeral state was wiped together with the schedule. */
      memset(tx_tab, 0, sizeof(tx_tab));
      memset(rx_tab, 0, sizeof(rx_tab));
      LOG_INFO("SA SF created len=%u\n", SA_SLOTFRAME_LENGTH);
    }
  }
  return sf;
}
/*---------------------------------------------------------------------------*/
static uint16_t
acked(const linkaddr_t *a)
{
  /* cnt_total is only refreshed periodically by link-stats; add cnt_current. */
  const struct link_stats *ls = link_stats_from_lladdr(a);
  return ls != NULL ?
         (uint16_t)(ls->cnt_total.num_packets_acked + ls->cnt_current.num_packets_acked) : 0;
}
/*---------------------------------------------------------------------------*/
static uint8_t
place(struct sa_entry *e)
{
  const linkaddr_t *tx = e->role == ROLE_TX ? &linkaddr_node_addr : &e->peer;
  const linkaddr_t *rx = e->role == ROLE_TX ? &e->peer : &linkaddr_node_addr;
  struct sa_placement p;

  e->k = sa_cells_place(tx->u8, rx->u8, LINKADDR_SIZE, e->cls, e->k,
                        SA_SLOTFRAME_LENGTH, SA_NUM_CH, &p, e->plan);
  e->base = p.base;
  e->ch = p.ch;
  return e->k;
}
/*---------------------------------------------------------------------------*/
/* Another allocation of the same role already holds this cell. RX cells are
 * shared between children, TX cells are not. */
static uint8_t
rx_slot_shared(const struct sa_entry *e, uint16_t ts)
{
  uint8_t i, j;

  for(i = 0; i < SA_MAX_RX_PEERS; i++) {
    for(j = 0; rx_tab[i].used && &rx_tab[i] != e && j < rx_tab[i].n_ts; j++) {
      if(rx_tab[i].ts[j] == ts) {
        return 1;
      }
    }
  }
  return 0;
}
/*---------------------------------------------------------------------------*/
static void
install(struct sa_entry *e)
{
  struct tsch_slotframe *sf = ensure_sf();
  uint8_t j;

  e->n_ts = 0;
  if(sf == NULL) {
    return;
  }
  for(j = 0; j < e->k; j++) {
    uint16_t ts = e->plan[j];
    struct tsch_link *l = tsch_schedule_get_link_by_timeslot(sf, ts);

    if(l != NULL && e->role == ROLE_RX && rx_slot_shared(e, ts)) {
      e->ts[e->n_ts++] = ts;       /* same channel offset: one RX cell serves both */
    } else if(l != NULL) {
      if(((l->link_options & LINK_OPTION_TX) != 0) != (e->role == ROLE_TX)) {
        /* Must not happen: RX and TX bursts use disjoint slot classes. */
        LOG_WARN("SA CONFLICT role=%s peer=%u ts=%u\n",
                 e->role == ROLE_TX ? "tx" : "rx", ID(&e->peer), ts);
      }
    } else if(tsch_schedule_add_link(sf, e->role == ROLE_TX ?
                                     LINK_OPTION_TX | LINK_OPTION_SHARED : LINK_OPTION_RX,
                                     LINK_TYPE_NORMAL, &e->peer, ts, e->ch, 0) != NULL) {
      e->ts[e->n_ts++] = ts;
    }
  }
  e->active = 1;
  e->t_active = clock_time();
}
/*---------------------------------------------------------------------------*/
static void
release(struct sa_entry *e, const char *reason)
{
  struct tsch_slotframe *sf = tsch_schedule_get_slotframe_by_handle(SA_SLOTFRAME_HANDLE);
  uint8_t j;
  uint16_t used;
  clock_time_t held = e->active ? clock_time() - e->t_active : 0;

  if(sf != NULL) {
    for(j = 0; j < e->n_ts; j++) {
      if(e->role == ROLE_TX || !rx_slot_shared(e, e->ts[j])) {
        tsch_schedule_remove_link_by_offsets(sf, e->ts[j], e->ch);
      }
    }
  }
  used = e->role == ROLE_TX ? (uint16_t)(acked(&e->peer) - e->ack_base) : e->frames;
  LOG_INFO("SA FREE role=%s peer=%u reason=%s cells=%u held_ms=%lu used=%u\n",
           e->role == ROLE_TX ? "tx" : "rx", ID(&e->peer), reason, e->n_ts,
           (unsigned long)(held * 1000 / CLOCK_SECOND), e->active ? used : 0);
  e->used = 0;
}
/*---------------------------------------------------------------------------*/
static struct sa_entry *
find(struct sa_entry *tab, uint8_t n, const linkaddr_t *peer, uint8_t create)
{
  uint8_t i;
  struct sa_entry *free_e = NULL;

  for(i = 0; i < n; i++) {
    if(tab[i].used && linkaddr_cmp(&tab[i].peer, peer)) {
      return &tab[i];
    }
    if(!tab[i].used && free_e == NULL) {
      free_e = &tab[i];
    }
  }
  if(create && free_e != NULL) {
    memset(free_e, 0, sizeof(*free_e));
    free_e->used = 1;
    linkaddr_copy(&free_e->peer, peer);
  }
  return create ? free_e : NULL;
}
/*---------------------------------------------------------------------------*/
static void poll(void *ptr);

static void
start_polling(void)
{
  if(!polling) {
    polling = 1;
    ctimer_set(&poll_timer, SA_POLL_PERIOD, poll, NULL);
  }
}
/*---------------------------------------------------------------------------*/
static void
poll(void *ptr)
{
  clock_time_t now = clock_time();
  uint8_t i, any = 0;

  (void)ptr;
  for(i = 0; i < SA_MAX_TX_PEERS; i++) {
    struct sa_entry *e = &tx_tab[i];
    if(!e->used) {
      continue;
    }
    if(e->await_last && now - e->t_last > CLOCK_SECOND / 10) {
      e->await_last = 0;           /* the last fragment was not accepted */
    }
    if(e->last_enqueued && !e->await_last) {
      /* The receiver frees its RX cells on the last fragment, so the TX
       * cells must go as soon as that fragment has left the (FIFO) queue:
       * only packets queued behind it may remain. */
      struct tsch_neighbor *n = tsch_queue_get_nbr(&e->peer);
      if(n == NULL || tsch_queue_nbr_packet_count(n) <= e->behind) {
        release(e, "done");
        continue;
      }
    }
    if(!e->active) {
      /* Activate once the receiver acknowledged a frame: it now listens. */
      if(acked(&e->peer) != e->ack_base) {
        install(e);
        e->ack_base = acked(&e->peer);
        LOG_INFO("SA ACTIVE peer=%u cells=%u/%u wait_ms=%lu\n", ID(&e->peer), e->n_ts, e->k,
                 (unsigned long)((now - e->t_alloc) * 1000 / CLOCK_SECOND));
      } else if(now - e->t_alloc > SA_MAX_LIFETIME) {
        release(e, "lifetime");
        continue;
      }
    } else {
      /* Repeated failures: the receiver does not listen on these cells (it
       * timed out or could not install them). Fall back to base cells before
       * the MAC drops the frame. */
      struct tsch_neighbor *n = tsch_queue_get_nbr(&e->peer);
      struct tsch_packet *head = n != NULL ? tsch_queue_get_packet_for_nbr(n, NULL) : NULL;
      if(head != NULL && head->transmissions >= SA_DEAF_LIMIT) {
        release(e, "deaf");
        continue;
      }
      if(now - e->t_alloc > SA_MAX_LIFETIME) {
        release(e, "lifetime");
        continue;
      }
    }
    any = 1;
  }
  for(i = 0; i < SA_MAX_RX_PEERS; i++) {
    struct sa_entry *e = &rx_tab[i];
    if(!e->used) {
      continue;
    }
    if(now - e->t_last > SA_RX_IDLE) {
      release(e, "idle");
      continue;
    }
    if(now - e->t_alloc > SA_MAX_LIFETIME) {
      release(e, "lifetime");
      continue;
    }
    any = 1;
  }
  if(any) {
    ctimer_reset(&poll_timer);
  } else {
    polling = 0;
  }
}
/*---------------------------------------------------------------------------*/
static uint8_t
plan_cells(const struct schc_tsch_meta *m)
{
  /* The first frame of a burst goes on the base schedule; ephemeral cells
   * serve the remaining frames, bounded by the ETX-weighted estimate. */
  uint8_t remaining = (uint8_t)(m->num_frags - m->frag_index);
  uint8_t k = (uint8_t)(remaining > 1 ? remaining - 1 : 0);

  if(m->expected_burst_slots > 1 && m->expected_burst_slots - 1 < k) {
    k = (uint8_t)(m->expected_burst_slots - 1);
  }
  return k > SA_K_MAX ? SA_K_MAX : k;
}
/*---------------------------------------------------------------------------*/
static uint8_t
rx_class_mask(void)
{
  uint8_t i, mask = 0;

  for(i = 0; i < SA_MAX_RX_PEERS; i++) {
    if(rx_tab[i].used) {
      mask |= (uint8_t)(1 << rx_tab[i].cls);
    }
  }
  return mask;
}
/*---------------------------------------------------------------------------*/
/* Class signalled to the next hop with every frame of a burst. */
static uint8_t
tx_class(const linkaddr_t *peer)
{
  const struct sa_entry *e = find(tx_tab, SA_MAX_TX_PEERS, peer, 0);
  return e != NULL ? e->cls : SCHC_SLOT_CLASS_NONE;
}
/*---------------------------------------------------------------------------*/
static void
on_hop_tx(const struct schc_tsch_meta *m)
{
  struct sa_entry *e = find(tx_tab, SA_MAX_TX_PEERS, &m->peer_addr, 0);
  uint8_t k, cls;

  /* Excluded from MSF's NumCellsUsed: bursts are served by ephemeral cells. */
  msf_exclude_tx(&m->peer_addr, 1);

  if(e == NULL) {
    k = plan_cells(m);
    cls = sa_cells_tx_class(schc_net_depth(), rx_class_mask());
    if(k == 0 || cls == SA_CLASS_NONE || ensure_sf() == NULL ||
       (e = find(tx_tab, SA_MAX_TX_PEERS, &m->peer_addr, 1)) == NULL) {
      return;
    }
    e->role = ROLE_TX;
    e->cls = cls;
    e->k = k;
    place(e);
    e->ack_base = acked(&m->peer_addr);
    e->t_alloc = clock_time();
    LOG_INFO("SA ALLOC role=tx peer=%u frames=%u cells=0/%u base=%u ch=%u class=%u\n",
             ID(&m->peer_addr), (unsigned)(m->num_frags - m->frag_index), k, e->base, e->ch,
             e->cls);
  } else if(m->frag_index == 0) {
    e->last_enqueued = 0;          /* a new burst extends the allocation */
    e->t_alloc = clock_time();
  }
  e->frames++;
  e->t_last = clock_time();
  if(m->is_last_frag) {
    e->last_enqueued = 1;
    e->await_last = 1;             /* this hook runs before the TSCH enqueue */
    e->behind = 0;
  }
  start_polling();
}
/*---------------------------------------------------------------------------*/
/* Every unicast packet entering the TSCH queue (MSF PACKET_READY hook). */
static void
on_packet_ready(const linkaddr_t *dest)
{
  struct sa_entry *e = find(tx_tab, SA_MAX_TX_PEERS, dest, 0);

  if(e == NULL || !e->last_enqueued) {
    return;
  }
  if(e->await_last) {
    e->await_last = 0;             /* the last fragment itself */
  } else if(e->behind < 255) {
    e->behind++;
  }
}
/*---------------------------------------------------------------------------*/
static void
on_hop_rx(const struct schc_tsch_meta *m)
{
  struct sa_entry *e = find(rx_tab, SA_MAX_RX_PEERS, &m->peer_addr, 0);
  uint8_t i, k;

  if(e == NULL) {
    k = plan_cells(m);
    for(i = 0; i < SA_MAX_TX_PEERS; i++) {
      if(tx_tab[i].used && tx_tab[i].cls == m->slot_class) {
        /* Stale depth on one side: refuse; the sender detects the deaf cells. */
        LOG_INFO("SA REFUSE peer=%u class=%u\n", ID(&m->peer_addr), m->slot_class);
        return;
      }
    }
    if(m->is_last_frag || k == 0 || m->slot_class > 1 || ensure_sf() == NULL ||
       (e = find(rx_tab, SA_MAX_RX_PEERS, &m->peer_addr, 1)) == NULL) {
      return;
    }
    e->role = ROLE_RX;
    e->cls = m->slot_class;
    e->k = k;
    place(e);
    e->t_alloc = clock_time();
    install(e);
    LOG_INFO("SA ALLOC role=rx peer=%u frames=%u cells=%u/%u base=%u ch=%u class=%u\n",
             ID(&m->peer_addr), (unsigned)(m->num_frags - m->frag_index), e->n_ts, k,
             e->base, e->ch, e->cls);
  } else if(m->frag_index == 0) {
    e->t_alloc = clock_time();     /* back-to-back burst */
  }
  e->frames++;
  e->t_last = clock_time();
  if(m->is_last_frag) {
    release(e, "last");
    return;
  }
  start_polling();
}
/*---------------------------------------------------------------------------*/
static void
handler(const struct schc_tsch_meta *m)
{
  switch(m->event) {
  case SCHC_TSCH_EV_HOP_TX:
    if(m->num_frags > 1) {
      on_hop_tx(m);
    }
    break;
  case SCHC_TSCH_EV_HOP_RX:
    if(m->num_frags > 1) {
      on_hop_rx(m);
    }
    break;
  case SCHC_TSCH_EV_BURST_START:
    LOG_INFO("SA BURST frags=%u mode=%u expected_slots=%u comp=%u\n",
             m->num_frags, m->frag_mode, m->expected_burst_slots, m->comp_len);
    break;
  default:
    /* SINGLE: compressed single-frame datagram, served by the base
     * schedule without any additional cell. */
    break;
  }
}
/*---------------------------------------------------------------------------*/
void
schc_aware_start(void)
{
  memset(tx_tab, 0, sizeof(tx_tab));
  memset(rx_tab, 0, sizeof(rx_tab));
  schc_tsch_register(handler);
  schc_tsch_register_class(tx_class);
  msf_set_packet_ready_hook(on_packet_ready);
  LOG_INFO("SA started len=%u kmax=%u\n", SA_SLOTFRAME_LENGTH, SA_K_MAX);
}
/*---------------------------------------------------------------------------*/
