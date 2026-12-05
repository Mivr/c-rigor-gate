#include "catalog.h"

struct word_rule {
    const char *word;
    const char *rule;
};

static const struct word_rule word_rules[] = {
    {"float", "floating"},      {"double", "floating"},     {"_Complex", "floating"},   {"_Imaginary", "floating"},
    {"struct", "nested-type"},  {"union", "nested-type"},   {"enum", "nested-type"},    {"const", "qualifier"},
    {"volatile", "qualifier"},  {"_Atomic", "qualifier"},   {"restrict", "qualifier"},  {"static", "qualifier"},
    {"register", "qualifier"},  {"extern", "qualifier"},    {"_Thread_local", "qualifier"},
};

struct declarator {
    struct catalog_field field;
    const char *problem;
    struct text detail;
    struct text word;
};

static const char *word_problem(const struct catalog_source *source, size_t index)
{
    for (size_t i = 0; i < sizeof word_rules / sizeof word_rules[0]; i++) {
        if (catalog_token_is(source, index, word_rules[i].word)) {
            return word_rules[i].rule;
        }
    }
    return catalog_is_attribute(source, index) ? "attribute" : NULL;
}

static const char *token_problem(const struct catalog_source *source, size_t index)
{
    const char *problem = word_problem(source, index);
    if (problem == NULL && (catalog_token_is(source, index, "*") || catalog_token_is(source, index, ":"))) {
        problem = catalog_token_is(source, index, "*") ? "pointer" : "bit-field";
    }
    return problem;
}

static const char *span_problem(const struct catalog_source *source, struct catalog_span span, struct text *word)
{
    size_t index = span.start;
    while (index < span.end) {
        const char *problem = token_problem(source, index);
        if (problem != NULL) {
            *word = source->tokens[index].text;
            return problem;
        }
        index = catalog_token_is(source, index, "[") ? catalog_matching(source, index) + 1 : index + 1;
    }
    return NULL;
}

static struct text last_name(const struct catalog_source *source, struct catalog_span span)
{
    struct text name = {"", 0};
    for (size_t index = span.start; index < span.end; index++) {
        bool opens = catalog_token_is(source, index, "{") || catalog_token_is(source, index, "(") || catalog_token_is(source, index, "[");
        name = catalog_token_kind_is(source, index, CATALOG_NAME) && word_problem(source, index) == NULL ? source->tokens[index].text : name;
        index = opens ? catalog_matching(source, index) : index;
    }
    return name;
}

static void spell_dimension(struct catalog_scan *scan, struct declarator *found, unsigned long long dimension)
{
    struct buffer spelled;
    buffer_start(&spelled, scan->work.arena);
    buffer_add_text(&spelled, found->field.spelling);
    buffer_add_byte(&spelled, '[');
    buffer_add_unsigned(&spelled, dimension);
    buffer_add_byte(&spelled, ']');
    found->field.spelling = buffer_text(&spelled);
}

static bool is_positive_literal(struct catalog_scan *scan, struct catalog_span contents, struct catalog_number *number)
{
    bool literal = catalog_literal_number(scan, contents, number) && !number->negative && number->magnitude > 0;
    if (literal && number->magnitude > CATALOG_EVENT_LIMIT) {
        number->magnitude = CATALOG_EVENT_LIMIT + 1;
    }
    return literal;
}

static void read_dimension(struct catalog_scan *scan, struct catalog_span contents, struct declarator *found)
{
    struct catalog_number number = {false, 0};
    bool first = !found->field.is_tail && !found->field.is_array;
    if (contents.start == contents.end) {
        found->field.is_tail = first;
        found->problem = first ? NULL : "array-size";
        return;
    }
    bool literal = is_positive_literal(scan, contents, &number);
    if (!literal || found->field.count * number.magnitude > CATALOG_EVENT_LIMIT) {
        found->problem = literal ? "too-large" : "array-size";
        return;
    }
    found->field.is_array = found->field.is_array || !found->field.is_tail;
    found->field.count *= (size_t)number.magnitude;
    spell_dimension(scan, found, number.magnitude);
}

static void read_declarator(struct catalog_scan *scan, struct catalog_span span, struct declarator *found)
{
    const struct catalog_source *source = &scan->source;
    found->problem = span_problem(source, span, &found->word);
    found->detail = last_name(source, span);
    if (found->problem != NULL || !catalog_token_kind_is(source, span.start, CATALOG_NAME)) {
        found->problem = found->problem != NULL ? found->problem : "declarator-form";
        return;
    }
    found->field.name = source->tokens[span.start].text;
    size_t index = span.start + 1;
    while (index < span.end && catalog_token_is(source, index, "[") && found->problem == NULL) {
        size_t close = catalog_matching(source, index);
        read_dimension(scan, (struct catalog_span){index + 1, close}, found);
        index = close + 1;
    }
    found->problem = found->problem == NULL && index != span.end ? "declarator-form" : found->problem;
}

static void keep_declarator(struct catalog_scan *scan, struct catalog_entry *entry, struct declarator *found)
{
    if (found->problem != NULL) {
        catalog_finding(scan, found->problem, found->detail, found->word);
        return;
    }
    found->field.size = found->field.element_size * found->field.count;
    struct catalog_field *field = list_add(scan->work.arena, &entry->fields, sizeof *field);
    *field = found->field;
}

static void refuse_type(struct catalog_scan *scan, struct catalog_span span, bool known)
{
    const struct catalog_source *source = &scan->source;
    const char *problem = word_problem(source, span.start);
    const char *rule = problem != NULL ? problem : known ? "declarator-form" : "not-fixed-width";
    struct text field = known ? text_of("") : last_name(source, span);
    catalog_finding(scan, rule, field, source->tokens[span.start].text);
}

static void read_declarators(struct catalog_scan *scan, struct catalog_span span, struct catalog_entry *entry, size_t element_size)
{
    const struct text element = scan->source.tokens[span.start].text;
    struct list parts = {NULL, 0, 0};
    catalog_split(scan, (struct catalog_span){span.start + 1, span.end}, ",", &parts);
    const struct catalog_span *spans = parts.items;
    for (size_t i = 0; i < parts.count; i++) {
        struct declarator found = {{{"", 0}, element, element, element_size, element_size, 1, 0, 0, false, false, false}, NULL, {"", 0}, {"", 0}};
        read_declarator(scan, spans[i], &found);
        keep_declarator(scan, entry, &found);
    }
}

static void read_declaration(struct catalog_scan *scan, struct catalog_span span, struct catalog_entry *entry)
{
    const struct catalog_source *source = &scan->source;
    size_t element_size = 0;
    bool assertion = catalog_token_is(source, span.start, "_Static_assert") || catalog_token_is(source, span.start, "static_assert");
    if (assertion || span.start == span.end || catalog_record_declaration(scan, span, entry)) {
        return;
    }
    bool known = catalog_token_kind_is(source, span.start, CATALOG_NAME) && catalog_element_size(source->tokens[span.start].text, &element_size);
    if (!known || span.end == span.start + 1) {
        refuse_type(scan, span, known);
        return;
    }
    read_declarators(scan, span, entry, element_size);
}

void catalog_fields_read(struct catalog_scan *scan, const struct catalog_layout *layout, struct catalog_entry *entry)
{
    if (layout->is_union || layout->has_attribute) {
        catalog_finding(scan, layout->is_union ? "union" : "attribute", text_of(""), layout->name);
        return;
    }
    struct list parts = {NULL, 0, 0};
    catalog_split(scan, (struct catalog_span){layout->body, layout->end}, ";", &parts);
    const struct catalog_span *spans = parts.items;
    for (size_t i = 0; i < parts.count; i++) {
        read_declaration(scan, spans[i], entry);
    }
}
