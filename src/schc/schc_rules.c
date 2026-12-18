#include "schc_rules.h"

static const uint64_t app_port_map[] = { SCHC_APP_PORT_TELEM, SCHC_APP_PORT_BULK };

/*
 * Rule 1: datagrams to the sink on one of the mapped application ports.
 * Residue: 4 bits (Dev port LSBs) + 1 bit (App port index) = 5 bits.
 */
static const struct schc_field_desc rule_sink_mapped_fields[SCHC_FID_COUNT] = {
  { SCHC_FID_IPV6_VER,        4,  SCHC_MO_EQUAL,  0,  SCHC_CDA_NOT_SENT, 6, NULL, 0 },
  { SCHC_FID_IPV6_TC,         8,  SCHC_MO_EQUAL,  0,  SCHC_CDA_NOT_SENT, 0, NULL, 0 },
  { SCHC_FID_IPV6_FL,         20, SCHC_MO_EQUAL,  0,  SCHC_CDA_NOT_SENT, 0, NULL, 0 },
  { SCHC_FID_IPV6_LEN,        16, SCHC_MO_IGNORE, 0,  SCHC_CDA_COMPUTE,  0, NULL, 0 },
  { SCHC_FID_IPV6_NH,         8,  SCHC_MO_EQUAL,  0,  SCHC_CDA_NOT_SENT, 17, NULL, 0 },
  { SCHC_FID_IPV6_HL,         8,  SCHC_MO_IGNORE, 0,  SCHC_CDA_NOT_SENT, 64, NULL, 0 },
  { SCHC_FID_IPV6_DEV_PREFIX, 64, SCHC_MO_EQUAL,  0,  SCHC_CDA_NOT_SENT, SCHC_NET_PREFIX, NULL, 0 },
  { SCHC_FID_IPV6_DEV_IID,    64, SCHC_MO_IGNORE, 0,  SCHC_CDA_DEVIID,   0, NULL, 0 },
  { SCHC_FID_IPV6_APP_PREFIX, 64, SCHC_MO_EQUAL,  0,  SCHC_CDA_NOT_SENT, SCHC_NET_PREFIX, NULL, 0 },
  { SCHC_FID_IPV6_APP_IID,    64, SCHC_MO_EQUAL,  0,  SCHC_CDA_NOT_SENT, SCHC_SINK_IID, NULL, 0 },
  { SCHC_FID_UDP_DEV_PORT,    16, SCHC_MO_MSB,    12, SCHC_CDA_LSB,      SCHC_DEV_PORT_BASE, NULL, 0 },
  { SCHC_FID_UDP_APP_PORT,    16, SCHC_MO_MATCH_MAPPING, 0, SCHC_CDA_MAPPING_SENT, 0, app_port_map, 2 },
  { SCHC_FID_UDP_LEN,         16, SCHC_MO_IGNORE, 0,  SCHC_CDA_COMPUTE,  0, NULL, 0 },
  { SCHC_FID_UDP_CKSUM,       16, SCHC_MO_IGNORE, 0,  SCHC_CDA_COMPUTE,  0, NULL, 0 },
};

/*
 * Rule 2: any datagram to the sink; both UDP ports sent in full.
 * Residue: 32 bits.
 */
static const struct schc_field_desc rule_sink_ports_fields[SCHC_FID_COUNT] = {
  { SCHC_FID_IPV6_VER,        4,  SCHC_MO_EQUAL,  0, SCHC_CDA_NOT_SENT,   6, NULL, 0 },
  { SCHC_FID_IPV6_TC,         8,  SCHC_MO_EQUAL,  0, SCHC_CDA_NOT_SENT,   0, NULL, 0 },
  { SCHC_FID_IPV6_FL,         20, SCHC_MO_EQUAL,  0, SCHC_CDA_NOT_SENT,   0, NULL, 0 },
  { SCHC_FID_IPV6_LEN,        16, SCHC_MO_IGNORE, 0, SCHC_CDA_COMPUTE,    0, NULL, 0 },
  { SCHC_FID_IPV6_NH,         8,  SCHC_MO_EQUAL,  0, SCHC_CDA_NOT_SENT,   17, NULL, 0 },
  { SCHC_FID_IPV6_HL,         8,  SCHC_MO_IGNORE, 0, SCHC_CDA_NOT_SENT,   64, NULL, 0 },
  { SCHC_FID_IPV6_DEV_PREFIX, 64, SCHC_MO_EQUAL,  0, SCHC_CDA_NOT_SENT,   SCHC_NET_PREFIX, NULL, 0 },
  { SCHC_FID_IPV6_DEV_IID,    64, SCHC_MO_IGNORE, 0, SCHC_CDA_DEVIID,     0, NULL, 0 },
  { SCHC_FID_IPV6_APP_PREFIX, 64, SCHC_MO_EQUAL,  0, SCHC_CDA_NOT_SENT,   SCHC_NET_PREFIX, NULL, 0 },
  { SCHC_FID_IPV6_APP_IID,    64, SCHC_MO_EQUAL,  0, SCHC_CDA_NOT_SENT,   SCHC_SINK_IID, NULL, 0 },
  { SCHC_FID_UDP_DEV_PORT,    16, SCHC_MO_IGNORE, 0, SCHC_CDA_VALUE_SENT, 0, NULL, 0 },
  { SCHC_FID_UDP_APP_PORT,    16, SCHC_MO_IGNORE, 0, SCHC_CDA_VALUE_SENT, 0, NULL, 0 },
  { SCHC_FID_UDP_LEN,         16, SCHC_MO_IGNORE, 0, SCHC_CDA_COMPUTE,    0, NULL, 0 },
  { SCHC_FID_UDP_CKSUM,       16, SCHC_MO_IGNORE, 0, SCHC_CDA_COMPUTE,    0, NULL, 0 },
};

static const struct schc_rule rule_sink_mapped = {
  SCHC_RULE_SINK_MAPPED, "sink-mapped", rule_sink_mapped_fields
};
static const struct schc_rule rule_sink_ports = {
  SCHC_RULE_SINK_PORTS, "sink-ports", rule_sink_ports_fields
};

static const struct schc_rule *const rules[] = { &rule_sink_mapped, &rule_sink_ports };

/*---------------------------------------------------------------------------*/
const struct schc_rule *
schc_rules_get(uint8_t rule_id)
{
  uint8_t i;

  for(i = 0; i < sizeof(rules) / sizeof(rules[0]); i++) {
    if(rules[i]->rule_id == rule_id) {
      return rules[i];
    }
  }
  return NULL;
}
/*---------------------------------------------------------------------------*/
const struct schc_rule *const *
schc_rules_list(uint8_t *count)
{
  *count = (uint8_t)(sizeof(rules) / sizeof(rules[0]));
  return rules;
}
/*---------------------------------------------------------------------------*/
