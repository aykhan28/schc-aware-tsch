/*
 * SCHC (RFC 8724) lightweight adaptation: compile-time parameters.
 *
 * All modules in src/schc/ except schc_net.c are platform independent and
 * compile both inside Contiki-NG and on the host (unit tests, -DSCHC_HOST).
 */
#ifndef SCHC_CONF_H_
#define SCHC_CONF_H_

#include <stdint.h>
#include <stddef.h>

#ifdef CONTIKI
#include "net/linkaddr.h"
#else
/* Host build: 8-byte (EUI-64) link-layer address, layout-compatible with Contiki-NG. */
typedef union {
  uint8_t u8[8];
  uint16_t u16;
} linkaddr_t;
#endif

/*---------------------------------------------------------------------------*/
/* Rule IDs (8-bit, shared static context) */
#define SCHC_RULE_ID_BITS          8
#define SCHC_RULE_SINK_MAPPED      1    /* IPv6/UDP to sink, mapped app port   */
#define SCHC_RULE_SINK_PORTS       2    /* IPv6/UDP to sink, ports sent        */
#define SCHC_RULE_FRAG_NOACK       20   /* F/R No-ACK, uplink                  */
#define SCHC_RULE_FRAG_AOE         21   /* F/R ACK-on-Error, uplink fragments  */
#define SCHC_RULE_FRAG_AOE_ACK     22   /* F/R ACK-on-Error, downlink ACKs     */
#define SCHC_RULE_NO_COMPRESSION   0xFF

/*---------------------------------------------------------------------------*/
/* Sizes */
#ifndef SCHC_CONF_MAX_PACKET
#define SCHC_MAX_PACKET            640  /* max SCHC packet (compressed) bytes  */
#else
#define SCHC_MAX_PACKET            SCHC_CONF_MAX_PACKET
#endif

/* Maximum SCHC bytes carried in one L2 frame (excluding the 2-byte burst
 * header). Chosen so that a carrier frame never triggers 6LoWPAN
 * fragmentation, even with an RPL hop-by-hop option added by relays. */
#ifndef SCHC_CONF_L2_MTU
#define SCHC_L2_MTU                62
#else
#define SCHC_L2_MTU                SCHC_CONF_L2_MTU
#endif

#ifndef SCHC_CONF_TILE_SIZE
#define SCHC_TILE_SIZE             48   /* bytes per tile (both F/R modes)     */
#else
#define SCHC_TILE_SIZE             SCHC_CONF_TILE_SIZE
#endif

/*---------------------------------------------------------------------------*/
/* F/R header fields (RFC 8724 Section 8.3) */
#define SCHC_DTAG_BITS             8    /* T */
#define SCHC_NOACK_FCN_BITS        1    /* N for No-ACK */
#define SCHC_AOE_W_BITS            2    /* M for ACK-on-Error */
#define SCHC_AOE_FCN_BITS          3    /* N for ACK-on-Error */
#define SCHC_AOE_WINDOW_SIZE       7    /* tiles per window (FCN 6..0) */
#define SCHC_AOE_FCN_ALL1          ((1 << SCHC_AOE_FCN_BITS) - 1)
#define SCHC_AOE_MAX_WINDOWS       (1 << SCHC_AOE_W_BITS)
#define SCHC_AOE_MAX_TILES         (SCHC_AOE_MAX_WINDOWS * SCHC_AOE_WINDOW_SIZE)
#define SCHC_RCS_BITS              32   /* CRC32 (IEEE 802.3) */

#ifndef SCHC_CONF_MAX_ACK_REQUESTS
#define SCHC_MAX_ACK_REQUESTS      4
#else
#define SCHC_MAX_ACK_REQUESTS      SCHC_CONF_MAX_ACK_REQUESTS
#endif

#ifndef SCHC_CONF_RX_CONTEXTS
#define SCHC_RX_CONTEXTS           6
#else
#define SCHC_RX_CONTEXTS           SCHC_CONF_RX_CONTEXTS
#endif

/* Burst header prepended to every carrier frame: [burst_len][burst_idx]. */
#define SCHC_BURST_HDR_LEN         2

/*---------------------------------------------------------------------------*/
/* Logging hook: Contiki builds route it to printf with a fixed prefix,
 * host builds silence it unless SCHC_HOST_VERBOSE is defined. */
#if defined(CONTIKI) || defined(SCHC_HOST_VERBOSE)
#include <stdio.h>
#define SCHC_LOG(...) printf(__VA_ARGS__)
#else
#define SCHC_LOG(...) do { } while(0)
#endif

#endif /* SCHC_CONF_H_ */
