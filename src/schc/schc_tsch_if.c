#include "schc_tsch_if.h"
#include <string.h>

#if defined(CONTIKI) && MAC_CONF_WITH_TSCH
#include "net/mac/tsch/tsch.h"
#endif

static schc_tsch_handler_t handler;
static schc_tsch_class_fn_t class_fn;
static uint32_t notify_count;

/*---------------------------------------------------------------------------*/
void
schc_tsch_register(schc_tsch_handler_t h)
{
  handler = h;
}
/*---------------------------------------------------------------------------*/
void
schc_tsch_notify(const struct schc_tsch_meta *meta)
{
  struct schc_tsch_meta m;

  notify_count++;
  if(handler == NULL) {
    return;
  }
  memcpy(&m, meta, sizeof(m));
#if defined(CONTIKI) && MAC_CONF_WITH_TSCH
  if(m.asn_created == 0) {
    m.asn_created = ((uint64_t)tsch_current_asn.ms1b << 32) | tsch_current_asn.ls4b;
  }
#endif
  handler(&m);
}
/*---------------------------------------------------------------------------*/
void
schc_tsch_register_class(schc_tsch_class_fn_t fn)
{
  class_fn = fn;
}
/*---------------------------------------------------------------------------*/
uint8_t
schc_tsch_tx_class(const linkaddr_t *peer)
{
  return class_fn != NULL ? class_fn(peer) : SCHC_SLOT_CLASS_NONE;
}
/*---------------------------------------------------------------------------*/
/* DSCP xxxx11 (experimental / local use, RFC 2474): 000011 and 000111. */
uint8_t
schc_tsch_class_to_tc(uint8_t slot_class)
{
  return slot_class > 1 ? 0 : (uint8_t)((0x03 | (slot_class << 2)) << 2);
}
/*---------------------------------------------------------------------------*/
uint8_t
schc_tsch_tc_to_class(uint8_t tc)
{
  uint8_t dscp = tc >> 2;

  return dscp == 0x03 ? 0 : dscp == 0x07 ? 1 : SCHC_SLOT_CLASS_NONE;
}
/*---------------------------------------------------------------------------*/
uint32_t
schc_tsch_notify_count(void)
{
  return notify_count;
}
/*---------------------------------------------------------------------------*/
uint8_t
schc_tsch_expected_slots(uint8_t n_frames, uint16_t etx_x128, uint8_t ack_frames)
{
  uint32_t slots;

  if(etx_x128 < 128) {
    etx_x128 = 128;
  }
  slots = ((uint32_t)n_frames * etx_x128 + 127) / 128 + ack_frames;
  return slots > 255 ? 255 : (uint8_t)slots;
}
/*---------------------------------------------------------------------------*/
