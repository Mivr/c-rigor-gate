#include "catalog.h"

static bool is_word_start(char letter)
{
    return letter >= 'a' && letter <= 'z';
}

static bool is_word_rest(char letter)
{
    return is_word_start(letter) || (letter >= '0' && letter <= '9') || letter == '_';
}

bool catalog_name_form(struct text name, size_t *words)
{
    bool good = name.length > 0 && name.length <= CATALOG_NAME_LIMIT && name.bytes[name.length - 1] != '.';
    *words = 1;
    for (size_t i = 0; good && i < name.length; i++) {
        bool starts = i == 0 || name.bytes[i - 1] == '.';
        good = starts ? is_word_start(name.bytes[i]) : name.bytes[i] == '.' || is_word_rest(name.bytes[i]);
        *words += name.bytes[i] == '.' ? 1 : 0;
    }
    *words = good ? *words : 0;
    return good;
}

static void row_finding(struct catalog_scan *scan, const char *rule, const struct catalog_row *row, const char *detail)
{
    catalog_finding(scan, rule, row->name, text_of(detail));
}

static void match_leaf(struct catalog_scan *scan, const struct catalog_shape *shape, const struct catalog_row *row)
{
    const struct catalog_leaf *leaf = catalog_leaf_named(shape, row->member);
    if (leaf == NULL || !text_equal(leaf->path, row->member)) {
        row_finding(scan, "row-type", row, "the member is not a scalar of the struct");
        return;
    }
    if (!text_equal(row->name, row->member)) {
        row_finding(scan, "row-name", row, "the row's name is not its member");
    }
    if (row->scalar != leaf->scalar) {
        row_finding(scan, "row-type", row, catalog_scalar_name(leaf->scalar));
    }
    if (row->count != leaf->count) {
        row_finding(scan, "row-count", row, "the row's count is not the member's");
    }
}

static void match_order(struct catalog_scan *scan, const struct catalog_part *part)
{
    const struct catalog_leaf *leaves = part->shape->leaves.items;
    bool same = part->count == part->shape->leaves.count;
    for (size_t i = 0; same && i < part->count; i++) {
        same = text_equal(part->rows[i].member, leaves[i].path);
    }
    if (!same) {
        catalog_finding(scan, "row-missing", text_of(""), part->shape->type);
    }
}

static bool same_layout(struct catalog_scan *scan, const struct catalog_part *part)
{
    const struct catalog_source *source = &scan->units[part->unit].source;
    struct text first = catalog_span_text(scan->work.arena, source, part->rows[0].layout);
    for (size_t i = 1; i < part->count; i++) {
        if (!text_equal(first, catalog_span_text(scan->work.arena, source, part->rows[i].layout))) {
            catalog_finding(scan, "rows-struct", part->rows[i].name, first);
            return false;
        }
    }
    return first.length > 0;
}

static void check_names(struct catalog_scan *scan, const struct catalog_part *part, size_t index)
{
    const struct catalog_row *row = &part->rows[index];
    size_t words = 0;
    if (!catalog_name_form(row->name, &words)) {
        row_finding(scan, "field-name", row, "");
    }
    for (size_t earlier = 0; earlier < index; earlier++) {
        if (text_equal(part->rows[earlier].name, row->name)) {
            row_finding(scan, "field-twice", row, "");
        }
    }
}

static bool role_holds(const struct catalog_row *row, bool in_tail)
{
    bool small = row->scalar == SCALAR_U8 || row->scalar == SCALAR_U16 || row->scalar == SCALAR_U32;
    bool zero_capable = !catalog_scalar_signed(row->scalar) && row->scalar != SCALAR_CHAR;
    return row->role == ROLE_PLAIN || (row->role == ROLE_RESERVED && zero_capable) || (!in_tail && small && row->count == 1);
}

static void check_role(struct catalog_scan *scan, const struct catalog_row *row, bool in_tail)
{
    if (!role_holds(row, in_tail)) {
        row_finding(scan, "role", row, "");
    }
    if (row->role == ROLE_RESERVED && row->bounded) {
        row_finding(scan, "row-reserved-range", row, "");
    }
}

static void check_range(struct catalog_scan *scan, const struct catalog_row *row)
{
    struct catalog_number low;
    struct catalog_number high;
    catalog_scalar_bounds(row->scalar, &low, &high);
    bool inside = catalog_number_compare(row->low, low) >= 0 && catalog_number_compare(row->high, high) <= 0;
    if (row->bounded && (row->scalar == SCALAR_CHAR || catalog_number_compare(row->low, row->high) > 0 || !inside)) {
        row_finding(scan, "range", row, "");
    }
}

static void check_row(struct catalog_scan *scan, const struct catalog_part *part, size_t index, bool in_tail)
{
    const struct catalog_row *row = &part->rows[index];
    size_t bytes = catalog_scalar_bytes(row->scalar);
    check_names(scan, part, index);
    if (bytes == 0 || row->count == 0) {
        row_finding(scan, "scalar", row, "");
        return;
    }
    if (row->offset % bytes != 0) {
        row_finding(scan, "alignment", row, "");
    }
    check_role(scan, row, in_tail);
    check_range(scan, row);
}

static void check_cover(struct catalog_scan *scan, const struct catalog_part *part)
{
    unsigned long long next = 0;
    for (size_t i = 0; i < part->count; i++) {
        if (part->rows[i].offset != next) {
            row_finding(scan, "rows-cover", &part->rows[i], "");
            return;
        }
        next += catalog_scalar_bytes(part->rows[i].scalar) * part->rows[i].count;
    }
    if (next != part->bytes) {
        catalog_finding(scan, "rows-cover", text_of(""), text_of("the rows end before the struct"));
    }
}

void catalog_part_check(struct catalog_scan *scan, struct catalog_part *part, bool in_tail)
{
    if (part->count > CATALOG_FIELD_LIMIT) {
        catalog_finding(scan, "too-many-fields", text_of(""), text_of(""));
    }
    for (size_t i = 0; i < part->count; i++) {
        check_row(scan, part, i, in_tail);
    }
    if (part->count == 0 || !same_layout(scan, part)) {
        return;
    }
    part->shape = catalog_shape_of(scan, part->unit, part->rows[0].layout);
    if (part->shape == NULL) {
        return;
    }
    part->bytes = part->shape->size;
    catalog_check_shape(scan, part->shape);
    for (size_t i = 0; i < part->count; i++) {
        match_leaf(scan, part->shape, &part->rows[i]);
    }
    match_order(scan, part);
    check_cover(scan, part);
}
