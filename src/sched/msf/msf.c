#include "msf.h"
#include "net/mac/tsch/sixtop/sixp.h"
#include "net/mac/tsch/sixtop/sixp-pkt.h"
#include "net/mac/tsch/sixtop/sixp-trans.h"
#include "net/link-stats.h"
#include "net/packetbuf.h"
#include "net/queuebuf.h"
#include "lib/random.h"
#include "sys/log.h"
#include <string.h>

#define LOG_MODULE "MSF"
#define LOG_LEVEL LOG_LEVEL_INFO

#define ID(a)         ((a)->u8[LINKADDR_SIZE - 1])
#define HK_PERIOD     ((clock_time_t)((uint32_t)MSF_SLOTFRAME_LENGTH * CLOCK_SECOND / 100))
#define CELL_LEN      4
#define RESP_POOL     4

struct msf_cell {
  uint16_t ts;
  uint16_t ch;
};

struct rx_entry {
  uint8_t used;
  linkaddr_t peer;
  struct msf_cell cell;
  uint16_t last_rx;
  uint16_t idle;
};

struct resp_ctx {
  uint8_t used;
  linkaddr_t peer;
  struct msf_cell cell;
  clock_time_t since;   /* reclaimed if the 6P layer never calls back */
};

static linkaddr_t parent;
static uint8_t has_parent;
static struct msf_cell tx_cells[MSF_MAX_NEG_TX_CELLS];
static uint8_t num_tx;
static struct rx_entry rx_cells[MSF_MAX_NEG_RX_CELLS];
static struct resp_ctx resp_pool[RESP_POOL];
static uint16_t num_elapsed, num_used, last_tx_cnt, excluded;
static uint8_t busy;                  /* own 6P request in progress ... */
static linkaddr_t busy_peer;          /* ... with this peer ... */
static clock_time_t busy_since;       /* ... since */
static clock_time_t wait_start, wait_len;   /* waitretry back-off */
static uint8_t need_clear;
static linkaddr_t clear_peer;
static struct msf_cell pending_del;
static uint8_t req_body[4 + MSF_CELL_LIST_SIZE * CELL_LEN];
static uint8_t resp_body[MSF_CELL_LIST_SIZE * CELL_LEN];
static struct ctimer hk_timer;
static uint8_t started;
static msf_packet_ready_hook_t packet_ready_hook;

/*---------------------------------------------------------------------------*/
/* Helpers                                                                    */
/*---------------------------------------------------------------------------*/
static struct msf_cell
auto_cell(const linkaddr_t *a)
{
  struct msf_cell c;
  uint16_t h = msf_sax(a->u8, LINKADDR_SIZE);

  c.ts = (uint16_t)(1 + h % (MSF_SLOTFRAME_LENGTH - 1));
  c.ch = (uint16_t)((h >> 8) % MSF_NUM_CH_OFFSET);
  return c;
}
/*---------------------------------------------------------------------------*/
static void
put_cell(uint8_t *p, const struct msf_cell *c)
{
  p[0] = (uint8_t)c->ts;
  p[1] = (uint8_t)(c->ts >> 8);
  p[2] = (uint8_t)c->ch;
  p[3] = (uint8_t)(c->ch >> 8);
}
/*---------------------------------------------------------------------------*/
static void
get_cell(const uint8_t *p, struct msf_cell *c)
{
  c->ts = (uint16_t)(p[0] | (p[1] << 8));
  c->ch = (uint16_t)(p[2] | (p[3] << 8));
}
/*---------------------------------------------------------------------------*/
static struct tsch_slotframe *
msf_sf_get(void)
{
  return tsch_schedule_get_slotframe_by_handle(MSF_SLOTFRAME_HANDLE);
}
/*---------------------------------------------------------------------------*/
static struct tsch_link *
add_cell(uint8_t opts, const linkaddr_t *peer, const struct msf_cell *c)
{
  struct tsch_slotframe *sf = msf_sf_get();

  if(sf == NULL || c->ts >= MSF_SLOTFRAME_LENGTH ||
     tsch_schedule_get_link_by_timeslot(sf, c->ts) != NULL) {
    return NULL;
  }
  return tsch_schedule_add_link(sf, opts, LINK_TYPE_NORMAL, peer, c->ts, c->ch, 0);
}
/*---------------------------------------------------------------------------*/
static void
remove_cell(const struct msf_cell *c)
{
  struct tsch_slotframe *sf = msf_sf_get();

  if(sf != NULL) {
    tsch_schedule_remove_link_by_offsets(sf, c->ts, c->ch);
  }
}
/*---------------------------------------------------------------------------*/
static uint8_t
is_unicast(const linkaddr_t *a)
{
  return a != NULL && !linkaddr_cmp(a, &linkaddr_null) &&
         !linkaddr_cmp(a, &tsch_broadcast_address) && !linkaddr_cmp(a, &tsch_eb_address);
}
/*---------------------------------------------------------------------------*/
static void
install_auto_tx(const linkaddr_t *a)
{
  struct msf_cell c = auto_cell(a);
  struct tsch_slotframe *sf = msf_sf_get();
  struct tsch_link *l;

  if(sf == NULL || !is_unicast(a)) {
    return;
  }
  l = tsch_schedule_get_link_by_timeslot(sf, c.ts);
  if(l == NULL) {
    tsch_schedule_add_link(sf, LINK_OPTION_TX | LINK_OPTION_SHARED, LINK_TYPE_NORMAL,
                           a, c.ts, c.ch, 0);
  }
}
/*---------------------------------------------------------------------------*/
static void
remove_auto_tx(const linkaddr_t *a)
{
  struct msf_cell c = auto_cell(a);
  struct tsch_slotframe *sf = msf_sf_get();
  struct tsch_link *l;

  if(sf == NULL) {
    return;
  }
  l = tsch_schedule_get_link_by_timeslot(sf, c.ts);
  if(l != NULL && (l->link_options & LINK_OPTION_SHARED) && linkaddr_cmp(&l->addr, a)) {
    tsch_schedule_remove_link(sf, l);
  }
}
/*---------------------------------------------------------------------------*/
static uint16_t
nbr_tx_count(const linkaddr_t *a)
{
  /* cnt_total is only refreshed periodically by link-stats; add cnt_current. */
  const struct link_stats *ls = link_stats_from_lladdr(a);
  return ls != NULL ? (uint16_t)(ls->cnt_total.num_packets_tx + ls->cnt_current.num_packets_tx) : 0;
}
/*---------------------------------------------------------------------------*/
static uint16_t
nbr_rx_count(const linkaddr_t *a)
{
  const struct link_stats *ls = link_stats_from_lladdr(a);
  return ls != NULL ? (uint16_t)(ls->cnt_total.num_packets_rx + ls->cnt_current.num_packets_rx) : 0;
}
/*---------------------------------------------------------------------------*/
static void
reset_counters(void)
{
  num_elapsed = 0;
  num_used = 0;
  excluded = 0;
  last_tx_cnt = has_parent ? nbr_tx_count(&parent) : 0;
}
/*---------------------------------------------------------------------------*/
/* Drop all negotiated cells shared with peer (local state only). */
static void
clear_local(const linkaddr_t *peer)
{
  uint8_t i;

  if(has_parent && linkaddr_cmp(peer, &parent)) {
    for(i = 0; i < num_tx; i++) {
      remove_cell(&tx_cells[i]);
    }
    num_tx = 0;
    reset_counters();
  }
  for(i = 0; i < MSF_MAX_NEG_RX_CELLS; i++) {
    if(rx_cells[i].used && linkaddr_cmp(&rx_cells[i].peer, peer)) {
      remove_cell(&rx_cells[i].cell);
      rx_cells[i].used = 0;
    }
  }
}
/*---------------------------------------------------------------------------*/
/* Ensure the MSF slotframe exists (TSCH wipes the schedule on association). */
static uint8_t
ensure_schedule(void)
{
  struct msf_cell c;

  if(!started || !tsch_is_associated) {
    return 0;
  }
  if(msf_sf_get() != NULL) {
    return 1;
  }
  if(tsch_schedule_add_slotframe(MSF_SLOTFRAME_HANDLE, MSF_SLOTFRAME_LENGTH) == NULL) {
    return 0;
  }
  c = auto_cell(&linkaddr_node_addr);
  tsch_schedule_add_link(msf_sf_get(), LINK_OPTION_RX, LINK_TYPE_NORMAL,
                         &tsch_broadcast_address, c.ts, c.ch, 0);
  /* Any negotiated state is gone with the old schedule. */
  num_tx = 0;
  memset(rx_cells, 0, sizeof(rx_cells));
  busy = 0;
  if(has_parent) {
    install_auto_tx(&parent);
  }
  reset_counters();
  LOG_INFO("MSF SF created len=%u autorx=%u\n", MSF_SLOTFRAME_LENGTH, c.ts);
  return 1;
}
/*---------------------------------------------------------------------------*/
/* 6P initiator                                                               */
/*---------------------------------------------------------------------------*/
static void
request_sent(void *arg, uint16_t arg_len, const linkaddr_t *dest, sixp_output_status_t status)
{
  (void)arg;
  (void)arg_len;
  if(status == SIXP_OUTPUT_STATUS_FAILURE && busy && linkaddr_cmp(dest, &busy_peer)) {
    /* Not delivered at L2: sixtop terminates the transaction without calling
     * the SF. Retry with a new one at a later housekeeping period. */
    busy = 0;
    LOG_INFO("MSF TXFAIL peer=%u\n", ID(dest));
  }
}
/*---------------------------------------------------------------------------*/
static int
send_request(sixp_pkt_cmd_t cmd, const linkaddr_t *peer,
             const struct msf_cell *cells, uint8_t n_cells, uint8_t num_cells)
{
  sixp_pkt_code_t code = (sixp_pkt_code_t)(uint8_t)cmd;
  uint16_t len;
  uint8_t list[MSF_CELL_LIST_SIZE * CELL_LEN];
  uint8_t i;

  memset(req_body, 0, sizeof(req_body));
  if(cmd == SIXP_PKT_CMD_CLEAR) {
    if(sixp_pkt_set_metadata(SIXP_PKT_TYPE_REQUEST, code, 0, req_body, sizeof(req_body)) < 0) {
      return -1;
    }
    len = 2;
  } else {
    for(i = 0; i < n_cells; i++) {
      put_cell(&list[i * CELL_LEN], &cells[i]);
    }
    if(sixp_pkt_set_cell_options(SIXP_PKT_TYPE_REQUEST, code, SIXP_PKT_CELL_OPTION_TX,
                                 req_body, sizeof(req_body)) < 0 ||
       sixp_pkt_set_num_cells(SIXP_PKT_TYPE_REQUEST, code, num_cells,
                              req_body, sizeof(req_body)) < 0 ||
       sixp_pkt_set_cell_list(SIXP_PKT_TYPE_REQUEST, code, list, n_cells * CELL_LEN, 0,
                              req_body, sizeof(req_body)) < 0) {
      return -1;
    }
    len = (uint16_t)(4 + n_cells * CELL_LEN);
  }
  if(sixp_trans_find(peer) != NULL) {
    return -1;                     /* previous transaction still closing */
  }
  busy = 1;
  busy_since = clock_time();
  linkaddr_copy(&busy_peer, peer);
  if(sixp_output(SIXP_PKT_TYPE_REQUEST, code, MSF_SFID, req_body, len, peer,
                 request_sent, NULL, 0) < 0) {
    busy = 0;
    return -1;
  }
  return 0;
}
/*---------------------------------------------------------------------------*/
static void
request_add(void)
{
  struct msf_cell cand[MSF_CELL_LIST_SIZE];
  struct tsch_slotframe *sf = msf_sf_get();
  uint8_t n = 0, tries = 0;

  if(sf == NULL || num_tx >= MSF_MAX_NEG_TX_CELLS) {
    return;
  }
  while(n < MSF_CELL_LIST_SIZE && tries++ < 4 * MSF_CELL_LIST_SIZE) {
    struct msf_cell c;
    uint8_t i, dup = 0;
    c.ts = (uint16_t)(1 + random_rand() % (MSF_SLOTFRAME_LENGTH - 1));
    c.ch = (uint16_t)(random_rand() % MSF_NUM_CH_OFFSET);
    if(tsch_schedule_get_link_by_timeslot(sf, c.ts) != NULL) {
      continue;
    }
    for(i = 0; i < n; i++) {
      dup |= (cand[i].ts == c.ts);
    }
    if(!dup) {
      cand[n++] = c;
    }
  }
  if(n > 0 && send_request(SIXP_PKT_CMD_ADD, &parent, cand, n, 1) == 0) {
    LOG_INFO("MSF ADD req peer=%u cand=%u\n", ID(&parent), n);
  }
}
/*---------------------------------------------------------------------------*/
static void
request_delete(void)
{
  if(num_tx == 0) {
    return;
  }
  pending_del = tx_cells[random_rand() % num_tx];
  if(send_request(SIXP_PKT_CMD_DELETE, &parent, &pending_del, 1, 1) == 0) {
    LOG_INFO("MSF DEL req peer=%u ts=%u\n", ID(&parent), pending_del.ts);
  }
}
/*---------------------------------------------------------------------------*/
static void
response_input(sixp_pkt_rc_t rc, const uint8_t *body, uint16_t body_len,
               const linkaddr_t *peer)
{
  sixp_trans_t *trans = sixp_trans_find(peer);
  const uint8_t *list;
  sixp_pkt_offset_t list_len;
  sixp_pkt_cmd_t cmd;
  struct msf_cell c;
  uint8_t i;

  busy = 0;
  if(trans == NULL) {
    return;
  }
  cmd = sixp_trans_get_cmd(trans);
  if(rc == SIXP_PKT_RC_ERR_SEQNUM) {
    need_clear = 1;
    linkaddr_copy(&clear_peer, peer);
    return;
  }
  if(rc != SIXP_PKT_RC_SUCCESS) {
    /* waitretry (RFC 9033, Table 1) */
    wait_start = clock_time();
    wait_len = MSF_WAIT_DURATION_MIN +
               random_rand() % (MSF_WAIT_DURATION_MAX - MSF_WAIT_DURATION_MIN);
    LOG_INFO("MSF RESP peer=%u cmd=%u rc=%u\n", ID(peer), cmd, rc);
    return;
  }
  if(cmd == SIXP_PKT_CMD_CLEAR) {
    LOG_INFO("MSF CLEAR ok peer=%u\n", ID(peer));
    return;
  }
  if(sixp_pkt_get_cell_list(SIXP_PKT_TYPE_RESPONSE, (sixp_pkt_code_t)(uint8_t)rc,
                            &list, &list_len, body, body_len) < 0) {
    return;
  }
  if(cmd == SIXP_PKT_CMD_ADD) {
    if(list_len < CELL_LEN || !has_parent || !linkaddr_cmp(peer, &parent)) {
      LOG_INFO("MSF ADD empty peer=%u\n", ID(peer));
      return;
    }
    get_cell(list, &c);
    if(num_tx < MSF_MAX_NEG_TX_CELLS && add_cell(LINK_OPTION_TX, peer, &c) != NULL) {
      tx_cells[num_tx++] = c;
      LOG_INFO("MSF ADD ok role=tx peer=%u ts=%u ch=%u cells=%u\n", ID(peer), c.ts, c.ch, num_tx);
    } else {
      /* Cannot install the agreed cell: resynchronize with a CLEAR. */
      need_clear = 1;
      linkaddr_copy(&clear_peer, peer);
    }
  } else if(cmd == SIXP_PKT_CMD_DELETE) {
    for(i = 0; i < num_tx; i++) {
      if(tx_cells[i].ts == pending_del.ts && tx_cells[i].ch == pending_del.ch) {
        remove_cell(&tx_cells[i]);
        tx_cells[i] = tx_cells[--num_tx];
        LOG_INFO("MSF DEL ok role=tx peer=%u ts=%u cells=%u\n", ID(peer), pending_del.ts, num_tx);
        break;
      }
    }
  }
}
/*---------------------------------------------------------------------------*/
/* 6P responder                                                               */
/*---------------------------------------------------------------------------*/
static void
add_response_sent(void *arg, uint16_t arg_len, const linkaddr_t *dest,
                  sixp_output_status_t status)
{
  struct resp_ctx *r = (struct resp_ctx *)arg;
  uint8_t i;

  (void)arg_len;
  (void)dest;
  if(r == NULL || !r->used) {
    return;
  }
  /* Install the RX cell only once the response is acknowledged at L2. */
  if(status == SIXP_OUTPUT_STATUS_SUCCESS) {
    for(i = 0; i < MSF_MAX_NEG_RX_CELLS; i++) {
      if(!rx_cells[i].used) {
        if(add_cell(LINK_OPTION_RX, &r->peer, &r->cell) != NULL) {
          rx_cells[i].used = 1;
          linkaddr_copy(&rx_cells[i].peer, &r->peer);
          rx_cells[i].cell = r->cell;
          rx_cells[i].last_rx = nbr_rx_count(&r->peer);
          rx_cells[i].idle = 0;
          LOG_INFO("MSF ADD ok role=rx peer=%u ts=%u ch=%u\n", ID(&r->peer), r->cell.ts, r->cell.ch);
        }
        break;
      }
    }
  }
  r->used = 0;
}
/*---------------------------------------------------------------------------*/
static void
send_response(sixp_pkt_rc_t rc, const linkaddr_t *peer, const struct msf_cell *c,
              sixp_sent_callback_t cb, void *arg)
{
  uint16_t len = 0;

  memset(resp_body, 0, sizeof(resp_body));
  if(c != NULL) {
    put_cell(resp_body, c);
    len = CELL_LEN;
  }
  /* sixtop rejects a non-NULL body of length 0 (CLEAR and error responses). */
  sixp_output(SIXP_PKT_TYPE_RESPONSE, (sixp_pkt_code_t)(uint8_t)rc, MSF_SFID,
              len > 0 ? resp_body : NULL, len, peer, cb, arg, arg != NULL ? sizeof(struct resp_ctx) : 0);
}
/*---------------------------------------------------------------------------*/
static void
request_input(sixp_pkt_cmd_t cmd, const uint8_t *body, uint16_t body_len,
              const linkaddr_t *peer)
{
  sixp_pkt_code_t code = (sixp_pkt_code_t)(uint8_t)cmd;
  const uint8_t *list;
  sixp_pkt_offset_t list_len = 0;
  struct tsch_slotframe *sf = msf_sf_get();
  struct msf_cell c;
  uint16_t i;
  uint8_t j;

  if(cmd == SIXP_PKT_CMD_CLEAR) {
    clear_local(peer);
    LOG_INFO("MSF CLEAR rx peer=%u\n", ID(peer));
    send_response(SIXP_PKT_RC_SUCCESS, peer, NULL, NULL, NULL);
    return;
  }
  if(sf == NULL ||
     sixp_pkt_get_cell_list(SIXP_PKT_TYPE_REQUEST, code, &list, &list_len, body, body_len) < 0) {
    send_response(SIXP_PKT_RC_ERR, peer, NULL, NULL, NULL);
    return;
  }

  if(cmd == SIXP_PKT_CMD_ADD) {
    for(i = 0; i + CELL_LEN <= list_len; i += CELL_LEN) {
      get_cell(&list[i], &c);
      if(c.ts < MSF_SLOTFRAME_LENGTH && tsch_schedule_get_link_by_timeslot(sf, c.ts) == NULL) {
        for(j = 0; j < RESP_POOL; j++) {
          if(!resp_pool[j].used) {
            resp_pool[j].used = 1;
            linkaddr_copy(&resp_pool[j].peer, peer);
            resp_pool[j].cell = c;
            resp_pool[j].since = clock_time();
            send_response(SIXP_PKT_RC_SUCCESS, peer, &c, add_response_sent, &resp_pool[j]);
            return;
          }
        }
        send_response(SIXP_PKT_RC_ERR_BUSY, peer, NULL, NULL, NULL);
        return;
      }
    }
    /* No candidate available: success with an empty cell list (RFC 8480). */
    send_response(SIXP_PKT_RC_SUCCESS, peer, NULL, NULL, NULL);
  } else if(cmd == SIXP_PKT_CMD_DELETE) {
    if(list_len >= CELL_LEN) {
      get_cell(list, &c);
      for(j = 0; j < MSF_MAX_NEG_RX_CELLS; j++) {
        if(rx_cells[j].used && linkaddr_cmp(&rx_cells[j].peer, peer) &&
           rx_cells[j].cell.ts == c.ts && rx_cells[j].cell.ch == c.ch) {
          remove_cell(&c);
          rx_cells[j].used = 0;
          LOG_INFO("MSF DEL ok role=rx peer=%u ts=%u\n", ID(peer), c.ts);
          break;
        }
      }
      send_response(SIXP_PKT_RC_SUCCESS, peer, &c, NULL, NULL);
    } else {
      send_response(SIXP_PKT_RC_ERR, peer, NULL, NULL, NULL);
    }
  } else {
    send_response(SIXP_PKT_RC_ERR, peer, NULL, NULL, NULL);
  }
}
/*---------------------------------------------------------------------------*/
/* sixtop SF driver callbacks                                                 */
/*---------------------------------------------------------------------------*/
static void
sf_input(sixp_pkt_type_t type, sixp_pkt_code_t code, const uint8_t *body,
         uint16_t body_len, const linkaddr_t *src)
{
  if(type == SIXP_PKT_TYPE_REQUEST) {
    request_input(code.cmd, body, body_len, src);
  } else if(type == SIXP_PKT_TYPE_RESPONSE) {
    response_input(code.rc, body, body_len, src);
  }
}
/*---------------------------------------------------------------------------*/
static void
sf_timeout(sixp_pkt_cmd_t cmd, const linkaddr_t *peer)
{
  LOG_INFO("MSF TIMEOUT cmd=%u peer=%u\n", cmd, ID(peer));
  if(!busy || !linkaddr_cmp(peer, &busy_peer)) {
    return;       /* responder side: the initiator (child) resolves it */
  }
  busy = 0;
  if(cmd != SIXP_PKT_CMD_CLEAR) {
    /* The responder may have installed cells we never learned about:
     * CLEAR both sides at the next housekeeping period. */
    need_clear = 1;
    linkaddr_copy(&clear_peer, peer);
  }
}
/*---------------------------------------------------------------------------*/
static void
sf_error(sixp_error_t err, sixp_pkt_cmd_t cmd, uint8_t seqno, const linkaddr_t *peer)
{
  (void)seqno;
  if(busy && linkaddr_cmp(peer, &busy_peer)) {
    busy = 0;
  }
  LOG_INFO("MSF ERROR err=%u cmd=%u peer=%u\n", err, cmd, ID(peer));
  if(err == SIXP_ERROR_SCHEDULE_INCONSISTENCY && has_parent && linkaddr_cmp(peer, &parent)) {
    need_clear = 1;
    linkaddr_copy(&clear_peer, peer);
  }
}
/*---------------------------------------------------------------------------*/
static void
sf_init(void)
{
}
/*---------------------------------------------------------------------------*/
const sixtop_sf_t msf_sf = {
  MSF_SFID,
  MSF_6P_TIMEOUT,
  sf_init,
  sf_input,
  sf_timeout,
  sf_error,
};
/*---------------------------------------------------------------------------*/
/* Housekeeping (one MSF slotframe period)                                    */
/*---------------------------------------------------------------------------*/
static void
housekeeping(void *ptr)
{
  struct tsch_slotframe *sf;
  struct tsch_link *l, *next;
  uint16_t now, delta;
  uint8_t i;

  (void)ptr;
  ctimer_reset(&hk_timer);
  if(!ensure_schedule()) {
    return;
  }
  sf = msf_sf_get();

  if(busy && clock_time() - busy_since > MSF_6P_TIMEOUT + 5 * CLOCK_SECOND) {
    busy = 0;                      /* sixtop never reported back */
  }

  /* Pending CLEAR (timeout, inconsistency, parent switch). */
  if(need_clear && !busy) {
    clear_local(&clear_peer);
    if(send_request(SIXP_PKT_CMD_CLEAR, &clear_peer, NULL, 0, 0) == 0) {
      LOG_INFO("MSF CLEAR req peer=%u\n", ID(&clear_peer));
      need_clear = 0;
    }
  }

  /* NumCellsElapsed / NumCellsUsed on the negotiated TX cells to the parent. */
  if(has_parent && num_tx > 0) {
    now = nbr_tx_count(&parent);
    delta = (uint16_t)(now - last_tx_cnt);
    last_tx_cnt = now;
    delta = delta > excluded ? (uint16_t)(delta - excluded) : 0;
    excluded = 0;
    num_elapsed += num_tx;
    num_used += delta < num_tx ? delta : num_tx;
  }

  if(wait_len != 0 && clock_time() - wait_start >= wait_len) {
    wait_len = 0;
  }
  if(has_parent && !busy && !need_clear && wait_len == 0) {
    if(num_tx == 0) {
      request_add();       /* RFC 9033: one negotiated cell after joining */
    } else if(num_elapsed >= MSF_MAX_NUM_CELLS) {
      LOG_INFO("MSF STAT parent=%u cells=%u elapsed=%u used=%u\n",
               ID(&parent), num_tx, num_elapsed, num_used);
      if((uint32_t)num_used * 100 > (uint32_t)MSF_LIM_NUMCELLSUSED_HIGH * num_elapsed) {
        request_add();
      } else if((uint32_t)num_used * 100 < (uint32_t)MSF_LIM_NUMCELLSUSED_LOW * num_elapsed &&
                num_tx > 1) {
        request_delete();
      }
      num_elapsed = 0;
      num_used = 0;
    }
  }

  /* Remove on-demand autonomous TX cells whose queue drained. */
  for(l = list_head(sf->links_list); l != NULL; l = next) {
    next = list_item_next(l);
    if((l->link_options & LINK_OPTION_SHARED) && (l->link_options & LINK_OPTION_TX) &&
       is_unicast(&l->addr) && !(has_parent && linkaddr_cmp(&l->addr, &parent))) {
      struct tsch_neighbor *n = tsch_queue_get_nbr(&l->addr);
      if(n == NULL || tsch_queue_nbr_packet_count(n) == 0) {
        tsch_schedule_remove_link(sf, l);
      }
    }
  }

  /* Response contexts whose sent-callback never fired. */
  for(i = 0; i < RESP_POOL; i++) {
    if(resp_pool[i].used && clock_time() - resp_pool[i].since > 2 * MSF_6P_TIMEOUT) {
      resp_pool[i].used = 0;
    }
  }

  /* Orphan negotiated RX cells: child silent for MSF_RX_IDLE_TICKS. */
  for(i = 0; i < MSF_MAX_NEG_RX_CELLS; i++) {
    if(rx_cells[i].used) {
      now = nbr_rx_count(&rx_cells[i].peer);
      if(now != rx_cells[i].last_rx) {
        rx_cells[i].last_rx = now;
        rx_cells[i].idle = 0;
      } else if(++rx_cells[i].idle >= MSF_RX_IDLE_TICKS) {
        LOG_INFO("MSF GC role=rx peer=%u ts=%u\n", ID(&rx_cells[i].peer), rx_cells[i].cell.ts);
        remove_cell(&rx_cells[i].cell);
        rx_cells[i].used = 0;
      }
    }
  }
}
/*---------------------------------------------------------------------------*/
/* Public API                                                                 */
/*---------------------------------------------------------------------------*/
void
msf_start(void)
{
  started = 1;
  ctimer_set(&hk_timer, HK_PERIOD, housekeeping, NULL);
  LOG_INFO("MSF started sfid=%u len=%u max_num_cells=%u\n",
           MSF_SFID, MSF_SLOTFRAME_LENGTH, MSF_MAX_NUM_CELLS);
}
/*---------------------------------------------------------------------------*/
void
msf_callback_new_time_source(const struct tsch_neighbor *old, const struct tsch_neighbor *new)
{
  const linkaddr_t *a;

  if(old != NULL && (a = tsch_queue_get_nbr_address(old)) != NULL && is_unicast(a)) {
    remove_auto_tx(a);
    if(num_tx > 0) {
      need_clear = 1;   /* release cells at the old parent */
      linkaddr_copy(&clear_peer, a);
    }
    clear_local(a);
  }
  has_parent = 0;
  if(new != NULL && (a = tsch_queue_get_nbr_address(new)) != NULL && is_unicast(a)) {
    linkaddr_copy(&parent, a);
    has_parent = 1;
    if(ensure_schedule()) {
      install_auto_tx(&parent);
    }
    LOG_INFO("MSF PARENT peer=%u\n", ID(&parent));
  }
  num_tx = 0;
  reset_counters();
}
/*---------------------------------------------------------------------------*/
int
msf_callback_packet_ready(void)
{
  const linkaddr_t *dest = packetbuf_addr(PACKETBUF_ADDR_RECEIVER);

  /* On-demand AutoTxCell towards any unicast destination. */
  if(is_unicast(dest) && ensure_schedule()) {
    if(!packetbuf_attr(PACKETBUF_ATTR_MAC_METADATA)) {     /* not a 6P frame */
      struct tsch_neighbor *n = tsch_queue_get_nbr(dest);
      if((n != NULL && tsch_queue_nbr_packet_count(n) >=
          TSCH_QUEUE_NUM_PER_NEIGHBOR - 1 - MSF_QUEUE_RESERVE) ||
         queuebuf_numfree() <= MSF_QUEUE_RESERVE) {
        LOG_INFO("MSF QFULL peer=%u\n", ID(dest));
        return -1;
      }
    }
    install_auto_tx(dest);
  }
  if(is_unicast(dest) && packet_ready_hook != NULL) {
    packet_ready_hook(dest);
  }
  return 0;
}
/*---------------------------------------------------------------------------*/
void
msf_set_packet_ready_hook(msf_packet_ready_hook_t hook)
{
  packet_ready_hook = hook;
}
/*---------------------------------------------------------------------------*/
void
msf_exclude_tx(const linkaddr_t *peer, uint16_t n)
{
  if(has_parent && linkaddr_cmp(peer, &parent)) {
    excluded += n;
  }
}
/*---------------------------------------------------------------------------*/
uint8_t
msf_num_negotiated_tx(void)
{
  return num_tx;
}
/*---------------------------------------------------------------------------*/
