#include "catalog.h"

struct contract {
    const char *type;
    const char *const *members;
};

struct pointer_member {
    const char *type;
    const char *member;
    const char *spelling;
};

static const char *const field_order[] = {"name", "scalar", "role", "offset", "count", "bounded", "low", "high", NULL};
static const char *const entry_order[] = {"name", "border", "use", "fixed_bytes", "fields", "field_count",
                                          "tail", "tail_max_bytes", "tail_record_bytes", "tail_fields", "tail_field_count", NULL};
static const char *const book_order[] = {"name", "scope", "entries", "entry_count", "libraries", "library_count", NULL};

static const struct contract contracts[] = {{"ev_field", field_order}, {"ev_entry", entry_order}, {"ev_catalog", book_order}};

static const struct pointer_member pointer_members[] = {
    {"ev_field", "name", "const char *"},       {"ev_entry", "name", "const char *"},
    {"ev_entry", "fields", "const ev_field *"}, {"ev_entry", "tail_fields", "const ev_field *"},
    {"ev_catalog", "name", "const char *"},     {"ev_catalog", "entries", "const ev_entry *const *"},
    {"ev_catalog", "libraries", "const ev_catalog *const *"},
};

static struct text member_of(struct arena *arena, const char *type, const char *member)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_string(&out, "((");
    buffer_add_string(&out, type);
    buffer_add_string(&out, " *)0)->");
    buffer_add_string(&out, member);
    return buffer_text(&out);
}

static struct text offset_of(struct arena *arena, const char *type, const char *member)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_string(&out, "__builtin_offsetof(");
    buffer_add_string(&out, type);
    buffer_add_string(&out, ", ");
    buffer_add_string(&out, member);
    buffer_add_byte(&out, ')');
    return buffer_text(&out);
}

static struct text rounded_end(struct arena *arena, const char *type, const char *member, struct text alignment)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_string(&out, "((");
    buffer_add_text(&out, offset_of(arena, type, member));
    buffer_add_string(&out, " + sizeof(");
    buffer_add_text(&out, member_of(arena, type, member));
    buffer_add_string(&out, ") + ");
    buffer_add_text(&out, alignment);
    buffer_add_string(&out, " - 1) / ");
    buffer_add_text(&out, alignment);
    buffer_add_string(&out, " * ");
    buffer_add_text(&out, alignment);
    buffer_add_byte(&out, ')');
    return buffer_text(&out);
}

static struct text alignment_of(struct arena *arena, const char *type, const char *member)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_string(&out, "_Alignof(");
    if (member == NULL) {
        buffer_add_string(&out, type);
    } else {
        buffer_add_string(&out, "__typeof__(");
        buffer_add_text(&out, member_of(arena, type, member));
        buffer_add_byte(&out, ')');
    }
    buffer_add_byte(&out, ')');
    return buffer_text(&out);
}

static void check_place(struct catalog_scan *scan, size_t unit, const struct contract *contract, size_t index)
{
    struct arena *arena = scan->work.arena;
    const char *const *members = contract->members;
    const char *member = members[index];
    struct buffer check;
    buffer_start(&check, arena);
    buffer_add_text(&check, member == NULL ? text_concat(arena, text_of("sizeof("), text_concat(arena, text_of(contract->type), text_of(")")))
                                           : offset_of(arena, contract->type, member));
    buffer_add_string(&check, " == ");
    if (index == 0) {
        buffer_add_byte(&check, '0');
    } else {
        buffer_add_text(&check, rounded_end(arena, contract->type, members[index - 1], alignment_of(arena, contract->type, member)));
    }
    struct text subject = text_concat(arena, text_of("member "), text_of(contract->type));
    catalog_check_add(scan, unit, buffer_text(&check), text_concat(arena, subject, text_of(member == NULL ? " end" : "")));
}

static void check_pointer(struct catalog_scan *scan, size_t unit, const struct pointer_member *pointer)
{
    struct arena *arena = scan->work.arena;
    struct buffer check;
    buffer_start(&check, arena);
    buffer_add_string(&check, "__builtin_types_compatible_p(__typeof__(");
    buffer_add_text(&check, member_of(arena, pointer->type, pointer->member));
    buffer_add_string(&check, "), ");
    buffer_add_string(&check, pointer->spelling);
    buffer_add_byte(&check, ')');
    struct text subject = text_concat(arena, text_of("member "), text_of(pointer->type));
    catalog_check_add(scan, unit, buffer_text(&check), text_concat(arena, subject, text_concat(arena, text_of("."), text_of(pointer->member))));
}

void catalog_check_contract(struct catalog_scan *scan, size_t unit)
{
    if (scan->units[unit].touched) {
        return;
    }
    scan->units[unit].touched = true;
    catalog_contract_form(scan, unit);
    for (size_t i = 0; i < sizeof contracts / sizeof contracts[0]; i++) {
        size_t index = 0;
        while (contracts[i].members[index] != NULL) {
            check_place(scan, unit, &contracts[i], index);
            index++;
        }
        check_place(scan, unit, &contracts[i], index);
    }
    for (size_t i = 0; i < sizeof pointer_members / sizeof pointer_members[0]; i++) {
        check_pointer(scan, unit, &pointer_members[i]);
    }
}
