set -eu
cat >> util/util.c <<'CANARY_EOF'

int util_read(const int *p);
int util_read(const int *p)
{
    return *p + 1;
}
int util_peek(int seed);
int util_peek(int seed)
{
    int local = seed;
    return util_read(&local);
}
CANARY_EOF
grep -q 'util_read(&local)' util/util.c
