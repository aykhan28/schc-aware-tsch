/*
 * SCHC Compression/Decompression (RFC 8724 Section 7) for IPv6/UDP.
 *
 * SCHC packet layout: Rule ID (8 bits) | compression residue | payload | pad.
 * The no-compression rule (0xFF) carries the original datagram verbatim.
 */
#ifndef SCHC_COMP_H_
#define SCHC_COMP_H_

#include "schc_conf.h"

#define SCHC_IPV6_HDR_LEN 40
#define SCHC_UDP_HDR_LEN  8
#define SCHC_IPV6_UDP_HDR_LEN (SCHC_IPV6_HDR_LEN + SCHC_UDP_HDR_LEN)

/*
 * Compress an IPv6/UDP datagram. dev_iid is the 64-bit IID of the sending
 * device (needed by the DevIID CDA). Falls back to the no-compression rule
 * when no rule matches. Returns the SCHC packet length or -1.
 */
int schc_compress(const uint8_t *pkt, uint16_t pkt_len, uint64_t dev_iid,
                  uint8_t *out, uint16_t out_cap, uint8_t *rule_id);

/*
 * Decompress a SCHC packet into an IPv6/UDP datagram. dev_iid is derived
 * from the device's carrier address. Returns the datagram length or -1.
 */
int schc_decompress(const uint8_t *in, uint16_t in_len, uint64_t dev_iid,
                    uint8_t *out, uint16_t out_cap, uint8_t *rule_id);

/* Build an IPv6/UDP datagram with a valid UDP checksum. Returns length or -1. */
int schc_build_ipv6_udp(uint8_t *out, uint16_t out_cap,
                        const uint8_t src[16], const uint8_t dst[16],
                        uint16_t sport, uint16_t dport, uint8_t hop_limit,
                        const uint8_t *payload, uint16_t payload_len);

/* UDP checksum of an IPv6/UDP datagram (checksum field treated as zero). */
uint16_t schc_udp_checksum(const uint8_t *pkt, uint16_t pkt_len);

/* Read a big-endian 64-bit value (e.g. an IID) from 8 bytes. */
uint64_t schc_get_be64(const uint8_t *p);

#endif /* SCHC_COMP_H_ */
