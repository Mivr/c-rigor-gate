set -eu
cat >> util/util.c <<'CANARY_EOF'

struct util_reply {
    int code;
    int size;
};
void util_fill(struct util_reply *r, int code);
void util_fill(struct util_reply *r, int code)
{
    r->code = code;
    r->size = code + 1;
}
int util_reply_size(int code);
int util_reply_size(int code)
{
    struct util_reply r = {0};
    util_fill(&r, code);
    return r.size;
}
CANARY_EOF
grep -q 'struct util_reply r = {0};' util/util.c
