set -eu
cat >> util/util.c <<'CANARY_EOF'

int32_t util_read(const int *p);
int32_t util_read(const int *p)
{
    return *p + 1;
}
int32_t util_peek(int32_t seed);
int32_t util_peek(int32_t seed)
{
    int local = seed;
    return util_read(&local);
}
CANARY_EOF
grep -q 'util_read(&local)' util/util.c
