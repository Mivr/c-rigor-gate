/* Gate-owned Mbed TLS 3.6 configuration of `mbedtls_sha256`: the SHA-256 of the gate's own programs (sha256_hex,
 * sha256_text in native/src/sha256.c). Only library/sha256.c and library/platform_util.c are compiled. Everything else is
 * OFF: no SHA-224, no PSA, no platform layer, no threading, no time, no assembly, no self tests. */
#ifndef GATE_SHA256_CONFIG_H
#define GATE_SHA256_CONFIG_H

#define MBEDTLS_SHA256_C

#endif /* GATE_SHA256_CONFIG_H */
