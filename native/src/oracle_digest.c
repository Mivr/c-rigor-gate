#include "oracle.h"

#include "buffer.h"
#include "json_write.h"
#include "sha256.h"

#include <string.h>

static bool compile_patterns(struct arena *arena, struct oracle_patterns *patterns)
{
    return regex_compile(arena, "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", &patterns->label) &&
           regex_compile(arena, "[A-Za-z0-9_][A-Za-z0-9_.-]*", &patterns->name) &&
           regex_compile(arena, "[A-Za-z0-9_][A-Za-z0-9_.-]{0,95}", &patterns->trace);
}

struct oracle_run *oracle_start(struct judge_context *context)
{
    struct oracle_run *run = arena_allocate(context->arena, sizeof *run);
    memset(run, 0, sizeof *run);
    run->context = context;
    return compile_patterns(context->arena, &run->patterns) ? run : NULL;
}

static struct json_value *pair(struct arena *arena, struct text name, struct text sha)
{
    struct json_value *entry = json_new(arena, JSON_ARRAY);
    json_append(arena, entry, json_string(arena, name));
    json_append(arena, entry, json_string(arena, sha));
    return entry;
}

bool oracle_digest(struct oracle_run *run, struct text *digest)
{
    struct arena *arena = run->context->arena;
    struct json_value *entries = json_new(arena, JSON_ARRAY);
    struct text bytes;
    json_append(arena, entries, pair(arena, text_of("oracle.toml"), run->bundle_sha));
    for (size_t i = 0; i < run->bundle.count; i++) {
        const struct oracle_trace *trace = &run->bundle.items[i];
        json_append(arena, entries, pair(arena, buffer_wrapped(arena, "files/", trace->ident, ".trace"), trace->sha));
    }
    if (!json_canonical_bytes(arena, entries, &bytes, run->context->failure)) {
        return false;
    }
    *digest = sha256_text(arena, bytes);
    return true;
}
