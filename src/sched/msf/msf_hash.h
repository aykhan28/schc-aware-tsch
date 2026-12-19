/* SAX hash used by RFC 9033 autonomous cells. Platform-independent. */
#ifndef MSF_HASH_H_
#define MSF_HASH_H_

#include <stdint.h>

uint16_t msf_sax(const uint8_t *data, uint8_t len);

#endif /* MSF_HASH_H_ */
