set -eu
printf '\nstruct util_ctx { int32_t n; };\nstatic int util_ctx_cb(void *ctx) {\n    struct util_ctx *c = ctx;\n    return c->n;\n}\nint32_t util_ctx_get(int32_t n);\nint32_t util_ctx_get(int32_t n) {\n    struct util_ctx c = { n };\n    void *p = (void *)&c;\n    unsigned char *bytes = (unsigned char *)&c;\n    return util_ctx_cb(p) + bytes[0];\n}\n' >> util/util.c
