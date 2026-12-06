#include "linkrun_batch.h"

#include "group_arguments.h"
#include "item_work.h"
#include "json_files.h"
#include "kill.h"
#include "native_text.h"
#include "pytext.h"
#include "test_run.h"
#include "tool_error.h"

static const char object_slot[] = "@MUTANT_OBJECTS@";
static const char test_slot[] = "@TEST_OBJECTS@";

struct batch {
    struct work work;
    const struct list *command;
    struct group_arguments group;
    double *limits;
};

static bool check_slot(const struct batch *batch, const char *slot)
{
    size_t count = 0;
    for (size_t i = 0; i < batch->command->count; i++) {
        count += text_is(list_text(batch->command, i), slot) ? 1 : 0;
    }
    if (count == 1) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, batch->work.arena);
    buffer_add_string(&message, "tool.py: the link command must contain ");
    buffer_add_string(&message, slot);
    buffer_add_string(&message, " exactly once");
    return tool_exit(batch->work, &message);
}

static void add_objects(struct arena *arena, struct list *words, const struct object_list *objects)
{
    for (size_t i = 0; i < objects->count; i++) {
        list_add_text(arena, words, text_of(objects->objects[i]));
    }
}

static const char *swapped(const struct group_item *item, const char *object)
{
    const struct object_swap *swaps = item->swaps.items;
    for (size_t i = 0; i < item->swaps.count; i++) {
        if (text_is(text_of(object), swaps[i].original)) {
            return swaps[i].replacement;
        }
    }
    return object;
}

static void add_test_objects(struct arena *arena, struct list *words, const struct object_list *objects, const struct group_item *item)
{
    for (size_t i = 0; i < objects->count; i++) {
        list_add_text(arena, words, text_of(swapped(item, objects->objects[i])));
    }
}

static struct list fill_slots(struct arena *arena, const struct list *command, const struct group_test *test, const struct group_item *item)
{
    struct list words = {NULL, 0, 0};
    for (size_t i = 0; i < command->count; i++) {
        struct text word = list_text(command, i);
        if (text_is(word, test_slot)) {
            add_test_objects(arena, &words, &test->objects, item);
        } else if (text_is(word, object_slot)) {
            add_objects(arena, &words, &item->objects);
        } else {
            list_add_text(arena, &words, word);
        }
    }
    return words;
}

static bool link_and_run(const struct batch *batch, const struct group_test *test, const struct group_item *item, struct test_run *run)
{
    struct arena scratch;
    struct work work = item_work_open(batch->work, &scratch);
    struct list words = fill_slots(work.arena, batch->command, test, item);
    run->command = &words;
    run->kept = batch->work.arena;
    bool done = test_run(work, run);
    run->command = NULL;
    item_work_close(batch->work, &scratch);
    return done;
}

static bool find_limit(const struct batch *batch, const struct group_test *test, double *limit)
{
    if (*limit > 0) {
        return true;
    }
    *limit = test_run_longest;
    if (batch->group.baseline.count == 0) {
        return true;
    }
    struct test_run run = {.limit = test_run_longest};
    struct group_item baseline = {.objects = batch->group.baseline};
    if (!link_and_run(batch, test, &baseline, &run)) {
        return false;
    }
    *limit = test_run_adaptive_limit(run.wall, run.timed_out);
    return true;
}

static struct json_value *skipped_run(struct arena *arena, struct json_value *killer)
{
    struct json_value *record = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, record, "killed_by", killer);
    return record;
}

static bool run_test(const struct batch *batch, const struct group_item *item, size_t number, struct json_value **record)
{
    const struct group_test *tests = batch->group.tests.items;
    if (!find_limit(batch, &tests[number], &batch->limits[number])) {
        return false;
    }
    struct test_run run = {.limit = batch->limits[number]};
    bool done = link_and_run(batch, &tests[number], item, &run);
    *record = done ? test_run_record(&run) : NULL;
    return done;
}

struct item_runs {
    const struct group_item *item;
    struct json_value *killer;
    struct json_value *runs;
};

static bool judge_test(const struct batch *batch, size_t number, struct item_runs *item)
{
    struct arena *arena = batch->work.arena;
    const struct group_test *tests = batch->group.tests.items;
    struct text name = native_text_decode(arena, tests[number].name);
    struct json_value *record = NULL;
    bool kills = false;
    if (item->killer != NULL && item->killer->kind != JSON_NULL) {
        json_put(arena, item->runs, name, skipped_run(arena, item->killer));
        return true;
    }
    if (!run_test(batch, item->item, number, &record) || (batch->group.stops && !kill_is_final(batch->work, record, &kills))) {
        return false;
    }
    item->killer = kills ? json_string(arena, name) : item->killer;
    json_put(arena, item->runs, name, record);
    return true;
}

static bool run_item(const struct batch *batch, const struct group_item *item)
{
    struct arena *arena = batch->work.arena;
    struct item_runs runs = {.item = item, .runs = json_new(arena, JSON_OBJECT)};
    if (item->prior != NULL && batch->group.stops && !kill_of_prior(batch->work, item->prior, &runs.killer)) {
        return false;
    }
    for (size_t i = 0; i < batch->group.tests.count; i++) {
        if (!judge_test(batch, i, &runs)) {
            return false;
        }
    }
    struct json_value *group = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, group, "runs", runs.runs);
    return json_file_write(batch->work, item->out, group);
}

static bool run_own_item(const struct batch *batch, const struct group_item *item)
{
    struct arena arena;
    struct batch own = *batch;
    own.work = item_work_open(batch->work, &arena);
    bool done = run_item(&own, item);
    item_work_close(batch->work, &arena);
    return done;
}

bool linkrun_batch(struct work work, struct arguments arguments, const struct list *command)
{
    struct batch batch = {.work = work, .command = command};
    if (!group_arguments_parse(work, arguments, &batch.group) || !check_slot(&batch, object_slot) || !check_slot(&batch, test_slot)) {
        return false;
    }
    batch.limits = arena_allocate(work.arena, (batch.group.tests.count + 1) * sizeof *batch.limits);
    for (size_t i = 0; i < batch.group.tests.count; i++) {
        batch.limits[i] = 0;
    }
    const struct group_item *items = batch.group.items.items;
    for (size_t i = 0; i < batch.group.items.count; i++) {
        if (!run_own_item(&batch, &items[i])) {
            return false;
        }
    }
    return true;
}
