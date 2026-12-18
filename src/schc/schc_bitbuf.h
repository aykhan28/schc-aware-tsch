/*
 * MSB-first bit buffer used for SCHC residues and F/R headers, plus the
 * CRC32 used as Reassembly Check Sequence (RCS).
 */
#ifndef SCHC_BITBUF_H_
#define SCHC_BITBUF_H_

#include <stdint.h>

struct schc_bitbuf {
  uint8_t *buf;
  uint32_t cap_bits;  /* capacity (write) or valid length (read), in bits */
  uint32_t pos;       /* current bit position */
};

/* Writer: zeroes the buffer. */
void schc_bb_init_write(struct schc_bitbuf *bb, uint8_t *buf, uint16_t cap_bytes);
/* Reader over len_bytes bytes. */
void schc_bb_init_read(struct schc_bitbuf *bb, const uint8_t *buf, uint16_t len_bytes);

/* Append the nbits (<= 64) least significant bits of v. Returns 0 or -1. */
int schc_bb_put(struct schc_bitbuf *bb, uint64_t v, uint8_t nbits);
int schc_bb_put_bytes(struct schc_bitbuf *bb, const uint8_t *src, uint16_t n);
/* Read nbits (<= 64) into *v. Returns 0 or -1. */
int schc_bb_get(struct schc_bitbuf *bb, uint64_t *v, uint8_t nbits);
int schc_bb_get_bytes(struct schc_bitbuf *bb, uint8_t *dst, uint16_t n);

/* Bytes used so far by a writer (trailing bits are zero padding). */
uint16_t schc_bb_bytes(const struct schc_bitbuf *bb);
/* Bits left to read. */
uint32_t schc_bb_remaining(const struct schc_bitbuf *bb);

uint32_t schc_crc32(const uint8_t *data, uint16_t len);

#endif /* SCHC_BITBUF_H_ */
