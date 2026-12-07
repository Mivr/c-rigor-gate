#include "oracle.h"

#include "buffer.h"

#include <string.h>

struct step_lines {
    struct text *items;
    size_t count;
};

struct step_pair {
    const struct oracle_trace *rust;
    size_t index;
    const struct oracle_step *left;
    const struct oracle_step *right;
};

static struct json_value *trace_finding(struct oracle_run *run, const char *rule, const struct oracle_trace *rust, size_t step)
{
    struct arena *arena = run->context->arena;
    struct json_value *finding = judge_finding(run->context, rule, SEVERITY_ERROR);
    json_put_literal(arena, finding, "trace", json_string(arena, rust->ident));
    json_put_literal(arena, finding, "step", json_integer(arena, (long long)step));
    return finding;
}

static void divergence(struct oracle_run *run, struct json_value *finding, struct oracle_difference place, const char *what)
{
    struct arena *arena = run->context->arena;
    json_put_literal(arena, finding, "line", json_integer(arena, (long long)place.line));
    json_put_literal(arena, finding, "byte", json_integer(arena, (long long)place.byte));
    json_put_literal(arena, finding, "what", json_literal(arena, what));
}

static size_t common_prefix(struct text left, struct text right)
{
    size_t size = 0;
    while (size < left.length && size < right.length && left.bytes[size] == right.bytes[size]) {
        size++;
    }
    return size;
}

static bool lines_differ(const struct step_lines *left, const struct step_lines *right, struct oracle_difference *place)
{
    size_t shorter = left->count < right->count ? left->count : right->count;
    for (size_t i = 0; i < shorter; i++) {
        if (!text_equal(left->items[i], right->items[i])) {
            *place = (struct oracle_difference){i + 1, common_prefix(left->items[i], right->items[i])};
            return true;
        }
    }
    *place = (struct oracle_difference){shorter + 1, 0};
    return left->count != right->count;
}

static bool view_line(const struct oracle_run *run, struct pyaccess access, const struct oracle_step *step, struct text *line)
{
    struct text state;
    if (!oracle_normalise(&run->table, access, step->state, &state)) {
        return false;
    }
    if (state.bytes == step->state.bytes) {
        *line = step->view;
        return true;
    }
    struct buffer view;
    buffer_start(&view, access.arena);
    buffer_add(&view, step->view.bytes, (size_t)(step->state.bytes - step->view.bytes));
    buffer_add_text(&view, state);
    buffer_add_byte(&view, '}');
    *line = buffer_text(&view);
    return true;
}

static bool step_lines(const struct oracle_run *run, struct pyaccess access, const struct oracle_step *step, struct step_lines *lines)
{
    lines->items = arena_allocate(access.arena, (step->effect_count + 2) * sizeof *lines->items);
    lines->items[0] = step->input;
    lines->count = 1;
    for (size_t i = 0; i < step->effect_count; i++) {
        if (run->table.dropped_ports[step->effects[i].port]) {
            continue;
        }
        if (!oracle_normalise(&run->table, access, step->effects[i].text, &lines->items[lines->count++])) {
            return false;
        }
    }
    return view_line(run, access, step, &lines->items[lines->count++]);
}

static const char *what_differs(const struct step_lines *left, const struct step_lines *right, size_t line)
{
    const struct step_lines *own = line <= left->count ? left : right;
    struct text text = own->items[line - 1];
    if (text_starts_with(text, text_of("{\"k\":\"in\""))) {
        return "in";
    }
    return text_starts_with(text, text_of("{\"k\":\"fx\"")) ? "fx" : "vw";
}

static bool compare_lines(struct oracle_run *run, struct arena *scratch, const struct step_pair *pair, bool *same)
{
    struct step_lines left;
    struct step_lines right;
    struct failure inner;
    struct pyaccess access = {scratch, &inner};
    struct oracle_difference place;
    failure_clear(&inner);
    if (!step_lines(run, access, pair->left, &left) || !step_lines(run, access, pair->right, &right)) {
        struct arena *arena = run->context->arena;
        struct text message = {arena_copy(arena, inner.message.bytes, inner.message.length), inner.message.length};
        return failure_raise(run->context->failure, inner.kind, message);
    }
    *same = !lines_differ(&left, &right, &place);
    if (!*same) {
        const char *what = what_differs(&left, &right, place.line);
        place.line += pair->left->line - 1;
        divergence(run, trace_finding(run, "oracle-divergence", pair->rust, pair->index), place, what);
    }
    return true;
}

static bool compare_step(struct oracle_run *run, struct arena *scratch, const struct step_pair *pair, bool *same)
{
    if (pair->right->state.length == 0) {
        *same = false;
        trace_finding(run, "oracle-no-settle", pair->rust, pair->index);
        return true;
    }
    bool compared = compare_lines(run, scratch, pair, same);
    arena_clear(scratch);
    return compared;
}

static void steps_differ(struct oracle_run *run, const struct oracle_trace *rust, size_t step, size_t line)
{
    divergence(run, trace_finding(run, "oracle-divergence", rust, step), (struct oracle_difference){line, 0}, "steps");
}

static bool compare_steps(struct oracle_run *run, struct arena *scratch, const struct oracle_trace *rust, const struct oracle_trace *replay)
{
    bool same = true;
    for (size_t i = 0; same && i < rust->step_count; i++) {
        struct step_pair pair = {rust, i, &rust->steps[i], NULL};
        if (i >= replay->step_count) {
            steps_differ(run, rust, i, rust->steps[i].line);
            return true;
        }
        pair.right = &replay->steps[i];
        if (!compare_step(run, scratch, &pair, &same)) {
            return false;
        }
    }
    if (same && replay->step_count > rust->step_count) {
        steps_differ(run, rust, rust->step_count, rust->lines + 1);
    }
    return true;
}

bool oracle_compare(struct oracle_run *run, const struct oracle_trace *rust, const struct oracle_trace *replay)
{
    if (text_equal(rust->cfg, replay->cfg)) {
        struct arena scratch;
        arena_open(&scratch);
        bool compared = compare_steps(run, &scratch, rust, replay);
        arena_close(&scratch);
        return compared;
    }
    struct oracle_difference place = {1, common_prefix(rust->cfg, replay->cfg)};
    divergence(run, trace_finding(run, "oracle-divergence", rust, 0), place, "cfg");
    return true;
}
