#include "layering_run.h"

#include "buffer.h"
#include "pycheck.h"

#include <stdlib.h>
#include <string.h>

static const char *const os_headers[] = {
    "unistd.h", "fcntl.h", "poll.h", "pthread.h", "sched.h", "semaphore.h", "dirent.h", "dlfcn.h", "netdb.h", "termios.h",
    "ftw.h", "glob.h", "grp.h", "pwd.h", "regex.h", "spawn.h", "syslog.h", "utime.h", "wordexp.h", "aio.h", "mqueue.h",
    "libgen.h", "fnmatch.h", "ifaddrs.h", "ucontext.h", "langinfo.h", "nl_types.h", "strings.h", "stropts.h", "tar.h",
    "cpio.h", "monetary.h", "sysexits.h", "windows.h", "winsock2.h", "io.h", "malloc.h", "alloca.h", "endian.h",
    "byteswap.h", "execinfo.h", "err.h", "error.h", "fts.h", "mntent.h", "paths.h", "pty.h", "utmp.h", "utmpx.h", "wait.h",
    "iconv.h"};
static const char *const os_directories[] = {"sys/", "X11/", "linux/", "asm/", "asm-generic/", "netinet/", "arpa/", "net/",
                                             "android/", "bsd/", "mach/", "libkern/", "os/", "windows/"};

struct stale_entry {
    struct text where;
    struct text pattern;
};

static int compare_stale(const void *left, const void *right)
{
    const struct stale_entry *first = left;
    const struct stale_entry *second = right;
    int order = text_compare(first->where, second->where);
    return order != 0 ? order : text_compare(first->pattern, second->pattern);
}

static void add_entries(struct stale_entry *entries, size_t *count, const struct text_list *patterns, struct text where)
{
    for (size_t i = 0; i < patterns->count; i++) {
        struct stale_entry entry = {where, patterns->items[i]};
        entries[(*count)++] = entry;
    }
}

static bool has_slashes(struct text value)
{
    for (size_t i = 0; i + 1 < value.length; i++) {
        if (value.bytes[i] == '/' && value.bytes[i + 1] == '/') {
            return true;
        }
    }
    return false;
}

static void edge_entries(const struct architecture *architecture, struct stale_entry *entries, size_t *count)
{
    for (size_t i = 0; i < architecture->edge_count; i++) {
        struct text ends[2] = {architecture->edges[i].source, architecture->edges[i].target};
        for (size_t j = 0; j < 2; j++) {
            struct stale_entry entry = {text_of("edge"), ends[j]};
            if (has_slashes(ends[j])) {
                entries[(*count)++] = entry;
            }
        }
    }
}

static size_t entry_capacity(const struct architecture *architecture)
{
    size_t total = architecture->testkit.count + architecture->composition.count + 2 * architecture->edge_count + 1;
    for (size_t i = 0; i < architecture->layer_count; i++) {
        total += architecture->layers[i].modules.count;
    }
    return total;
}

static size_t stale_entries(const struct layering_run *run, struct stale_entry *entries)
{
    const struct architecture *architecture = run->architecture;
    size_t count = 0;
    for (size_t i = 0; i < architecture->layer_count; i++) {
        struct buffer where;
        buffer_start(&where, run->context->arena);
        buffer_add_string(&where, "layer ");
        buffer_add_text(&where, architecture->layers[i].name);
        add_entries(entries, &count, &architecture->layers[i].modules, buffer_text(&where));
    }
    add_entries(entries, &count, &architecture->testkit, text_of("testkit"));
    add_entries(entries, &count, &architecture->composition, text_of("composition"));
    edge_entries(architecture, entries, &count);
    return count;
}

static bool matches_a_module(const struct layering_run *run, struct text pattern)
{
    for (size_t i = 0; i < run->modules.count; i++) {
        if (layering_matches(pattern, run->modules.items[i]->label)) {
            return true;
        }
    }
    return false;
}

void layering_stale_findings(const struct layering_run *run)
{
    struct arena *arena = run->context->arena;
    struct stale_entry *entries = arena_allocate(arena, entry_capacity(run->architecture) * sizeof *entries);
    size_t count = stale_entries(run, entries);
    qsort(entries, count, sizeof *entries, compare_stale);
    for (size_t i = 0; i < count; i++) {
        bool repeated = i > 0 && compare_stale(&entries[i - 1], &entries[i]) == 0;
        if (repeated || matches_a_module(run, entries[i].pattern)) {
            continue;
        }
        struct json_value *finding = judge_finding(run->context, "contract-stale", SEVERITY_ERROR);
        json_put_literal(arena, finding, "entry", json_string(arena, entries[i].pattern));
        json_put_literal(arena, finding, "where", json_string(arena, entries[i].where));
    }
}

static bool endpoint_matches(const struct architecture *architecture, struct text endpoint, struct text label, struct text layer)
{
    return layering_is_layer(architecture, endpoint) ? text_equal(endpoint, layer) : text_equal(endpoint, label);
}

static bool is_adapter(const struct architecture *architecture, struct text label, struct text layer)
{
    for (size_t i = 0; i < architecture->edge_count; i++) {
        const struct layer_edge *edge = &architecture->edges[i];
        if (text_is(edge->kind, "port") && endpoint_matches(architecture, edge->target, label, layer)) {
            return true;
        }
    }
    return false;
}

static bool is_os_header(struct text name)
{
    struct name_list headers = {os_headers, sizeof os_headers / sizeof os_headers[0]};
    if (pycheck_name_in(name, headers)) {
        return true;
    }
    for (size_t i = 0; i < sizeof os_directories / sizeof os_directories[0]; i++) {
        size_t length = strlen(os_directories[i]);
        if (name.length >= length && memcmp(name.bytes, os_directories[i], length) == 0) {
            return true;
        }
    }
    return false;
}

static int compare_sites(const void *left, const void *right)
{
    return fact_site_compare(left, right);
}

static void unit_os_findings(const struct layering_run *run, const struct facts *module, const struct facts_unit *unit,
                             struct text layer)
{
    struct arena *arena = run->context->arena;
    size_t count = unit->system_includes.count;
    struct fact_site *sorted = arena_allocate(arena, (count + 1) * sizeof *sorted);
    if (count > 0) {
        memcpy(sorted, unit->system_includes.items, count * sizeof *sorted);
        qsort(sorted, count, sizeof *sorted, compare_sites);
    }
    for (size_t i = 0; i < count; i++) {
        if (!is_os_header(sorted[i].name)) {
            continue;
        }
        struct json_value *finding = judge_target_finding(run->context, "os-header-outside-adapter", module->label);
        json_put_literal(arena, finding, "unit", json_string(arena, unit->name));
        json_put_literal(arena, finding, "header", json_string(arena, sorted[i].name));
        json_put_literal(arena, finding, "file", json_string(arena, sorted[i].file));
        json_put_literal(arena, finding, "line", sorted[i].line);
        json_put_literal(arena, finding, "layer", json_string(arena, layer));
    }
}

void layering_os_findings(const struct layering_run *run, const struct facts *module, struct text layer)
{
    if (is_adapter(run->architecture, module->label, layer)) {
        return;
    }
    for (size_t i = 0; i < module->unit_count; i++) {
        unit_os_findings(run, module, &module->units[i], layer);
    }
}
