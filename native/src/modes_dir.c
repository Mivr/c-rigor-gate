#include "modes_dir.h"

#include "buffer.h"
#include "directory.h"
#include "file_io.h"
#include "modes_calls.h"
#include "pycheck.h"
#include "pyrepr.h"

#include <stdlib.h>
#include <string.h>

static const char calls_suffix[] = ".calls.json";

struct facts_entry {
    struct text stem;
    struct facts facts;
};

struct dir_loader {
    struct facts_reader reader;
    const char *directory;
    struct facts_entry *entries;
    struct text *sorted_labels;
    size_t entry_count;
    struct text *calls;
    size_t calls_count;
};

int mode_item_compare(const struct mode_item *left, const struct mode_item *right)
{
    int order = strcmp(left->kind, right->kind);
    if (order == 0) {
        order = text_compare(left->item, right->item);
    }
    if (order == 0) {
        order = text_compare(left->file, right->file);
    }
    return order != 0 ? order : json_integer_compare(left->line, right->line);
}

static int compare_items(const void *left, const void *right)
{
    return mode_item_compare(left, right);
}

static void mode_items_settle(struct mode_items *items)
{
    size_t kept = 0;
    if (items->count > 1) {
        qsort(items->items, items->count, sizeof *items->items, compare_items);
    }
    for (size_t i = 0; i < items->count; i++) {
        if (kept == 0 || mode_item_compare(&items->items[kept - 1], &items->items[i]) != 0) {
            items->items[kept++] = items->items[i];
        }
    }
    items->count = kept;
}

static bool fail_message(struct dir_loader *loader, const char *before, const char *path, const char *after)
{
    struct buffer message;
    buffer_start(&message, loader->reader.arena);
    buffer_add_string(&message, before);
    buffer_add_string(&message, path);
    buffer_add_string(&message, after);
    return failure_raise(loader->reader.failure, "InternalError", buffer_text(&message));
}

static bool second_facts(struct dir_loader *loader, struct text label)
{
    struct buffer why;
    buffer_start(&why, loader->reader.arena);
    buffer_add_string(&why, "second facts file for ");
    buffer_add_text(&why, label);
    return facts_fail_text(&loader->reader, buffer_text(&why));
}

static bool label_seen(struct dir_loader *loader, struct text label)
{
    struct text *sorted = loader->sorted_labels;
    size_t low = 0;
    size_t high = loader->entry_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        low = text_compare(sorted[middle], label) < 0 ? middle + 1 : low;
        high = low > middle ? high : middle;
    }
    if (low < loader->entry_count && text_equal(sorted[low], label)) {
        return true;
    }
    memmove(sorted + low + 1, sorted + low, (loader->entry_count - low) * sizeof *sorted);
    sorted[low] = label;
    return false;
}

static bool add_facts(struct dir_loader *loader, struct text name)
{
    struct text bytes;
    struct facts_entry *entry = &loader->entries[loader->entry_count];
    if (!file_read(loader->reader.arena, loader->reader.path, &bytes, loader->reader.failure) ||
        !facts_parse_bytes(&loader->reader, bytes, &entry->facts)) {
        return false;
    }
    if (label_seen(loader, entry->facts.label)) {
        return second_facts(loader, entry->facts.label);
    }
    entry->stem.bytes = name.bytes;
    entry->stem.length = name.length - 5;
    loader->entry_count++;
    return true;
}

static bool classify(struct dir_loader *loader, struct text name)
{
    const char *path = directory_join(loader->reader.arena, loader->directory, name);
    loader->reader.path = path;
    if (!text_ends_with(name, text_of(".json")) || !file_is_regular(path) || path_is_link(path)) {
        return fail_message(loader, "", path, ": not a facts file (only regular *.json files belong here)");
    }
    if (text_ends_with(name, text_of(calls_suffix))) {
        struct text stem = {name.bytes, name.length - (sizeof calls_suffix - 1)};
        loader->calls[loader->calls_count++] = stem;
        return true;
    }
    return add_facts(loader, name);
}

static bool partners_match(struct dir_loader *loader)
{
    struct arena *arena = loader->reader.arena;
    struct text *stems = arena_allocate(arena, (loader->entry_count + 1) * sizeof *stems);
    struct text_set facts_stems;
    struct text_set calls_stems;
    for (size_t i = 0; i < loader->entry_count; i++) {
        stems[i] = loader->entries[i].stem;
    }
    text_set_build(arena, stems, loader->entry_count, &facts_stems);
    text_set_build(arena, loader->calls, loader->calls_count, &calls_stems);
    if (facts_stems.count == calls_stems.count && text_set_is_subset(&facts_stems, &calls_stems)) {
        return true;
    }
    return fail_message(loader, "", loader->directory, ": every facts file needs exactly one .calls.json partner");
}

static bool list_directory(struct dir_loader *loader)
{
    struct directory_listing listing;
    struct arena *arena = loader->reader.arena;
    if (!directory_exists(loader->directory)) {
        return fail_message(loader, "modes path is not a directory: ", loader->directory, "");
    }
    if (!directory_list(arena, loader->directory, &listing, loader->reader.failure)) {
        return false;
    }
    loader->entries = arena_allocate(arena, (listing.count + 1) * sizeof *loader->entries);
    loader->sorted_labels = arena_allocate(arena, (listing.count + 1) * sizeof *loader->sorted_labels);
    loader->calls = arena_allocate(arena, (listing.count + 1) * sizeof *loader->calls);
    for (size_t i = 0; i < listing.count; i++) {
        if (!classify(loader, listing.names[i])) {
            return false;
        }
    }
    if (loader->entry_count == 0) {
        return fail_message(loader, "no facts in ", loader->directory, "");
    }
    return partners_match(loader);
}

static void add_sites(struct mode_items *items, const char *kind, const struct fact_sites *sites)
{
    for (size_t i = 0; i < sites->count; i++) {
        struct mode_item item = {kind, sites->items[i].name, sites->items[i].file, sites->items[i].line};
        items->items[items->count++] = item;
    }
}

static bool no_calls_entry(struct dir_loader *loader, struct text label, struct text unit)
{
    struct buffer message;
    buffer_start(&message, loader->reader.arena);
    buffer_add_text(&message, label);
    buffer_add_string(&message, ": no calls entry for unit ");
    buffer_add_text(&message, unit);
    return failure_raise(loader->reader.failure, "InternalError", buffer_text(&message));
}

struct target_source {
    const struct facts *facts;
    struct modes_calls calls;
};

static void fill_items(struct arena *arena, const struct facts_unit *source, const struct mode_unit *called, struct mode_items *items)
{
    size_t capacity = source->pragmas.count + source->attributes.count + source->identifiers.count +
                      source->line_directives.count + called->items.count;
    items->items = arena_allocate(arena, (capacity + 1) * sizeof *items->items);
    items->count = 0;
    add_sites(items, "pragma", &source->pragmas);
    add_sites(items, "attribute", &source->attributes);
    add_sites(items, "identifier", &source->identifiers);
    add_sites(items, "line-directive", &source->line_directives);
    for (size_t i = 0; i < called->items.count; i++) {
        items->items[items->count++] = called->items.items[i];
    }
    mode_items_settle(items);
}

static bool unit_items(struct dir_loader *loader, struct target_source *source_target, size_t index, struct mode_unit *unit)
{
    struct modes_calls *calls = &source_target->calls;
    const struct facts_unit *source = &source_target->facts->units[index];
    struct mode_unit *called = modes_calls_find(calls, source->name);
    if (called == NULL) {
        return no_calls_entry(loader, source_target->facts->label, source->name);
    }
    calls->used[called - calls->units] = true;
    unit->name = source->name;
    fill_items(loader->reader.arena, source, called, &unit->items);
    return true;
}

static bool leftover_calls(struct dir_loader *loader, struct text label, const struct modes_calls *calls)
{
    struct text *names = arena_allocate(loader->reader.arena, (calls->count + 1) * sizeof *names);
    size_t count = 0;
    for (size_t i = 0; i < calls->count; i++) {
        if (!calls->used[i]) {
            names[count++] = calls->units[i].name;
        }
    }
    if (count == 0) {
        return true;
    }
    text_sort(names, count);
    struct buffer message;
    buffer_start(&message, loader->reader.arena);
    buffer_add_text(&message, label);
    buffer_add_string(&message, ": calls for units the facts do not have: ");
    pycheck_texts(&message, names, count);
    return failure_raise(loader->reader.failure, "InternalError", buffer_text(&message));
}

static int compare_units(const void *left, const void *right)
{
    return text_compare(((const struct mode_unit *)left)->name, ((const struct mode_unit *)right)->name);
}

static bool load_calls(struct dir_loader *loader, const struct facts_entry *entry, struct target_source *source)
{
    struct buffer name;
    buffer_start(&name, loader->reader.arena);
    buffer_add_text(&name, entry->stem);
    buffer_add_string(&name, calls_suffix);
    loader->reader.path = directory_join(loader->reader.arena, loader->directory, buffer_text(&name));
    source->facts = &entry->facts;
    return modes_calls_load(&loader->reader, entry->facts.label, &source->calls);
}

static bool load_target(struct dir_loader *loader, const struct facts_entry *entry, struct mode_target *target)
{
    struct target_source source;
    if (!load_calls(loader, entry, &source)) {
        return false;
    }
    target->label = entry->facts.label;
    target->count = entry->facts.unit_count;
    target->units = arena_allocate(loader->reader.arena, (target->count + 1) * sizeof *target->units);
    for (size_t i = 0; i < target->count; i++) {
        if (!unit_items(loader, &source, i, &target->units[i])) {
            return false;
        }
    }
    if (target->count > 1) {
        qsort(target->units, target->count, sizeof *target->units, compare_units);
    }
    return leftover_calls(loader, target->label, &source.calls);
}

static int compare_targets(const void *left, const void *right)
{
    return text_compare(((const struct mode_target *)left)->label, ((const struct mode_target *)right)->label);
}

static bool load_targets(struct dir_loader *loader, struct mode_dir *dir)
{
    dir->targets = arena_allocate(loader->reader.arena, (loader->entry_count + 1) * sizeof *dir->targets);
    dir->count = 0;
    dir->units = 0;
    for (size_t i = 0; i < loader->entry_count; i++) {
        if (text_is(loader->entries[i].facts.kind, "c_third_party")) {
            continue;
        }
        if (!load_target(loader, &loader->entries[i], &dir->targets[dir->count])) {
            return false;
        }
        dir->units += dir->targets[dir->count++].count;
    }
    if (dir->count > 1) {
        qsort(dir->targets, dir->count, sizeof *dir->targets, compare_targets);
    }
    return true;
}

bool modes_load_dir(struct arena *arena, const char *directory, struct mode_dir *dir, struct failure *failure)
{
    struct dir_loader loader;
    memset(&loader, 0, sizeof loader);
    loader.reader.arena = arena;
    loader.reader.failure = failure;
    loader.directory = directory;
    return facts_patterns_compile(arena, &loader.reader.patterns) && list_directory(&loader) && load_targets(&loader, dir);
}
