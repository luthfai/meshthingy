// Host stub: channel keys aren't changed in the host tests.
#pragma once
#include <cstddef>
inline int mbedtls_base64_encode(unsigned char *, size_t, size_t *, const unsigned char *, size_t) { return -1; }
inline int mbedtls_base64_decode(unsigned char *, size_t, size_t *, const unsigned char *, size_t) { return -1; }
