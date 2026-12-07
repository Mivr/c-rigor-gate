#include "directory.h"
#include "events.h"
#include "file_io.h"
#include "json_read.h"
#include "result.h"

#include <stdio.h>

struct case_files {
    struct text wiring;
    struct text catalogs;
    struct text expected;
    bool has_wiring;
};

static bool read_case(struct arena *arena, const char *directory, struct case_files *files, struct failure *failure)
{
    const char *wiring = directory_join(arena, directory, text_of("wiring.json"));
    const char *catalogs = directory_join(arena, directory, text_of("catalogs.json"));
    files->has_wiring = file_is_regular(wiring);
    files->wiring = text_of("[]");
    files->catalogs = text_of("{}");
    return (!files->has_wiring || file_read(arena, wiring, &files->wiring, failure)) &&
           (!file_is_regular(catalogs) || file_read(arena, catalogs, &files->catalogs, failure)) &&
           file_read(arena, directory_join(arena, directory, text_of("expected.json")), &files->expected, failure);
}

static bool judge_case(struct judge_context *context, const struct case_files *files)
{
    struct json_value *wiring_document = NULL;
    struct json_value *catalog_document = NULL;
    if (!files->has_wiring) {
        return events_check(context, NULL, NULL);
    }
    return json_parse(context->arena, files->wiring, &wiring_document, context->failure) &&
           json_parse(context->arena, files->catalogs, &catalog_document, context->failure) &&
           events_check(context, wiring_document, catalog_document);
}

static bool run_case(struct arena *arena, const char *directory, struct text *actual, struct text *expected)
{
    struct failure failure;
    struct gate_result result;
    struct case_files files;
    failure_clear(&failure);
    result_start(arena, &result, text_of("events"));
    struct judge_context context = {arena, &failure, NULL, &result, false, {{NULL, {NULL, 0}}}, 0};
    if (!read_case(arena, directory, &files, &failure)) {
        return false;
    }
    *expected = files.expected;
    if (!judge_case(&context, &files)) {
        result_internal_error(arena, &result, &failure);
    }
    failure_clear(&failure);
    return result_bytes(arena, &result, actual, &failure);
}

static bool same_bytes(struct text actual, struct text expected)
{
    struct text trimmed = expected;
    while (trimmed.length > 0 && trimmed.bytes[trimmed.length - 1] == '\n') {
        trimmed.length--;
    }
    return text_equal(actual, trimmed) || text_equal(actual, expected);
}

static bool check_case(struct arena *arena, const char *cases, struct text name)
{
    struct text actual = {"", 0};
    struct text expected = {"", 0};
    bool good = run_case(arena, directory_join(arena, cases, name), &actual, &expected) && same_bytes(actual, expected);
    printf("%s %.*s\n", good ? "ok  " : "FAIL", (int)name.length, name.bytes);
    if (!good) {
        printf("  got:      %.*s\n  expected: %.*s\n", (int)actual.length, actual.bytes, (int)expected.length, expected.bytes);
    }
    return good;
}

int main(int argument_count, char **arguments)
{
    struct arena arena;
    struct failure failure;
    struct directory_listing listing;
    arena_open(&arena);
    failure_clear(&failure);
    if (argument_count != 2 || !directory_list(&arena, arguments[1], &listing, &failure)) {
        fprintf(stderr, "usage: events_test CASES_DIRECTORY\n");
        return 2;
    }
    size_t failed = 0;
    for (size_t index = 0; index < listing.count; index++) {
        failed += check_case(&arena, arguments[1], listing.names[index]) ? 0 : 1;
    }
    printf("%zu of %zu cases failed\n", failed, listing.count);
    arena_close(&arena);
    return failed == 0 ? 0 : 1;
}
