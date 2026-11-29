set -eu
cat >> util/util.c <<'CANARY_EOF'

struct util_ctx {
    char *buf;
};
int util_stash(struct util_ctx *ctx, int extra);
int util_stash(struct util_ctx *ctx, int extra)
{
    char local_buf[8] = {0};
    local_buf[0] = 0;
    ctx->buf = local_buf;
    return extra + 1;
}
CANARY_EOF
grep -q 'ctx->buf = local_buf;' util/util.c
