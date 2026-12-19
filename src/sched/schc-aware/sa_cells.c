#include "sa_cells.h"
#include "msf_hash.h"
#include <string.h>

#define MAX_ADDR_LEN 8

/*---------------------------------------------------------------------------*/
/* 32-bit finalizer: spreads SAX values of similar EUI-64s. */
static uint16_t
mix(uint32_t x)
{
  x ^= x >> 16;
  x *= 0x7feb352dU;
  x ^= x >> 15;
  x *= 0x846ca68bU;
  x ^= x >> 16;
  return (uint16_t)x;
}
/*---------------------------------------------------------------------------*/
uint8_t
sa_cells_place(const uint8_t *tx, const uint8_t *rx, uint8_t addr_len,
               uint8_t slot_class, uint8_t k, uint16_t sf_len, uint8_t num_ch,
               struct sa_placement *p, uint16_t *ts)
{
  uint8_t buf[2 * MAX_ADDR_LEN];
  uint16_t per_class = sf_len / 2;   /* an odd last slot stays unused */
  uint16_t first;
  uint8_t j;

  if(slot_class > 1 || addr_len > MAX_ADDR_LEN || per_class == 0 || num_ch == 0) {
    return 0;
  }
  memcpy(buf, tx, addr_len);
  memcpy(&buf[addr_len], rx, addr_len);
  first = (uint16_t)(mix(msf_sax(buf, (uint8_t)(2 * addr_len))) % per_class);
  p->base = (uint16_t)(2 * first + slot_class);
  p->ch = (uint16_t)(1 + mix(msf_sax(rx, addr_len)) % num_ch);
  if(k > per_class) {
    k = (uint8_t)per_class;
  }
  for(j = 0; j < k; j++) {
    ts[j] = (uint16_t)(2 * ((first + j) % per_class) + slot_class);
  }
  return k;
}
/*---------------------------------------------------------------------------*/
uint8_t
sa_cells_tx_class(uint8_t depth, uint8_t rx_class_mask)
{
  uint8_t c = depth & 1;

  if(depth == SA_DEPTH_NONE) {
    return SA_CLASS_NONE;
  }
  if((rx_class_mask & (1 << c)) == 0) {
    return c;
  }
  c ^= 1;
  return (rx_class_mask & (1 << c)) == 0 ? c : SA_CLASS_NONE;
}
/*---------------------------------------------------------------------------*/
