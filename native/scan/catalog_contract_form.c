#include "catalog.h"

#include <string.h>

struct contract_form {
    const char *name;
    const char *spelling;
};

static const struct contract_form contract_forms[] = {
    {"ev_field", "typedef struct { const char * name ; ev_scalar scalar ; ev_role role ; uint32_t offset ; uint32_t count ; _Bool bounded ; "
                 "int64_t low ; int64_t high ; } ev_field ;"},
    {"ev_entry", "typedef struct { const char * name ; ev_border border ; ev_use use ; uint32_t fixed_bytes ; const ev_field * fields ; "
                 "uint16_t field_count ; ev_tail_form tail ; uint32_t tail_max_bytes ; uint32_t tail_record_bytes ; "
                 "const ev_field * tail_fields ; uint16_t tail_field_count ; } ev_entry ;"},
    {"ev_catalog", "typedef struct ev_catalog ev_catalog ; struct ev_catalog { const char * name ; uint16_t scope ; "
                   "const ev_entry * const * entries ; uint16_t entry_count ; const ev_catalog * const * libraries ; "
                   "uint16_t library_count ; } ;"},
};

static struct text next_word(const char **cursor)
{
    const char *start = *cursor;
    const char *space = strchr(start, ' ');
    size_t length = space == NULL ? strlen(start) : (size_t)(space - start);
    *cursor = space == NULL ? start + length : space + 1;
    return (struct text){start, length};
}

static bool spelled_at(const struct catalog_unit *owner, size_t start, const char *spelling)
{
    const char *cursor = spelling;
    size_t index = start;
    while (*cursor != '\0') {
        struct text word = next_word(&cursor);
        if (index >= owner->source.count || !text_equal(owner->source.tokens[index].text, word)) {
            return false;
        }
        index++;
    }
    return true;
}

static bool is_definition(const struct catalog_unit *owner, size_t index, struct text name)
{
    const struct catalog_source *source = &owner->source;
    bool named = owner->depths[index] == 0 && text_equal(source->tokens[index].text, name) && index > 0;
    bool typedef_end = named && catalog_token_is(source, index - 1, "}");
    return typedef_end || (named && catalog_token_is(source, index - 1, "struct") && catalog_token_is(source, index + 1, "{"));
}

static void check_form(struct catalog_scan *scan, const struct catalog_unit *owner, const struct contract_form *form)
{
    size_t definitions = 0;
    size_t spelled = 0;
    for (size_t index = 0; index < owner->source.count; index++) {
        definitions += is_definition(owner, index, text_of(form->name)) ? 1 : 0;
        spelled += owner->depths[index] == 0 && spelled_at(owner, index, form->spelling) ? 1 : 0;
    }
    if (definitions != 1 || spelled != 1) {
        catalog_finding(scan, "contract-form", text_of(form->name), text_of("not the gate's definition, once"));
    }
}

void catalog_contract_form(struct catalog_scan *scan, size_t unit)
{
    for (size_t i = 0; i < sizeof contract_forms / sizeof contract_forms[0]; i++) {
        check_form(scan, &scan->units[unit], &contract_forms[i]);
    }
}
