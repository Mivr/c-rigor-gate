set -eu
printf '\nstruct util_ctx { int n; };\nstatic int util_ctx_cb(void *ctx) {\n    struct util_ctx *c = ctx;\n    return c->n;\n}\nint util_ctx_get(int n);\nint util_ctx_get(int n) {\n    struct util_ctx c = { n };\n    void *p = (void *)&c;\n    unsigned char *bytes = (unsigned char *)&c;\n    return util_ctx_cb(p) + bytes[0];\n}\n' >> util/util.c
