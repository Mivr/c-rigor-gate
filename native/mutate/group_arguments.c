#include "group_arguments.h"

#include "native_text.h"
#include "option_integer.h"
#include "pyrepr.h"
#include "text_set.h"
#include "tool_error.h"

#include <string.h>

struct reading {
    struct work work;
    struct arguments arguments;
    size_t next;
    const char *stop;
    struct group_arguments *group;
};

static bool take_word(struct reading *reading, const char **word)
{
    if (reading->next >= reading->arguments.count) {
        return false;
    }
    *word = reading->arguments.items[reading->next++];
    return true;
}

static bool take_count(struct reading *reading, size_t least, size_t *count)
{
    const char *word = NULL;
    if (!take_word(reading, &word)) {
        return false;
    }
    const struct json_value *number = option_integer(reading->work.arena, native_text_decode(reading->work.arena, word));
    if (number == NULL || number->digits.length > 0 || number->integer < (long long)least) {
        return false;
    }
    *count = (size_t)number->integer;
    return true;
}

static bool take_objects(struct reading *reading, size_t count, struct object_list *objects)
{
    if (count > reading->arguments.count - reading->next) {
        return false;
    }
    *objects = (struct object_list){reading->arguments.items + reading->next, count};
    reading->next += count;
    return true;
}

static bool take_test(struct reading *reading)
{
    struct group_test *test = list_add(reading->work.arena, &reading->group->tests, sizeof *test);
    size_t count = 0;
    return take_word(reading, &test->name) && take_count(reading, 0, &count) && take_objects(reading, count, &test->objects);
}

static bool take_item(struct reading *reading)
{
    struct group_item *item = list_add(reading->work.arena, &reading->group->items, sizeof *item);
    size_t count = 0;
    return take_count(reading, 1, &count) && take_word(reading, &item->out) && take_objects(reading, count, &item->objects);
}

static struct group_item *last_item(const struct reading *reading)
{
    struct group_item *items = reading->group->items.items;
    return reading->group->items.count == 0 ? NULL : &items[reading->group->items.count - 1];
}

static bool take_swap(struct reading *reading, struct group_item *item)
{
    struct object_swap *swap = list_add(reading->work.arena, &item->swaps, sizeof *swap);
    return take_word(reading, &swap->original) && take_word(reading, &swap->replacement);
}

static bool take_item_flag(struct reading *reading, const char *flag, struct group_item *item, bool *known)
{
    if (item != NULL && strcmp(flag, "--swap") == 0) {
        *known = true;
        return take_swap(reading, item);
    }
    *known = strcmp(flag, "--prior") == 0 && item != NULL && item->prior == NULL;
    return *known && take_word(reading, &item->prior);
}

static bool take_flag(struct reading *reading, const char *flag, bool *known)
{
    struct group_item *item = last_item(reading);
    size_t count = 0;
    *known = true;
    if (strcmp(flag, "--stop-on") == 0) {
        return take_word(reading, &reading->stop);
    }
    if (strcmp(flag, "--test") == 0) {
        return take_test(reading);
    }
    if (strcmp(flag, "--item") == 0) {
        return take_item(reading);
    }
    if (strcmp(flag, "--baseline") == 0 && reading->group->baseline.count == 0) {
        return take_count(reading, 1, &count) && take_objects(reading, count, &reading->group->baseline);
    }
    return take_item_flag(reading, flag, item, known);
}

static bool refuse_flag(struct work work, const char *flag, bool known)
{
    struct text name = native_text_decode(work.arena, flag);
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, known ? "tool.py: bad " : "tool.py: unexpected argument ");
    if (known) {
        buffer_add_text(&message, name);
        buffer_add_string(&message, " arguments");
    } else {
        pyrepr_text(&message, name);
    }
    return tool_exit(work, &message);
}

static bool has_distinct_tests(struct arena *arena, const struct list *tests)
{
    const struct group_test *items = tests->items;
    struct text *names = arena_allocate(arena, (tests->count + 1) * sizeof *names);
    for (size_t i = 0; i < tests->count; i++) {
        names[i] = text_of(items[i].name);
    }
    struct text_set distinct;
    return tests->count > 0 && text_set_build(arena, names, tests->count, &distinct);
}

bool group_arguments_parse(struct work work, struct arguments arguments, struct group_arguments *group)
{
    struct reading reading = {work, arguments, 0, "assert", group};
    const char *flag = NULL;
    while (take_word(&reading, &flag)) {
        bool known = false;
        if (!take_flag(&reading, flag, &known)) {
            return refuse_flag(work, flag, known);
        }
    }
    group->stops = strcmp(reading.stop, "assert") == 0;
    bool valid_stop = group->stops || strcmp(reading.stop, "never") == 0;
    if (!valid_stop || !has_distinct_tests(work.arena, &group->tests)) {
        return tool_exit_literal(work, "tool.py: --stop-on assert|never and distinct --test names are needed");
    }
    return true;
}
