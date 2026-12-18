/*
 * SCHC static context (RFC 8724 Section 7): field descriptors and rules for
 * the uplink IPv6/UDP datagrams of the schc-aware-tsch experiments.
 * Direction is implicit (uplink): "Dev" = IPv6/UDP source, "App" = sink.
 */
#ifndef SCHC_RULES_H_
#define SCHC_RULES_H_

#include "schc_conf.h"

typedef enum {
  SCHC_FID_IPV6_VER = 0,
  SCHC_FID_IPV6_TC,
  SCHC_FID_IPV6_FL,
  SCHC_FID_IPV6_LEN,
  SCHC_FID_IPV6_NH,
  SCHC_FID_IPV6_HL,
  SCHC_FID_IPV6_DEV_PREFIX,
  SCHC_FID_IPV6_DEV_IID,
  SCHC_FID_IPV6_APP_PREFIX,
  SCHC_FID_IPV6_APP_IID,
  SCHC_FID_UDP_DEV_PORT,
  SCHC_FID_UDP_APP_PORT,
  SCHC_FID_UDP_LEN,
  SCHC_FID_UDP_CKSUM,
  SCHC_FID_COUNT
} schc_fid_t;

/* Matching Operators */
typedef enum {
  SCHC_MO_EQUAL = 0,
  SCHC_MO_IGNORE,
  SCHC_MO_MSB,            /* mo_arg = number of MSBs to match */
  SCHC_MO_MATCH_MAPPING
} schc_mo_t;

/* Compression/Decompression Actions */
typedef enum {
  SCHC_CDA_NOT_SENT = 0,
  SCHC_CDA_VALUE_SENT,
  SCHC_CDA_LSB,           /* sends fl - mo_arg LSBs */
  SCHC_CDA_MAPPING_SENT,  /* sends the index in the mapping list */
  SCHC_CDA_COMPUTE,       /* length / checksum recomputed at decompression */
  SCHC_CDA_DEVIID         /* IID derived from the device (carrier) address */
} schc_cda_t;

struct schc_field_desc {
  uint8_t fid;
  uint8_t fl;             /* field length in bits */
  uint8_t mo;
  uint8_t mo_arg;
  uint8_t cda;
  uint64_t tv;            /* target value */
  const uint64_t *map;    /* mapping list for match-mapping */
  uint8_t map_len;
};

struct schc_rule {
  uint8_t rule_id;
  const char *name;
  const struct schc_field_desc *fields; /* SCHC_FID_COUNT entries, FID order */
};

/* Well-known values of the experiment network (Cooja, RPL root = node 1). */
#define SCHC_NET_PREFIX       0xFD00000000000000ULL
#define SCHC_SINK_IID         0x0201000100010001ULL
#define SCHC_APP_PORT_TELEM   5683
#define SCHC_APP_PORT_BULK    5684
#define SCHC_DEV_PORT_BASE    0xF0B0  /* 12 MSBs fixed, 4 LSBs sent */

const struct schc_rule *schc_rules_get(uint8_t rule_id);
/* Compression rules in matching order (no-compression excluded). */
const struct schc_rule *const *schc_rules_list(uint8_t *count);

#endif /* SCHC_RULES_H_ */
