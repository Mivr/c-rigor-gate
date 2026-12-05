#include "sim_compare.h"

#include "json_write.h"
#include "native_text.h"
#include "pylines.h"
#include "sim_hashes.h"

#include <stdio.h>

enum { IDENTITY_SEEDS = 10, COMPARE_SAME = 0, COMPARE_DIFFERENT = 1, COMPARE_UNREADABLE = 2 };

static struct json_value *row_json(struct arena *arena, const struct sim_hash_row *row)
{
    struct json_value *list = json_new(arena, JSON_ARRAY);
    json_append(arena, list, json_string(arena, row->seed));
    json_append(arena, list, json_string(arena, row->trace));
    json_append(arena, list, json_string(arena, row->state));
    return list;
}

static bool rows_equal(const struct sim_hash_row *left, const struct sim_hash_row *right)
{
    return text_equal(left->seed, right->seed) && text_equal(left->trace, right->trace) && text_equal(left->state, right->state);
}

static bool compare_seed(struct buffer *out, const struct sim_hashes *modes, int index)
{
    char digit = (char)('0' + index);
    struct text name = {&digit, 1};
    const struct sim_hash_row *release = sim_hashes_find(&modes[0], name);
    const struct sim_hash_row *san = sim_hashes_find(&modes[1], name);
    if (release != NULL && san != NULL && rows_equal(release, san)) {
        return true;
    }
    struct json_value *finding = json_new(out->arena, JSON_OBJECT);
    json_put_literal(out->arena, finding, "index", json_integer(out->arena, index));
    json_put_literal(out->arena, finding, "rule", json_literal(out->arena, "sim-nondeterministic"));
    if (release == NULL || san == NULL) {
        json_put_literal(out->arena, finding, "why", json_literal(out->arena, "missing in one mode"));
    } else {
        json_put_literal(out->arena, finding, "why", json_literal(out->arena, "release and san differ"));
        json_put_literal(out->arena, finding, "release", row_json(out->arena, release));
        json_put_literal(out->arena, finding, "san", row_json(out->arena, san));
    }
    json_write_canonical(out, finding, NULL);
    buffer_add_byte(out, '\n');
    return false;
}

static bool read_modes(struct arena *arena, char **paths, struct sim_hashes *modes, struct failure *failure)
{
    struct text contents[2];
    for (size_t i = 0; i < 2; i++) {
        if (!pylines_read_text(arena, paths[i], &contents[i], failure)) {
            return false;
        }
    }
    return sim_hashes_parse(arena, contents[0], &modes[0], failure) && sim_hashes_parse(arena, contents[1], &modes[1], failure);
}

static int report_unreadable(struct arena *arena, const struct failure *failure)
{
    struct buffer line;
    buffer_start(&line, arena);
    buffer_add_string(&line, "sim_merge: ");
    buffer_add_text(&line, failure->message);
    buffer_add_byte(&line, '\n');
    native_text_print_error(arena, buffer_text(&line));
    return COMPARE_UNREADABLE;
}

int sim_compare_run(struct arena *arena, struct arguments arguments)
{
    if (arguments.count != 2) {
        fputs("usage: sim_merge.py compare RELEASE_HASHES SAN_HASHES\n", stderr);
        return COMPARE_UNREADABLE;
    }
    struct sim_hashes modes[2] = {{NULL, 0, 0}, {NULL, 0, 0}};
    struct failure failure;
    failure_clear(&failure);
    if (!read_modes(arena, arguments.items, modes, &failure)) {
        return report_unreadable(arena, &failure);
    }
    struct buffer out;
    buffer_start(&out, arena);
    bool same = true;
    for (int index = 0; index < IDENTITY_SEEDS; index++) {
        same = compare_seed(&out, modes, index) && same;
    }
    fwrite(buffer_text(&out).bytes, 1, out.length, stdout);
    return same ? COMPARE_SAME : COMPARE_DIFFERENT;
}
