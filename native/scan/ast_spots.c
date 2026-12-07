#include "ast_spots.h"

#include "pyrepr.h"

const struct json_value *last_member(const struct json_value *object, const char *key)
{
    for (size_t i = object->count; i > 0; i--) {
        if (text_is(object->members[i - 1].key, key)) {
            return object->members[i - 1].value;
        }
    }
    return NULL;
}

bool fail_shape(struct work work, const char *field)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "the dump has an unexpected kind of value in ");
    buffer_add_string(&message, field);
    return work_fail(work, "TypeError", &message);
}

static bool fail_offset(struct ast *ast, const struct json_value *offset)
{
    struct buffer message;
    buffer_start(&message, ast->files->work.arena);
    buffer_add_string(&message, "offset ");
    pystr_value(&message, offset);
    buffer_add_string(&message, " is outside a file of ");
    buffer_add_unsigned(&message, ast->current->source.data.length);
    buffer_add_string(&message, " bytes");
    return work_fail(ast->files->work, "ScanError", &message);
}

static bool check_line(struct ast *ast, const struct json_value *line, const struct point *point, const struct json_value *offset)
{
    if (line == NULL || json_number_equals(line, point->line)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, ast->files->work.arena);
    buffer_add_text(&message, ast->current->path);
    buffer_add_string(&message, ": the dump says line ");
    pystr_value(&message, line);
    buffer_add_string(&message, " for offset ");
    pystr_value(&message, offset);
    buffer_add_string(&message, ", the file says ");
    buffer_add_signed(&message, point->line);
    return work_fail(ast->files->work, "ScanError", &message);
}

static void find_line(struct ast *ast, const struct json_value *location, const struct json_value *offset, struct point *point)
{
    if (offset->kind != JSON_INTEGER) {
        fail_shape(ast->files->work, "offset");
        return;
    }
    if (!unit_files_read(ast->files, ast->current)) {
        return;
    }
    bool inside = offset->digits.length == 0 && offset->integer >= 0 &&
                  (unsigned long long)offset->integer <= ast->current->source.data.length;
    if (!inside) {
        fail_offset(ast, offset);
        return;
    }
    point->offset = (size_t)offset->integer;
    point->line = source_line(&ast->current->source, point->offset);
    check_line(ast, last_member(location, "line"), point, offset);
}

static bool enter_file(struct ast *ast, const struct json_value *location)
{
    const struct json_value *file = location->kind == JSON_OBJECT ? last_member(location, "file") : NULL;
    if (location->kind != JSON_OBJECT || (file != NULL && file->kind != JSON_STRING)) {
        return fail_shape(ast->files->work, "a location");
    }
    ast->current = file == NULL ? ast->current : unit_files_find(ast->files, file->string);
    ast->current->located = true;
    return true;
}

static struct point read_point(struct ast *ast, const struct json_value *location)
{
    struct point point = {NULL, NO_LINE, 0, 0};
    if (!enter_file(ast, location)) {
        return point;
    }
    const struct json_value *offset = last_member(location, "offset");
    const struct json_value *length = last_member(location, "tokLen");
    if (length != NULL && length->kind == JSON_INTEGER && length->integer > 0) {
        point.length = (size_t)length->integer;
    }
    if (offset == NULL || offset->kind == JSON_NULL) {
        return point;
    }
    point.file = ast->current;
    if (!ast->current->compiler) {
        find_line(ast, location, offset, &point);
    }
    return point;
}

struct spot spot_read(struct ast *ast, const struct json_value *location)
{
    struct spot spot = {false, false, {NULL, NO_LINE, 0, 0}, {NULL, NO_LINE, 0, 0}};
    if (location == NULL || location->kind != JSON_OBJECT || location->count == 0) {
        return spot;
    }
    const struct json_value *spelling = last_member(location, "spellingLoc");
    const struct json_value *expansion = last_member(location, "expansionLoc");
    spot.macro = spelling != NULL || expansion != NULL;
    if (!spot.macro) {
        spot.spelling = read_point(ast, location);
        spot.expansion = spot.spelling;
        spot.present = spot.spelling.file != NULL;
        return spot;
    }
    spot.present = true;
    spot.spelling = spelling == NULL ? spot.spelling : read_point(ast, spelling);
    spot.expansion = expansion == NULL ? spot.expansion : read_point(ast, expansion);
    spot.expansion = spot.expansion.file == NULL ? spot.spelling : spot.expansion;
    return spot;
}
