#include "selection.h"

#include "file_io.h"
#include "pyrepr.h"
#include "sha256.h"
#include "verdict.h"

#include <string.h>

struct implied {
    const char *gates;
    const char *causes;
};

static const char foundation[] = "clone,assemble,toolchain,buckfiles";
static const struct implied implications[] = {
    {"build,tests-release,tests-san", "build,tests-release,tests-san,structure,mode-divergence,applicability,catalog,tests-msan,tests-tsan,tests-stub,fuzz,sim,"
                                      "oracle,perf,mutants,witness-tests,mutants-witness"},
    {"mutants", "witness-tests,mutants-witness"},
    {"structure,applicability", "applicability,fuzz,sim,mutants,mutants-witness"},
};

struct chosen_gates {
    struct arena *arena;
    struct text_set set;
};

static struct text_list words_of(struct arena *arena, struct text words)
{
    struct text_list list = {arena_allocate(arena, (words.length + 1) * sizeof *list.items), 0};
    size_t start = 0;
    for (size_t i = 0; i <= words.length; i++) {
        if (i == words.length || words.bytes[i] == ',') {
            list.items[list.count++] = (struct text){words.bytes + start, i - start};
            start = i + 1;
        }
    }
    return list;
}

static struct text_set set_of(struct arena *arena, const char *words)
{
    struct text_list list = words_of(arena, text_of(words));
    struct text_set set;
    text_set_build(arena, list.items, list.count, &set);
    return set;
}

static void add(struct chosen_gates *chosen, const char *words)
{
    struct text_set more = set_of(chosen->arena, words);
    chosen->set = text_set_join(chosen->arena, &chosen->set, &more);
}

static void add_implied(struct chosen_gates *chosen)
{
    add(chosen, foundation);
    for (size_t i = 0; i < sizeof implications / sizeof implications[0]; i++) {
        struct text_set causes = set_of(chosen->arena, implications[i].causes);
        if (text_set_meet(chosen->arena, &chosen->set, &causes).count > 0) {
            add(chosen, implications[i].gates);
        }
    }
}

static bool check_given(const struct grade *grade, const struct text_list *given, const struct gate_order *order, struct text_set *set)
{
    struct arena *arena = grade->grading->arena;
    struct text_set every;
    text_set_build(arena, order->items, order->count, &every);
    text_set_build(arena, given->items, given->count, set);
    struct text_set unknown = text_set_minus(arena, set, &every);
    if (unknown.count == 0 && set->count == given->count) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "--only: want distinct known gate ids, got ");
    buffer_add_string(&message, grade->grading->options.only);
    return failure_raise(grade->grading->failure, "InternalError", buffer_text(&message));
}

static bool write_order(struct grade *grade, const struct gate_order *order)
{
    struct grading *grading = grade->grading;
    struct buffer text;
    buffer_start(&text, grading->arena);
    for (size_t i = 0; i < order->count; i++) {
        if (text_set_has(&grade->selected, order->items[i])) {
            buffer_add_text(&text, order->items[i]);
            buffer_add_byte(&text, '\n');
        }
    }
    grading->order = buffer_text(&text);
    json_set_literal(grading->arena, grading->hashes, "order_sha256", json_string(grading->arena, sha256_text(grading->arena, grading->order)));
    return file_write_atomic(grading->arena, grading->sources.order_file, grading->order, grading->failure);
}

bool selection_make(struct grade *grade)
{
    struct grading *grading = grade->grading;
    struct pyaccess access = {grading->arena, grading->failure};
    struct gate_order order;
    if (grading->options.only == NULL) {
        return true;
    }
    if (grading->options.sign_key != NULL) {
        return grading_refuse(grading, "--only grades are never signed: --sign-key is refused", text_of(""));
    }
    struct text_list given = words_of(grading->arena, text_of(grading->options.only));
    struct chosen_gates chosen = {grading->arena, {NULL, 0}};
    if (!verdict_parse_order(access, grading->order, &order) || !check_given(grade, &given, &order, &chosen.set)) {
        return false;
    }
    add_implied(&chosen);
    grade->selected = chosen.set;
    return write_order(grade, &order);
}
