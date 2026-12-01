#include "guards.h"

#include "facts_tables.h"
#include "gate_report.h"
#include "pycheck.h"

#include <limits.h>
#include <stdlib.h>

enum { DENSITY_LINES = 40 };
enum { FACTS, STRUCTURE, POLICY, OUT, OPTIONS };

static const struct option_spec options[] = {{"--facts", OPTION_VALUE, 1, true},
                                             {"--structure", OPTION_VALUE, 1, true},
                                             {"--policy", OPTION_VALUE, 1, true},
                                             {"--out", OPTION_VALUE, 1, false}};

static const struct option_parser parser = {"rigor guards",
                                            "usage: rigor guards [-h] --facts FACTS --structure STRUCTURE --policy POLICY\n"
                                            "                    [--out OUT]\n",
                                            options, OPTIONS};

struct judged_module {
    struct text label;
    struct json_value *declared;
    const struct facts *facts;
    const struct structure *structure;
    size_t sites;
    bool has_guards;
    long long lines;
};

struct file_lines {
    struct text path;
    size_t order;
    const struct json_value *lines;
};

static bool is_module_kind(struct text kind)
{
    return text_is(kind, "c_library") || text_is(kind, "c_binary") || text_is(kind, "c_sim");
}

static bool has_guards(const struct facts *facts)
{
    size_t count = 0;
    for (size_t i = 0; facts != NULL && i < facts->unit_count; i++) {
        count += facts->units[i].guards.count;
    }
    return count > 0;
}

static int compare_sites(const void *left, const void *right)
{
    return fact_site_compare(left, right);
}

static size_t count_sites(struct arena *arena, const struct facts *facts, const struct text_set *sources)
{
    struct list found = {NULL, 0, 0};
    for (size_t i = 0; facts != NULL && i < facts->unit_count; i++) {
        const struct fact_sites *guards = &facts->units[i].guards;
        for (size_t j = 0; j < guards->count; j++) {
            if (text_set_has(sources, guards->items[j].file)) {
                *(struct fact_site *)list_add(arena, &found, sizeof(struct fact_site)) = guards->items[j];
            }
        }
    }
    const struct fact_site *sites = found.items;
    size_t distinct = found.count > 0 ? 1 : 0;
    if (found.count > 1) {
        qsort(found.items, found.count, sizeof *sites, compare_sites);
    }
    for (size_t i = 1; i < found.count; i++) {
        distinct += fact_site_compare(&sites[i - 1], &sites[i]) != 0 ? 1 : 0;
    }
    return distinct;
}

static int compare_files(const void *left, const void *right)
{
    const struct file_lines *first = left;
    const struct file_lines *second = right;
    int order = text_compare(first->path, second->path);
    return order != 0 ? order : (first->order > second->order) - (first->order < second->order);
}

static void add_files(struct arena *arena, const struct structure_unit *unit, const struct text_set *sources, struct list *found)
{
    for (size_t i = 0; i < unit->file_count; i++) {
        const struct structure_file *file = &unit->files[i];
        if (text_set_has(sources, file->path)) {
            struct file_lines *entry = list_add(arena, found, sizeof *entry);
            *entry = (struct file_lines){file->path, found->count, file->lines};
        }
    }
}

static struct list own_files(struct arena *arena, const struct structure *structure, const struct text_set *sources)
{
    struct list found = {NULL, 0, 0};
    for (size_t i = 0; i < structure->unit_count; i++) {
        add_files(arena, &structure->units[i], sources, &found);
    }
    if (found.count > 1) {
        qsort(found.items, found.count, sizeof(struct file_lines), compare_files);
    }
    return found;
}

static bool sum_lines(struct command *command, const struct list *files, long long *total)
{
    const struct file_lines *items = files->items;
    *total = 0;
    for (size_t i = 0; i < files->count; i++) {
        bool last = i + 1 == files->count || !text_equal(items[i].path, items[i + 1].path);
        if (last && (items[i].lines->digits.length > 0 || items[i].lines->integer > LLONG_MAX - *total)) {
            return failure_raise(command_failure(command), "NotImplementedError", text_of("more lines than a 64-bit integer holds"));
        }
        *total += last ? items[i].lines->integer : 0;
    }
    return true;
}

static bool measure(struct command *command, struct judged_module *module)
{
    struct arena *arena = command_arena(command);
    struct text_set sources;
    module->has_guards = has_guards(module->facts);
    module->sites = 0;
    module->lines = 0;
    if (module->structure == NULL) {
        return true;
    }
    text_set_build(arena, module->structure->srcs, module->structure->src_count, &sources);
    module->sites = count_sites(arena, module->facts, &sources);
    struct list files = own_files(arena, module->structure, &sources);
    return sum_lines(command, &files, &module->lines);
}

static struct json_value *add_finding(struct command *command, const struct judged_module *module, const char *rule, enum severity severity)
{
    struct json_value *finding = judge_finding(&command->context, rule, severity);
    json_put_literal(command_arena(command), finding, "module", json_string(command_arena(command), module->label));
    return finding;
}

static void put_number(struct command *command, struct json_value *finding, const char *key, long long number)
{
    json_put_literal(command_arena(command), finding, key, json_integer(command_arena(command), number));
}

static void over_cap(struct command *command, const struct judged_module *module, long long cap)
{
    struct json_value *finding = add_finding(command, module, "guard-budget-over-cap", SEVERITY_ERROR);
    json_put_literal(command_arena(command), finding, "declared", module->declared);
    put_number(command, finding, "cap", cap);
    put_number(command, finding, "lines", module->lines);
    put_number(command, finding, "lines_per_guard", DENSITY_LINES);
}

static void module_findings(struct command *command, const struct judged_module *module)
{
    struct arena *arena = command_arena(command);
    bool known = module->structure != NULL;
    struct json_value *cap = known ? json_integer(arena, module->lines / DENSITY_LINES) : json_new(arena, JSON_NULL);
    struct json_value *sites = json_integer(arena, (long long)module->sites);
    struct json_value *finding = add_finding(command, module, "guards", SEVERITY_INFO);
    json_put_literal(arena, finding, "sites", sites);
    json_put_literal(arena, finding, "declared", module->declared);
    json_put_literal(arena, finding, "cap", cap);
    if (!known && (json_is_truthy(module->declared) || module->has_guards)) {
        add_finding(command, module, "structure-missing", SEVERITY_ERROR);
    }
    if (json_integer_compare(module->declared, sites) > 0) {
        finding = add_finding(command, module, "guard-budget-over-sites", SEVERITY_ERROR);
        json_put_literal(arena, finding, "declared", module->declared);
        json_put_literal(arena, finding, "sites", sites);
    }
    if (known && json_integer_compare(module->declared, cap) > 0) {
        over_cap(command, module, cap->integer);
    }
}

static bool refuse_declared(struct command *command, struct text label)
{
    struct buffer message;
    command_message(command, &message);
    buffer_add_string(&message, "policy: module ");
    buffer_add_text(&message, label);
    buffer_add_string(&message, ": guards must be a non-negative integer");
    return command_refuse(command, &message);
}

static bool check_declared(struct command *command, const struct policy_tables *tables)
{
    for (size_t i = 0; i < tables->count; i++) {
        const struct json_member *member = &tables->object->members[i];
        const struct json_value *guards = json_get_literal(member->value, "guards");
        if (guards != NULL && !json_is_natural(guards)) {
            return refuse_declared(command, member->key);
        }
    }
    return true;
}

static struct text_set judged_labels(struct command *command, const struct facts_tables *tables, const struct facts_list *products)
{
    struct list labels = {NULL, 0, 0};
    struct text_set judged;
    for (size_t i = 0; i < tables->tables.count; i++) {
        list_add_text(command_arena(command), &labels, tables->tables.sorted[i].key);
    }
    for (size_t i = 0; i < tables->structures.count; i++) {
        if (is_module_kind(tables->structures.items[i].kind)) {
            list_add_text(command_arena(command), &labels, tables->structures.items[i].label);
        }
    }
    for (size_t i = 0; i < products->count; i++) {
        if (is_module_kind(products->items[i]->kind) && has_guards(products->items[i])) {
            list_add_text(command_arena(command), &labels, products->items[i]->label);
        }
    }
    text_set_build(command_arena(command), labels.items, labels.count, &judged);
    return judged;
}

static bool refuse_kind(struct command *command, const struct facts *facts)
{
    struct buffer message;
    command_message(command, &message);
    buffer_add_string(&message, "guards: ");
    buffer_add_text(&message, facts->label);
    buffer_add_string(&message, " is a ");
    buffer_add_text(&message, facts->kind);
    buffer_add_string(&message, ", not a module");
    return command_refuse(command, &message);
}

static bool judge_module(struct command *command, const struct facts_tables *tables, const struct facts_list *products, struct text label)
{
    const struct json_value *table = policy_tables_find(&tables->tables, label);
    struct json_value *declared = table == NULL ? NULL : json_get_literal(table, "guards");
    struct judged_module module = {.label = label,
                                   .declared = declared != NULL ? declared : json_integer(command_arena(command), 0),
                                   .facts = facts_list_find(products, label),
                                   .structure = structure_find(&tables->structures, label)};
    if (module.facts != NULL && !is_module_kind(module.facts->kind)) {
        return refuse_kind(command, module.facts);
    }
    if (!measure(command, &module)) {
        return false;
    }
    module_findings(command, &module);
    return true;
}

static bool decide(struct command *command, struct facts_tables *tables)
{
    struct facts_split split;
    struct json_value *metadata = command->context.result->metadata;
    third_party_split(&command->context, &tables->facts, &tables->third, &split);
    if (!facts_tables_check(command, tables) || !check_declared(command, &tables->tables)) {
        return false;
    }
    struct text_set judged = judged_labels(command, tables, &split.products);
    for (size_t i = 0; i < judged.count; i++) {
        if (!judge_module(command, tables, &split.products, judged.items[i])) {
            return false;
        }
    }
    put_number(command, metadata, "modules", (long long)judged.count);
    put_number(command, metadata, "density_lines", DENSITY_LINES);
    return true;
}

static bool run(struct command *command, int *exit_code)
{
    struct facts_tables *tables = arena_allocate(command_arena(command), sizeof *tables);
    const struct facts_paths paths = {command_option(command, POLICY), command_option(command, FACTS), command_option(command, STRUCTURE)};
    gate_report_start(command, "guards", command_option(command, OUT));
    return facts_tables_load(command, paths, tables) && decide(command, tables) && gate_report_finish(command, exit_code);
}

const struct command_entry guards_command = {"guards", NULL, &parser, NULL, run};
