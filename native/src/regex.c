#include "regex_node.h"

#include "buffer.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <stdint.h>
#include <string.h>

struct regex_step {
    const struct regex_node *node;
    size_t count;
    size_t start;
    const struct regex_step *next;
};

struct regex_run {
    struct text input;
    bool whole;
    size_t *starts;
    size_t *ends;
    size_t end;
    struct buffer *collect;
    struct arena scratch;
};

struct repeat_frame {
    size_t position;
    size_t count;
    size_t start;
    const size_t *ends;
    size_t end_count;
    size_t next;
    bool expanded;
    bool tried;
};

bool regex_is_word(unsigned long code_point)
{
    if (code_point < 128) {
        bool letter = (code_point | 32) >= 'a' && (code_point | 32) <= 'z';
        return letter || code_point == '_' || (code_point >= '0' && code_point <= '9');
    }
    return code_point == '_' || unicode_is_alnum(code_point);
}

static bool in_categories(unsigned categories, unsigned long code_point)
{
    bool word = (categories & REGEX_WORD) != 0 && regex_is_word(code_point);
    bool space = (categories & REGEX_SPACE) != 0 && unicode_is_space(code_point);
    return word || space || ((categories & REGEX_DIGIT) != 0 && unicode_is_decimal(code_point));
}

bool regex_class_has(const struct regex_node *node, unsigned long code_point)
{
    if (in_categories(node->categories, code_point)) {
        return !node->negated;
    }
    for (size_t i = 0; i < node->range_count; i++) {
        if (code_point >= node->ranges[i].low && code_point <= node->ranges[i].high) {
            return !node->negated;
        }
    }
    return node->negated;
}

static bool in_first(const struct regex_first *first, unsigned long code_point)
{
    return (first->bits[code_point / 8] & (1u << (code_point % 8))) != 0;
}

static unsigned long code_point_at(struct text input, size_t position, size_t *length)
{
    unsigned char byte = (unsigned char)input.bytes[position];
    *length = 1;
    if (byte < 128) {
        return byte;
    }
    unsigned char next = position + 1 < input.length ? (unsigned char)input.bytes[position + 1] : 0;
    if ((byte & 0xFE) == 0xC2 && (next & 0xC0) == 0x80) {
        *length = 2;
        return ((byte & 3UL) << 6) | (next & 63UL);
    }
    return utf8_decode(input, position, length);
}

static bool starts_with_one(const struct regex_first *first, unsigned long code_point)
{
    return code_point < 256 ? in_first(first, code_point) : first->other;
}

static bool may_start(const struct regex_first *first, struct text input, size_t position)
{
    if (first == NULL) {
        return true;
    }
    if (position >= input.length) {
        return false;
    }
    size_t length = 1;
    return starts_with_one(first, code_point_at(input, position, &length));
}

static bool class_at(struct regex_run *run, const struct regex_node *node, size_t position, size_t *length)
{
    if (position >= run->input.length) {
        return false;
    }
    unsigned long code_point = code_point_at(run->input, position, length);
    return code_point < 256 ? in_first(node->first, code_point) : regex_class_has(node, code_point);
}

static bool run_step(struct regex_run *run, const struct regex_step *step, size_t position);

static bool run_next(struct regex_run *run, const struct regex_step *step, size_t position)
{
    if (step == NULL && run->collect != NULL) {
        buffer_add(run->collect, (const char *)&position, sizeof position);
        return false;
    }
    if (step == NULL) {
        run->end = position;
        return !run->whole || position == run->input.length;
    }
    return run_step(run, step, position);
}

static bool at_end(struct regex_run *run, size_t position)
{
    size_t length = run->input.length;
    return position == length || (position + 1 == length && run->input.bytes[position] == '\n');
}

static bool run_sequence(struct regex_run *run, const struct regex_step *step, size_t position)
{
    if (step->count == step->node->child_count) {
        return run_next(run, step->next, position);
    }
    struct regex_step rest = {step->node, step->count + 1, position, step->next};
    struct regex_step child = {step->node->children[step->count], 0, position, &rest};
    return run_step(run, &child, position);
}

static bool run_choice(struct regex_run *run, const struct regex_step *step, size_t position)
{
    for (size_t i = 0; i < step->node->child_count; i++) {
        struct regex_step child = {step->node->children[i], 0, position, step->next};
        if (may_start(child.node->first, run->input, position) && run_step(run, &child, position)) {
            return true;
        }
    }
    return false;
}

static bool can_repeat(const struct regex_step *step, size_t position, bool *enough)
{
    bool empty = step->count > 0 && position == step->start;
    *enough = step->count >= step->node->minimum || empty;
    return step->count < step->node->maximum && !empty;
}

static bool run_repeat(struct regex_run *run, const struct regex_step *step, size_t position)
{
    const struct regex_node *node = step->node;
    bool enough = false;
    bool more = can_repeat(step, position, &enough);
    struct regex_step again = {node, step->count + 1, position, step->next};
    struct regex_step child = {node->children[0], 0, position, &again};
    if (node->lazy) {
        return (enough && run_next(run, step->next, position)) || (more && run_step(run, &child, position));
    }
    return (more && run_step(run, &child, position)) || (enough && run_next(run, step->next, position));
}

static size_t step_back(struct text input, size_t position, size_t floor)
{
    position--;
    while (position > floor && ((unsigned char)input.bytes[position] & 0xC0) == 0x80) {
        position--;
    }
    return position;
}

static bool run_greedy_class(struct regex_run *run, const struct regex_step *step, size_t position)
{
    const struct regex_node *node = step->node;
    size_t end = position;
    size_t count = 0;
    size_t length = 1;
    while (count < node->maximum && class_at(run, node->children[0], end, &length)) {
        end += length;
        count++;
    }
    for (;;) {
        if (count >= node->minimum && may_start(node->after, run->input, end) && run_next(run, step->next, end)) {
            return true;
        }
        if (count <= node->minimum) {
            return false;
        }
        end = step_back(run->input, end, position);
        count--;
    }
}

static bool run_lazy_class(struct regex_run *run, const struct regex_step *step, size_t position)
{
    const struct regex_node *node = step->node;
    size_t count = 0;
    size_t length = 1;
    for (;;) {
        if (count >= node->minimum && may_start(node->after, run->input, position) && run_next(run, step->next, position)) {
            return true;
        }
        if (count >= node->maximum || !class_at(run, node->children[0], position, &length)) {
            return false;
        }
        position += length;
        count++;
    }
}

static void collect_ends(struct regex_run *run, const struct regex_node *node, struct repeat_frame *frame)
{
    struct buffer *saved = run->collect;
    struct buffer ends;
    buffer_start(&ends, &run->scratch);
    run->collect = &ends;
    struct regex_step child = {node->children[0], 0, frame->position, NULL};
    run_step(run, &child, frame->position);
    run->collect = saved;
    frame->ends = (const size_t *)(const void *)ends.bytes;
    frame->end_count = ends.length / sizeof(size_t);
    frame->expanded = true;
}

static void push_frame(struct buffer *frames, size_t position, size_t count, size_t start)
{
    struct repeat_frame frame = {position, count, start, NULL, 0, 0, false, false};
    buffer_add(frames, (const char *)&frame, sizeof frame);
}

static bool frame_iterates(struct regex_run *run, const struct regex_node *node, struct buffer *frames, struct repeat_frame *top)
{
    bool empty = top->count > 0 && top->position == top->start;
    if (top->count >= node->maximum || empty) {
        return false;
    }
    if (!top->expanded) {
        collect_ends(run, node, top);
    }
    if (top->next >= top->end_count) {
        return false;
    }
    size_t end = top->ends[top->next++];
    push_frame(frames, end, top->count + 1, top->position);
    return true;
}

static bool frame_enough(const struct regex_node *node, const struct repeat_frame *top)
{
    return top->count >= node->minimum || (top->count > 0 && top->position == top->start);
}

static int frame_step(struct regex_run *run, const struct regex_step *step, struct buffer *frames)
{
    const struct regex_node *node = step->node;
    struct repeat_frame *top = (struct repeat_frame *)(void *)(frames->bytes + frames->length) - 1;
    bool enough = frame_enough(node, top);
    if (node->lazy && !top->tried) {
        top->tried = true;
        return enough && run_next(run, step->next, top->position) ? 1 : 0;
    }
    if (frame_iterates(run, node, frames, top)) {
        return 0;
    }
    bool found = !node->lazy && enough && run_next(run, step->next, top->position);
    frames->length -= sizeof *top;
    return found ? 1 : 0;
}

static bool run_group_repeat(struct regex_run *run, const struct regex_step *step, size_t position)
{
    struct buffer frames;
    buffer_start(&frames, &run->scratch);
    push_frame(&frames, position, 0, position);
    while (frames.length > 0) {
        if (frame_step(run, step, &frames) == 1) {
            return true;
        }
    }
    return false;
}

static bool run_repetition(struct regex_run *run, const struct regex_step *step, size_t position)
{
    if (step->node->children[0]->kind != REGEX_CLASS) {
        return step->node->maximum <= 1 ? run_repeat(run, step, position) : run_group_repeat(run, step, position);
    }
    return step->node->lazy ? run_lazy_class(run, step, position) : run_greedy_class(run, step, position);
}

static bool word_before(const struct regex_run *run, size_t position)
{
    if (position == 0) {
        return false;
    }
    size_t length = 1;
    size_t back = step_back(run->input, position, 0);
    return regex_is_word(utf8_decode(run->input, back, &length));
}

static bool word_at(const struct regex_run *run, size_t position)
{
    size_t length = 1;
    return position < run->input.length && regex_is_word(utf8_decode(run->input, position, &length));
}

static bool run_assertion(struct regex_run *run, const struct regex_step *step, size_t position)
{
    const struct regex_node *node = step->node;
    bool holds = node->kind == REGEX_END ? at_end(run, position) : position == 0;
    if (node->kind == REGEX_BOUNDARY) {
        holds = run->input.length > 0 && (word_before(run, position) != word_at(run, position)) != node->negated;
    } else if (node->kind == REGEX_BEHIND) {
        size_t length = 1;
        size_t back = position == 0 ? 0 : step_back(run->input, position, 0);
        holds = position == 0 || !regex_class_has(node->children[0], utf8_decode(run->input, back, &length));
    }
    return holds && run_next(run, step->next, position);
}

static bool close_group(struct regex_run *run, const struct regex_step *step, size_t position)
{
    size_t group = step->node->group;
    size_t old_start = run->starts[group];
    size_t old_end = run->ends[group];
    run->starts[group] = step->start;
    run->ends[group] = position;
    if (run_next(run, step->next, position)) {
        return true;
    }
    run->starts[group] = old_start;
    run->ends[group] = old_end;
    return false;
}

static bool run_group(struct regex_run *run, const struct regex_step *step, size_t position)
{
    if (step->count == 1) {
        return close_group(run, step, position);
    }
    struct regex_step close = {step->node, 1, position, step->next};
    struct regex_step child = {step->node->children[0], 0, position, &close};
    return run_step(run, &child, position);
}

static bool run_step(struct regex_run *run, const struct regex_step *step, size_t position)
{
    size_t length = 1;
    switch (step->node->kind) {
    case REGEX_CLASS:
        return class_at(run, step->node, position, &length) && run_next(run, step->next, position + length);
    case REGEX_SEQUENCE:
        return run_sequence(run, step, position);
    case REGEX_CHOICE:
        return run_choice(run, step, position);
    case REGEX_GROUP:
        return run_group(run, step, position);
    case REGEX_REPEAT:
        return run_repetition(run, step, position);
    default:
        return run_assertion(run, step, position);
    }
}

static bool run_from(struct regex_run *run, const struct regex *regex, size_t position)
{
    for (size_t i = 0; i < regex->group_count; i++) {
        run->starts[i] = SIZE_MAX;
        run->ends[i] = SIZE_MAX;
    }
    struct regex_step step = {regex->root, 0, position, NULL};
    return run_step(run, &step, position);
}

static bool run_from_start(const struct regex *regex, struct text input, bool whole)
{
    size_t starts[16];
    size_t ends[16];
    struct regex_run run = {input, whole, starts, ends, 0, NULL, {NULL, false}};
    arena_open(&run.scratch);
    bool matched = regex->group_count <= 16 && run_from(&run, regex, 0);
    arena_close(&run.scratch);
    return matched;
}

bool regex_fullmatch(const struct regex *regex, struct text input)
{
    return run_from_start(regex, input, true);
}

bool regex_match(const struct regex *regex, struct text input)
{
    return run_from_start(regex, input, false);
}

bool regex_matches(struct arena *arena, const char *pattern, struct text input)
{
    struct regex regex;
    return regex_compile(arena, pattern, &regex) && regex_fullmatch(&regex, input);
}

static size_t after_failed_start(struct regex_run *run, const struct regex_node *root, size_t position)
{
    const struct regex_node *head = root->kind == REGEX_SEQUENCE && root->child_count > 0 ? root->children[0] : root;
    bool unbounded = head->kind == REGEX_REPEAT && head->minimum <= 1 && head->maximum == SIZE_MAX;
    size_t length = 1;
    size_t end = position;
    while (unbounded && head->children[0]->kind == REGEX_CLASS && class_at(run, head->children[0], end, &length)) {
        end += length;
    }
    if (end > position) {
        return end;
    }
    code_point_at(run->input, position, &length);
    return position + length;
}

static size_t next_start(const struct regex_first *first, struct text input, size_t position)
{
    size_t length = 1;
    while (first != NULL && position < input.length && !starts_with_one(first, code_point_at(input, position, &length))) {
        position += length;
    }
    return position;
}

static bool search_from(struct regex_run *run, const struct regex *regex, struct regex_found *found)
{
    for (size_t position = found->end; position <= run->input.length; position = after_failed_start(run, regex->root, position)) {
        position = next_start(regex->first, run->input, position);
        if (may_start(regex->first, run->input, position) && run_from(run, regex, position)) {
            *found = (struct regex_found){run->input, position, run->end, run->starts, run->ends};
            return true;
        }
        if (position == run->input.length) {
            return false;
        }
    }
    return false;
}

bool regex_search(struct arena *arena, const struct regex *regex, struct text input, struct regex_found *found)
{
    size_t slots = regex->group_count + 1;
    bool given = found->starts != NULL && slots <= 16;
    size_t *starts = given ? found->starts : arena_allocate(arena, slots * sizeof(size_t));
    size_t *ends = given ? found->ends : arena_allocate(arena, slots * sizeof(size_t));
    struct regex_run run = {input, false, starts, ends, 0, NULL, {NULL, false}};
    arena_open(&run.scratch);
    bool matched = search_from(&run, regex, found);
    arena_close(&run.scratch);
    return matched;
}

void regex_pass_empty_match(struct regex_found *found)
{
    size_t length = 1;
    if (found->end == found->start && found->end < found->input.length) {
        utf8_decode(found->input, found->end, &length);
    }
    found->end += found->end == found->start ? length : 0;
}

bool regex_group(const struct regex *regex, const struct regex_found *found, const char *name, struct text *value)
{
    for (size_t i = 0; i < regex->group_count; i++) {
        const char *group_name = regex->group_names[i];
        if (group_name != NULL && strcmp(group_name, name) == 0 && found->starts[i] != SIZE_MAX) {
            *value = (struct text){found->input.bytes + found->starts[i], found->ends[i] - found->starts[i]};
            return true;
        }
    }
    return false;
}
