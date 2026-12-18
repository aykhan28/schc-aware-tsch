#include "schc_comp.h"
#include "schc_rules.h"
#include "schc_bitbuf.h"
#include <string.h>

/*---------------------------------------------------------------------------*/
uint64_t
schc_get_be64(const uint8_t *p)
{
  uint64_t v = 0;
  uint8_t i;

  for(i = 0; i < 8; i++) {
    v = (v << 8) | p[i];
  }
  return v;
}
/*---------------------------------------------------------------------------*/
static void
put_be64(uint8_t *p, uint64_t v)
{
  int8_t i;

  for(i = 7; i >= 0; i--) {
    p[i] = (uint8_t)v;
    v >>= 8;
  }
}
/*---------------------------------------------------------------------------*/
static uint16_t
get_be16(const uint8_t *p)
{
  return (uint16_t)((p[0] << 8) | p[1]);
}
/*---------------------------------------------------------------------------*/
static void
put_be16(uint8_t *p, uint16_t v)
{
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t)v;
}
/*---------------------------------------------------------------------------*/
uint16_t
schc_udp_checksum(const uint8_t *pkt, uint16_t pkt_len)
{
  uint32_t sum = 0;
  uint16_t udp_len = (uint16_t)(pkt_len - SCHC_IPV6_HDR_LEN);
  uint16_t i;

  /* Pseudo-header: source, destination, upper-layer length, next header. */
  for(i = 8; i < 40; i += 2) {
    sum += get_be16(&pkt[i]);
  }
  sum += udp_len;
  sum += 17;
  /* UDP header and payload, checksum field taken as zero. */
  for(i = SCHC_IPV6_HDR_LEN; i + 1 < pkt_len; i += 2) {
    if(i != SCHC_IPV6_HDR_LEN + 6) {
      sum += get_be16(&pkt[i]);
    }
  }
  if(i < pkt_len) {
    sum += (uint16_t)(pkt[i] << 8);
  }
  while(sum >> 16) {
    sum = (sum & 0xFFFF) + (sum >> 16);
  }
  sum = ~sum & 0xFFFF;
  return sum == 0 ? 0xFFFF : (uint16_t)sum;
}
/*---------------------------------------------------------------------------*/
int
schc_build_ipv6_udp(uint8_t *out, uint16_t out_cap,
                    const uint8_t src[16], const uint8_t dst[16],
                    uint16_t sport, uint16_t dport, uint8_t hop_limit,
                    const uint8_t *payload, uint16_t payload_len)
{
  uint16_t len = SCHC_IPV6_UDP_HDR_LEN + payload_len;

  if(len > out_cap) {
    return -1;
  }
  memset(out, 0, SCHC_IPV6_UDP_HDR_LEN);
  out[0] = 0x60;
  put_be16(&out[4], (uint16_t)(SCHC_UDP_HDR_LEN + payload_len));
  out[6] = 17;
  out[7] = hop_limit;
  memcpy(&out[8], src, 16);
  memcpy(&out[24], dst, 16);
  put_be16(&out[40], sport);
  put_be16(&out[42], dport);
  put_be16(&out[44], (uint16_t)(SCHC_UDP_HDR_LEN + payload_len));
  memcpy(&out[SCHC_IPV6_UDP_HDR_LEN], payload, payload_len);
  put_be16(&out[46], schc_udp_checksum(out, len));
  return len;
}
/*---------------------------------------------------------------------------*/
/* Parse the 14 IPv6/UDP header fields into an array indexed by FID. */
static void
parse_fields(const uint8_t *p, uint64_t f[SCHC_FID_COUNT])
{
  f[SCHC_FID_IPV6_VER] = p[0] >> 4;
  f[SCHC_FID_IPV6_TC] = (uint64_t)(((p[0] & 0x0F) << 4) | (p[1] >> 4));
  f[SCHC_FID_IPV6_FL] = ((uint64_t)(p[1] & 0x0F) << 16) | ((uint64_t)p[2] << 8) | p[3];
  f[SCHC_FID_IPV6_LEN] = get_be16(&p[4]);
  f[SCHC_FID_IPV6_NH] = p[6];
  f[SCHC_FID_IPV6_HL] = p[7];
  f[SCHC_FID_IPV6_DEV_PREFIX] = schc_get_be64(&p[8]);
  f[SCHC_FID_IPV6_DEV_IID] = schc_get_be64(&p[16]);
  f[SCHC_FID_IPV6_APP_PREFIX] = schc_get_be64(&p[24]);
  f[SCHC_FID_IPV6_APP_IID] = schc_get_be64(&p[32]);
  f[SCHC_FID_UDP_DEV_PORT] = get_be16(&p[40]);
  f[SCHC_FID_UDP_APP_PORT] = get_be16(&p[42]);
  f[SCHC_FID_UDP_LEN] = get_be16(&p[44]);
  f[SCHC_FID_UDP_CKSUM] = get_be16(&p[46]);
}
/*---------------------------------------------------------------------------*/
static void
write_fields(uint8_t *p, const uint64_t f[SCHC_FID_COUNT])
{
  p[0] = (uint8_t)((f[SCHC_FID_IPV6_VER] << 4) | ((f[SCHC_FID_IPV6_TC] >> 4) & 0x0F));
  p[1] = (uint8_t)(((f[SCHC_FID_IPV6_TC] & 0x0F) << 4) | ((f[SCHC_FID_IPV6_FL] >> 16) & 0x0F));
  p[2] = (uint8_t)(f[SCHC_FID_IPV6_FL] >> 8);
  p[3] = (uint8_t)f[SCHC_FID_IPV6_FL];
  put_be16(&p[4], (uint16_t)f[SCHC_FID_IPV6_LEN]);
  p[6] = (uint8_t)f[SCHC_FID_IPV6_NH];
  p[7] = (uint8_t)f[SCHC_FID_IPV6_HL];
  put_be64(&p[8], f[SCHC_FID_IPV6_DEV_PREFIX]);
  put_be64(&p[16], f[SCHC_FID_IPV6_DEV_IID]);
  put_be64(&p[24], f[SCHC_FID_IPV6_APP_PREFIX]);
  put_be64(&p[32], f[SCHC_FID_IPV6_APP_IID]);
  put_be16(&p[40], (uint16_t)f[SCHC_FID_UDP_DEV_PORT]);
  put_be16(&p[42], (uint16_t)f[SCHC_FID_UDP_APP_PORT]);
  put_be16(&p[44], (uint16_t)f[SCHC_FID_UDP_LEN]);
  put_be16(&p[46], (uint16_t)f[SCHC_FID_UDP_CKSUM]);
}
/*---------------------------------------------------------------------------*/
static uint8_t
bits_for(uint8_t n)
{
  uint8_t b = 0;

  while((1u << b) < n) {
    b++;
  }
  return b;
}
/*---------------------------------------------------------------------------*/
static int
map_index(const struct schc_field_desc *fd, uint64_t v)
{
  uint8_t i;

  for(i = 0; i < fd->map_len; i++) {
    if(fd->map[i] == v) {
      return i;
    }
  }
  return -1;
}
/*---------------------------------------------------------------------------*/
static int
field_matches(const struct schc_field_desc *fd, uint64_t v, uint64_t dev_iid)
{
  if(fd->cda == SCHC_CDA_DEVIID && v != dev_iid) {
    return 0;
  }
  switch(fd->mo) {
  case SCHC_MO_EQUAL:
    return v == fd->tv;
  case SCHC_MO_IGNORE:
    return 1;
  case SCHC_MO_MSB:
    return (v >> (fd->fl - fd->mo_arg)) == (fd->tv >> (fd->fl - fd->mo_arg));
  case SCHC_MO_MATCH_MAPPING:
    return map_index(fd, v) >= 0;
  default:
    return 0;
  }
}
/*---------------------------------------------------------------------------*/
static int
rule_matches(const struct schc_rule *r, const uint64_t f[SCHC_FID_COUNT],
             uint64_t dev_iid, int lengths_ok, int cksum_ok)
{
  uint8_t i;

  for(i = 0; i < SCHC_FID_COUNT; i++) {
    const struct schc_field_desc *fd = &r->fields[i];
    if(!field_matches(fd, f[fd->fid], dev_iid)) {
      return 0;
    }
    /* Computed fields must be reproducible, otherwise C/D is not lossless.
     * Hop limit with not-sent/ignore is rebuilt from the TV. */
    if(fd->cda == SCHC_CDA_COMPUTE) {
      if(fd->fid == SCHC_FID_UDP_CKSUM ? !cksum_ok : !lengths_ok) {
        return 0;
      }
    }
    if(fd->cda == SCHC_CDA_NOT_SENT && fd->mo == SCHC_MO_IGNORE && f[fd->fid] != fd->tv) {
      return 0;
    }
  }
  return 1;
}
/*---------------------------------------------------------------------------*/
int
schc_compress(const uint8_t *pkt, uint16_t pkt_len, uint64_t dev_iid,
              uint8_t *out, uint16_t out_cap, uint8_t *rule_id)
{
  uint64_t f[SCHC_FID_COUNT];
  struct schc_bitbuf bb;
  const struct schc_rule *const *list;
  const struct schc_rule *r = NULL;
  uint8_t n, i;
  int lengths_ok, cksum_ok;

  if(pkt_len >= SCHC_IPV6_UDP_HDR_LEN && (pkt[0] >> 4) == 6 && pkt[6] == 17) {
    parse_fields(pkt, f);
    lengths_ok = f[SCHC_FID_IPV6_LEN] == (uint64_t)(pkt_len - SCHC_IPV6_HDR_LEN) &&
                 f[SCHC_FID_UDP_LEN] == (uint64_t)(pkt_len - SCHC_IPV6_HDR_LEN);
    cksum_ok = f[SCHC_FID_UDP_CKSUM] == schc_udp_checksum(pkt, pkt_len);
    list = schc_rules_list(&n);
    for(i = 0; i < n; i++) {
      if(rule_matches(list[i], f, dev_iid, lengths_ok, cksum_ok)) {
        r = list[i];
        break;
      }
    }
  }

  schc_bb_init_write(&bb, out, out_cap);
  if(r == NULL) {
    /* No-compression rule: Rule ID followed by the original datagram. */
    if(schc_bb_put(&bb, SCHC_RULE_NO_COMPRESSION, SCHC_RULE_ID_BITS) < 0 ||
       schc_bb_put_bytes(&bb, pkt, pkt_len) < 0) {
      return -1;
    }
    *rule_id = SCHC_RULE_NO_COMPRESSION;
    return schc_bb_bytes(&bb);
  }

  if(schc_bb_put(&bb, r->rule_id, SCHC_RULE_ID_BITS) < 0) {
    return -1;
  }
  for(i = 0; i < SCHC_FID_COUNT; i++) {
    const struct schc_field_desc *fd = &r->fields[i];
    uint64_t v = f[fd->fid];
    int rc = 0;
    switch(fd->cda) {
    case SCHC_CDA_VALUE_SENT:
      rc = schc_bb_put(&bb, v, fd->fl);
      break;
    case SCHC_CDA_LSB:
      rc = schc_bb_put(&bb, v, (uint8_t)(fd->fl - fd->mo_arg));
      break;
    case SCHC_CDA_MAPPING_SENT:
      rc = schc_bb_put(&bb, (uint64_t)map_index(fd, v), bits_for(fd->map_len));
      break;
    default:
      break;
    }
    if(rc < 0) {
      return -1;
    }
  }
  if(schc_bb_put_bytes(&bb, &pkt[SCHC_IPV6_UDP_HDR_LEN],
                       (uint16_t)(pkt_len - SCHC_IPV6_UDP_HDR_LEN)) < 0) {
    return -1;
  }
  *rule_id = r->rule_id;
  return schc_bb_bytes(&bb);
}
/*---------------------------------------------------------------------------*/
int
schc_decompress(const uint8_t *in, uint16_t in_len, uint64_t dev_iid,
                uint8_t *out, uint16_t out_cap, uint8_t *rule_id)
{
  struct schc_bitbuf bb;
  const struct schc_rule *r;
  uint64_t f[SCHC_FID_COUNT];
  uint64_t v;
  uint16_t payload_len, len;
  uint8_t i;

  schc_bb_init_read(&bb, in, in_len);
  if(schc_bb_get(&bb, &v, SCHC_RULE_ID_BITS) < 0) {
    return -1;
  }
  *rule_id = (uint8_t)v;

  if(*rule_id == SCHC_RULE_NO_COMPRESSION) {
    len = (uint16_t)(in_len - 1);
    if(len > out_cap || len < SCHC_IPV6_UDP_HDR_LEN) {
      return -1;
    }
    memcpy(out, &in[1], len);
    return len;
  }

  r = schc_rules_get(*rule_id);
  if(r == NULL) {
    return -1;
  }
  for(i = 0; i < SCHC_FID_COUNT; i++) {
    const struct schc_field_desc *fd = &r->fields[i];
    uint64_t res = 0;
    switch(fd->cda) {
    case SCHC_CDA_NOT_SENT:
      f[fd->fid] = fd->tv;
      break;
    case SCHC_CDA_VALUE_SENT:
      if(schc_bb_get(&bb, &res, fd->fl) < 0) {
        return -1;
      }
      f[fd->fid] = res;
      break;
    case SCHC_CDA_LSB: {
      uint8_t lsb = (uint8_t)(fd->fl - fd->mo_arg);
      if(schc_bb_get(&bb, &res, lsb) < 0) {
        return -1;
      }
      f[fd->fid] = ((fd->tv >> lsb) << lsb) | res;
      break;
    }
    case SCHC_CDA_MAPPING_SENT:
      if(schc_bb_get(&bb, &res, bits_for(fd->map_len)) < 0 || res >= fd->map_len) {
        return -1;
      }
      f[fd->fid] = fd->map[res];
      break;
    case SCHC_CDA_DEVIID:
      f[fd->fid] = dev_iid;
      break;
    case SCHC_CDA_COMPUTE:
      f[fd->fid] = 0; /* filled below */
      break;
    default:
      return -1;
    }
  }

  /* Remaining bits hold the payload followed by < 8 bits of padding. */
  payload_len = (uint16_t)(schc_bb_remaining(&bb) / 8);
  len = SCHC_IPV6_UDP_HDR_LEN + payload_len;
  if(len > out_cap) {
    return -1;
  }
  if(schc_bb_get_bytes(&bb, &out[SCHC_IPV6_UDP_HDR_LEN], payload_len) < 0) {
    return -1;
  }
  f[SCHC_FID_IPV6_LEN] = SCHC_UDP_HDR_LEN + payload_len;
  f[SCHC_FID_UDP_LEN] = SCHC_UDP_HDR_LEN + payload_len;
  f[SCHC_FID_UDP_CKSUM] = 0;
  write_fields(out, f);
  put_be16(&out[46], schc_udp_checksum(out, len));
  return len;
}
/*---------------------------------------------------------------------------*/
