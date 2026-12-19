#include "msf_hash.h"

uint16_t
msf_sax(const uint8_t *d, uint8_t len)
{
  uint32_t h = 0;
  uint8_t i;

  for(i = 0; i < len; i++) {
    h ^= (h << 5) + (h >> 2) + d[i];
  }
  return (uint16_t)(h ^ (h >> 16));
}
