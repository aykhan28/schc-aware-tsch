#include "schc_bitbuf.h"
#include <string.h>

/*---------------------------------------------------------------------------*/
void
schc_bb_init_write(struct schc_bitbuf *bb, uint8_t *buf, uint16_t cap_bytes)
{
  bb->buf = buf;
  bb->cap_bits = (uint32_t)cap_bytes * 8;
  bb->pos = 0;
  memset(buf, 0, cap_bytes);
}
/*---------------------------------------------------------------------------*/
void
schc_bb_init_read(struct schc_bitbuf *bb, const uint8_t *buf, uint16_t len_bytes)
{
  bb->buf = (uint8_t *)buf;
  bb->cap_bits = (uint32_t)len_bytes * 8;
  bb->pos = 0;
}
/*---------------------------------------------------------------------------*/
int
schc_bb_put(struct schc_bitbuf *bb, uint64_t v, uint8_t nbits)
{
  if(nbits > 64 || bb->pos + nbits > bb->cap_bits) {
    return -1;
  }
  while(nbits > 0) {
    uint8_t bit = (uint8_t)((v >> (nbits - 1)) & 1);
    if(bit) {
      bb->buf[bb->pos >> 3] |= (uint8_t)(0x80 >> (bb->pos & 7));
    }
    bb->pos++;
    nbits--;
  }
  return 0;
}
/*---------------------------------------------------------------------------*/
int
schc_bb_put_bytes(struct schc_bitbuf *bb, const uint8_t *src, uint16_t n)
{
  uint16_t i;

  if(bb->pos + (uint32_t)n * 8 > bb->cap_bits) {
    return -1;
  }
  if((bb->pos & 7) == 0) {
    memcpy(&bb->buf[bb->pos >> 3], src, n);
    bb->pos += (uint32_t)n * 8;
    return 0;
  }
  for(i = 0; i < n; i++) {
    schc_bb_put(bb, src[i], 8);
  }
  return 0;
}
/*---------------------------------------------------------------------------*/
int
schc_bb_get(struct schc_bitbuf *bb, uint64_t *v, uint8_t nbits)
{
  uint64_t r = 0;

  if(nbits > 64 || bb->pos + nbits > bb->cap_bits) {
    return -1;
  }
  while(nbits > 0) {
    r = (r << 1) | ((bb->buf[bb->pos >> 3] >> (7 - (bb->pos & 7))) & 1);
    bb->pos++;
    nbits--;
  }
  *v = r;
  return 0;
}
/*---------------------------------------------------------------------------*/
int
schc_bb_get_bytes(struct schc_bitbuf *bb, uint8_t *dst, uint16_t n)
{
  uint16_t i;
  uint64_t v;

  if(bb->pos + (uint32_t)n * 8 > bb->cap_bits) {
    return -1;
  }
  if((bb->pos & 7) == 0) {
    memcpy(dst, &bb->buf[bb->pos >> 3], n);
    bb->pos += (uint32_t)n * 8;
    return 0;
  }
  for(i = 0; i < n; i++) {
    schc_bb_get(bb, &v, 8);
    dst[i] = (uint8_t)v;
  }
  return 0;
}
/*---------------------------------------------------------------------------*/
uint16_t
schc_bb_bytes(const struct schc_bitbuf *bb)
{
  return (uint16_t)((bb->pos + 7) >> 3);
}
/*---------------------------------------------------------------------------*/
uint32_t
schc_bb_remaining(const struct schc_bitbuf *bb)
{
  return bb->cap_bits - bb->pos;
}
/*---------------------------------------------------------------------------*/
uint32_t
schc_crc32(const uint8_t *data, uint16_t len)
{
  uint32_t crc = 0xFFFFFFFFu;
  uint16_t i;
  uint8_t b;

  for(i = 0; i < len; i++) {
    crc ^= data[i];
    for(b = 0; b < 8; b++) {
      crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
    }
  }
  return ~crc;
}
/*---------------------------------------------------------------------------*/
