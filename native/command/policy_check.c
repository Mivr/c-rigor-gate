#include "policy_check.h"

#include "applicability.h"
#include "facts_tables.h"
#include "gate_report.h"

enum { POLICY, FACTS, STRUCTURE, REQUIRE_PROFILES, EMIT_PROFILES, OUT, OPTIONS };

static const struct option_spec options[] = {{"--policy", OPTION_VALUE, 1, true},           {"--facts", OPTION_VALUE, 1, true},
                                             {"--structure", OPTION_VALUE, 1, true},        {"--require-profiles", OPTION_FLAG, 0, false},
                                             {"--emit-profiles", OPTION_FLAG, 0, false},    {"--out", OPTION_VALUE, 1, false}};

static const struct option_parser parser = {"rigor policy-check",
                                            "usage: rigor policy-check [-h] --policy POLICY --facts FACTS --structure\n"
                                            "                          STRUCTURE [--require-profiles] [--emit-profiles]\n"
                                            "                          [--out OUT]\n",
                                            options, OPTIONS};

struct checking {
    struct command *command;
    const struct facts_tables *tables;
    struct buffer profiles;
    size_t judged;
};

static struct json_value *add_finding(struct command *command, struct text label, const char *rule, enum severity severity)
{
    struct json_value *finding = judge_finding(&command->context, rule, severity);
    json_put_literal(command_arena(command), finding, "module", json_string(command_arena(command), label));
    return finding;
}

static struct text_set floor_of(struct arena *arena, const struct applicability_row *row)
{
    struct text_set floor;
    struct text *names = arena_allocate(arena, (row->reasons.count + 1) * sizeof *names);
    names[0] = text_of("pure");
    for (size_t i = 0; i < row->reasons.count; i++) {
        names[i] = text_of(row->reasons.items[i].profile);
    }
    text_set_build(arena, names, row->reasons.count > 0 ? row->reasons.count : 1, &floor);
    return floor;
}

static struct json_value *names_json(struct arena *arena, const struct text *names, size_t count)
{
    struct json_value *list = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < count; i++) {
        json_append(arena, list, json_string(arena, names[i]));
    }
    return list;
}

static void emit_floor(struct checking *checking, struct text label, const struct text_set *floor)
{
    struct buffer *out = &checking->profiles;
    buffer_add_string(out, "[module.\"");
    buffer_add_text(out, label);
    buffer_add_string(out, "\"]\nprofile = [");
    for (size_t i = 0; i < floor->count; i++) {
        buffer_add_string(out, i > 0 ? ", \"" : "\"");
        buffer_add_text(out, floor->items[i]);
        buffer_add_byte(out, '"');
    }
    buffer_add_string(out, "]\n");
}

static void row_findings(struct checking *checking, const struct applicability_row *row)
{
    struct command *command = checking->command;
    struct arena *arena = command_arena(command);
    struct text_set floor = floor_of(arena, row);
    struct json_value *finding = add_finding(command, row->label, "profile-floor", SEVERITY_INFO);
    json_put_literal(arena, finding, "floor", names_json(arena, floor.items, floor.count));
    json_put_literal(arena, finding, "declared", names_json(arena, row->declared, row->declared_count));
    emit_floor(checking, row->label, &floor);
    if (row->declared_count == 0) {
        bool required = options_has(&command->options, REQUIRE_PROFILES);
        add_finding(command, row->label, "profile-missing", required ? SEVERITY_ERROR : SEVERITY_INFO);
    }
    applicability_row_findings(&command->context, row);
}

static bool judge_module(struct checking *checking, const struct facts *facts, const struct json_value *table)
{
    struct command *command = checking->command;
    const struct structure *structure = structure_find(&checking->tables->structures, facts->label);
    struct floor_input floor = {facts, structure, &checking->tables->third};
    struct applicability_row *row = arena_allocate(command_arena(command), sizeof *row);
    if (facts->unit_count > 0 && structure == NULL) {
        add_finding(command, facts->label, "structure-missing", SEVERITY_ERROR);
    }
    row->label = facts->label;
    row->kind = facts->kind;
    profiles_floor(command_arena(command), &floor, &row->reasons);
    if (!applicability_declared(&command->context, facts->label, table, row)) {
        return false;
    }
    checking->judged++;
    row_findings(checking, row);
    return true;
}

static bool is_product_kind(struct text kind)
{
    return text_is(kind, "c_library") || text_is(kind, "c_binary") || text_is(kind, "c_sim");
}

static bool judge_modules(struct checking *checking)
{
    const struct policy_tables *tables = &checking->tables->tables;
    for (size_t i = 0; i < tables->count; i++) {
        const struct facts *facts = facts_find(&checking->tables->facts, tables->sorted[i].key);
        if (facts == NULL) {
            add_finding(checking->command, tables->sorted[i].key, "facts-missing", SEVERITY_ERROR);
        } else if (is_product_kind(facts->kind) && !judge_module(checking, facts, tables->sorted[i].value)) {
            return false;
        }
    }
    return true;
}

static bool decide(struct checking *checking, struct facts_tables *tables)
{
    struct command *command = checking->command;
    checking->tables = tables;
    if (!facts_tables_check(command, tables)) {
        return false;
    }
    policy_tables_obsolete(&command->context, &tables->tables);
    if (!judge_modules(checking)) {
        return false;
    }
    json_put_literal(command_arena(command), command->context.result->metadata, "modules", json_integer(command_arena(command), (long long)checking->judged));
    return true;
}

static bool run(struct command *command, int *exit_code)
{
    struct facts_tables *tables = arena_allocate(command_arena(command), sizeof *tables);
    const struct facts_paths paths = {command_option(command, POLICY), command_option(command, FACTS), command_option(command, STRUCTURE)};
    struct checking checking = {command, NULL, {NULL, NULL, 0, 0}, 0};
    buffer_start(&checking.profiles, command_arena(command));
    gate_report_start(command, "policy-check", command_option(command, OUT));
    if (!facts_tables_load(command, paths, tables) || !decide(&checking, tables)) {
        return false;
    }
    return options_has(&command->options, EMIT_PROFILES) ? gate_report_finish_below(command, buffer_text(&checking.profiles), exit_code)
                                                         : gate_report_finish(command, exit_code);
}

const struct command_entry policy_check_command = {"policy-check", NULL, &parser, NULL, run};
