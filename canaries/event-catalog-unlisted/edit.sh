set -eu
# An event catalog that catalogs.toml does not list, in a test of //core: the judge reads every .c and .h file of the head (#516).
sed -i '/^CTEST_SUITE/d' core/core_test.c
cat >> core/core_test.c <<'EOT'

typedef struct {
    const char *name;
} ev_catalog;

static const ev_catalog core_events = {"core.events"};

static void t_events(ctest_t *t) {
    CHECK_EQ_I64(t, core_events.name[0], 'c');
}

CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign }, { "events", t_events })
EOT
grep -q '^static const ev_catalog core_events = {' core/core_test.c
