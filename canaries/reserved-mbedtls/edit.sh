set -eu
printf '\nint32_t mbedtls_ssl_read(int32_t a);\nint32_t mbedtls_ssl_read(int32_t a) { return a; }\n' >> util/util.c
