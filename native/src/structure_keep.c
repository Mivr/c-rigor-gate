#include "structure_data.h"

#include "json_read_number.h"

#include <string.h>

enum { KEEP_FIRST_SLOTS = 1024, KEEP_SMALL_NUMBERS = 65536 };

void structure_keeper_open(struct structure_keeper *keeper, struct arena *arena)
{
    memset(keeper, 0, sizeof *keeper);
    keeper->arena = arena;
    keeper->numbers = arena_allocate(arena, KEEP_SMALL_NUMBERS * sizeof *keeper->numbers);
    memset(keeper->numbers, 0, KEEP_SMALL_NUMBERS * sizeof *keeper->numbers);
}

static size_t slot_of(const struct structure_keeper *keeper, struct text value)
{
    size_t mask = keeper->capacity - 1;
    size_t slot = json_key_hash(value) & mask;
    while (keeper->slots[slot] != NULL && !text_equal(*keeper->slots[slot], value)) {
        slot = (slot + 1) & mask;
    }
    return slot;
}

static void grow(struct structure_keeper *keeper)
{
    const struct text **old = keeper->slots;
    size_t old_capacity = keeper->capacity;
    keeper->capacity = old_capacity == 0 ? KEEP_FIRST_SLOTS : 2 * old_capacity;
    keeper->slots = arena_allocate(keeper->arena, keeper->capacity * sizeof *keeper->slots);
    memset(keeper->slots, 0, keeper->capacity * sizeof *keeper->slots);
    for (size_t i = 0; i < old_capacity; i++) {
        if (old[i] != NULL) {
            keeper->slots[slot_of(keeper, *old[i])] = old[i];
        }
    }
}

static const struct text *interned(struct structure_keeper *keeper, struct text value)
{
    if (2 * (keeper->count + 1) > keeper->capacity) {
        grow(keeper);
    }
    size_t slot = slot_of(keeper, value);
    if (keeper->slots[slot] == NULL) {
        struct text *kept = arena_allocate(keeper->arena, sizeof *kept);
        kept->bytes = arena_copy(keeper->arena, value.bytes, value.length);
        kept->length = value.length;
        keeper->slots[slot] = kept;
        keeper->count++;
    }
    return keeper->slots[slot];
}

static struct text kept_text(struct structure_keeper *keeper, struct text value)
{
    return *interned(keeper, value);
}

static const struct text *kept_type(struct structure_keeper *keeper, const struct text *type)
{
    return type == NULL ? NULL : interned(keeper, *type);
}

static struct json_value *kept_number(struct structure_keeper *keeper, const struct json_value *value)
{
    if (value == NULL) {
        return NULL;
    }
    if (value->digits.length > 0) {
        return json_integer_from_digits(keeper->arena, kept_text(keeper, value->digits));
    }
    if (value->integer < 0 || value->integer >= KEEP_SMALL_NUMBERS) {
        return json_integer(keeper->arena, value->integer);
    }
    struct json_value **slot = &keeper->numbers[value->integer];
    if (*slot == NULL) {
        *slot = json_integer(keeper->arena, value->integer);
    }
    return *slot;
}

static void *kept_items(struct structure_keeper *keeper, const void *items, size_t count, size_t size)
{
    if (items == NULL) {
        return NULL;
    }
    void *copy = arena_allocate(keeper->arena, (count + 1) * size);
    if (count > 0) {
        memcpy(copy, items, count * size);
    }
    return copy;
}

static struct text *kept_texts(struct structure_keeper *keeper, const struct text *items, size_t count)
{
    struct text *copy = kept_items(keeper, items, count, sizeof *items);
    for (size_t i = 0; copy != NULL && i < count; i++) {
        copy[i] = kept_text(keeper, items[i]);
    }
    return copy;
}

static void keep_facts(struct structure_keeper *keeper, struct structure_facts *facts)
{
    facts->items = kept_items(keeper, facts->items, facts->count, sizeof *facts->items);
    for (size_t i = 0; i < facts->count; i++) {
        struct structure_fact *fact = &facts->items[i];
        fact->file = kept_text(keeper, fact->file);
        fact->line = kept_number(keeper, fact->line);
        fact->kind = kept_text(keeper, fact->kind);
        fact->name = kept_text(keeper, fact->name);
        fact->from = kept_text(keeper, fact->from);
        fact->target = kept_text(keeper, fact->target);
        fact->scope = kept_text(keeper, fact->scope);
        fact->linkage = kept_text(keeper, fact->linkage);
    }
}

static void keep_sites(struct structure_keeper *keeper, struct structure_sites *sites)
{
    sites->items = kept_items(keeper, sites->items, sites->count, sizeof *sites->items);
    for (size_t i = 0; i < sites->count; i++) {
        struct structure_site *site = &sites->items[i];
        site->target = kept_text(keeper, site->target);
        site->file = kept_text(keeper, site->file);
        site->line = kept_number(keeper, site->line);
        site->type = kept_type(keeper, site->type);
    }
}

static void keep_conversions(struct structure_keeper *keeper, struct structure_conversions *conversions)
{
    conversions->items = kept_items(keeper, conversions->items, conversions->count, sizeof *conversions->items);
    for (size_t i = 0; i < conversions->count; i++) {
        struct structure_conversion *conversion = &conversions->items[i];
        conversion->file = kept_text(keeper, conversion->file);
        conversion->line = kept_number(keeper, conversion->line);
        conversion->kind = kept_text(keeper, conversion->kind);
        conversion->types = kept_texts(keeper, conversion->types, conversion->type_count);
    }
}

static void keep_calls(struct structure_keeper *keeper, struct structure_function *function)
{
    function->calls = kept_items(keeper, function->calls, function->call_count, sizeof *function->calls);
    for (size_t i = 0; i < function->call_count; i++) {
        function->calls[i].target = kept_text(keeper, function->calls[i].target);
    }
    function->vendor = kept_items(keeper, function->vendor, function->vendor_count, sizeof *function->vendor);
    for (size_t i = 0; i < function->vendor_count; i++) {
        struct structure_vendor *vendor = &function->vendor[i];
        vendor->target = kept_text(keeper, vendor->target);
        vendor->lib = kept_text(keeper, vendor->lib);
        vendor->passes = kept_texts(keeper, vendor->passes, vendor->pass_count);
        vendor->line = kept_number(keeper, vendor->line);
    }
}

static void keep_function_numbers(struct structure_keeper *keeper, struct structure_function *function)
{
    function->name = kept_text(keeper, function->name);
    function->key = kept_text(keeper, function->key);
    function->file = kept_text(keeper, function->file);
    function->line = kept_number(keeper, function->line);
    function->end_line = kept_number(keeper, function->end_line);
    function->body_lines = kept_number(keeper, function->body_lines);
    function->params = kept_number(keeper, function->params);
    function->nesting = kept_number(keeper, function->nesting);
    function->cyclomatic = kept_number(keeper, function->cyclomatic);
    function->statements = kept_number(keeper, function->statements);
    function->type = kept_type(keeper, function->type);
}

static void keep_function(struct structure_keeper *keeper, struct structure_function *function)
{
    keep_function_numbers(keeper, function);
    keep_calls(keeper, function);
    keep_sites(keeper, &function->indirect);
    keep_sites(keeper, &function->refs);
    keep_conversions(keeper, &function->conversions);
    keep_facts(keeper, &function->pointer_casts);
    keep_facts(keeper, &function->int_casts);
    keep_facts(keeper, &function->unions);
    keep_facts(keeper, &function->side_effects);
    keep_facts(keeper, &function->plain_chars);
}

static void keep_files(struct structure_keeper *keeper, struct structure_unit *unit)
{
    unit->files = kept_items(keeper, unit->files, unit->file_count, sizeof *unit->files);
    for (size_t i = 0; i < unit->file_count; i++) {
        struct structure_file *file = &unit->files[i];
        file->path = kept_text(keeper, file->path);
        file->lines = kept_number(keeper, file->lines);
        file->bytes = kept_number(keeper, file->bytes);
        file->longest_line = kept_number(keeper, file->longest_line);
    }
}

static void keep_unit(struct structure_keeper *keeper, struct structure_unit *unit)
{
    unit->src = kept_text(keeper, unit->src);
    keep_files(keeper, unit);
    unit->functions = kept_items(keeper, unit->functions, unit->function_count, sizeof *unit->functions);
    for (size_t i = 0; i < unit->function_count; i++) {
        keep_function(keeper, &unit->functions[i]);
    }
    keep_sites(keeper, &unit->refs);
    keep_conversions(keeper, &unit->conversions);
    keep_facts(keeper, &unit->pointer_casts);
    keep_facts(keeper, &unit->unions);
    keep_facts(keeper, &unit->names);
    keep_facts(keeper, &unit->declared_types);
    unit->gate_files = kept_texts(keeper, unit->gate_files, unit->gate_file_count);
    keep_facts(keeper, &unit->int_casts);
    keep_facts(keeper, &unit->catalogs);
    keep_facts(keeper, &unit->catalog_casts);
}

void structure_keep(struct structure_keeper *keeper, const struct structure *parsed, struct structure *kept)
{
    *kept = *parsed;
    kept->label = kept_text(keeper, parsed->label);
    kept->kind = kept_text(keeper, parsed->kind);
    kept->deps.items = kept_texts(keeper, parsed->deps.items, parsed->deps.count);
    kept->srcs = kept_texts(keeper, parsed->srcs, parsed->src_count);
    kept->units = kept_items(keeper, parsed->units, parsed->unit_count, sizeof *parsed->units);
    for (size_t i = 0; i < kept->unit_count; i++) {
        keep_unit(keeper, &kept->units[i]);
    }
}

void structure_keep_failure(struct structure_keeper *keeper, struct failure *failure)
{
    if (failure->raised) {
        failure->message = kept_text(keeper, failure->message);
    }
}
