#ifndef DD_INFLATE_H
#define DD_INFLATE_H
#include <stddef.h>
int inflate_raw(const unsigned char *in, size_t inlen, unsigned char *out, size_t outlen);
unsigned int crc32_buf(const unsigned char *p, size_t n);
#endif
