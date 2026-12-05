#include "fuzz.h"

#include "buffer.h"
#include "layout_text.h"
#include "pyrepr.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <string.h>

struct frame_where {
    struct text before;
    struct text path;
    struct text position;
};

struct text fuzz_prefix(struct text value, size_t characters)
{
    size_t offset = 0;
    for (size_t i = 0; i < characters && offset < value.length; i++) {
        size_t length = 1;
        utf8_decode(value, offset, &length);
        offset += length;
    }
    value.length = offset < value.length ? offset : value.length;
    return value;
}

static size_t skip_space(struct text line)
{
    size_t offset = 0;
    while (offset < line.length) {
        size_t length = 1;
        if (!unicode_is_space(utf8_decode(line, offset, &length))) {
            break;
        }
        offset += length;
    }
    return offset;
}

static size_t skip_run(struct text line, size_t offset, const char *alphabet)
{
    while (offset < line.length && line.bytes[offset] != '\0' && strchr(alphabet, line.bytes[offset]) != NULL) {
        offset++;
    }
    return offset;
}

static bool looking_at(struct text line, size_t offset, const char *literal)
{
    size_t length = strlen(literal);
    return offset + length <= line.length && memcmp(line.bytes + offset, literal, length) == 0;
}

static const char digits[] = "0123456789";
static const char alphanumerics[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

static bool frame_head(struct text line, size_t *offset)
{
    size_t cursor = skip_space(line);
    if (cursor == 0 || !looking_at(line, cursor, "#")) {
        return false;
    }
    size_t end = skip_run(line, cursor + 1, digits);
    if (end == cursor + 1 || !looking_at(line, end, " 0x")) {
        return false;
    }
    cursor = end + 3;
    end = skip_run(line, cursor, alphanumerics);
    if (end == cursor || !looking_at(line, end, " in ")) {
        return false;
    }
    *offset = end + 4;
    return true;
}

static struct text frame_function(struct text rest)
{
    size_t open = rest.length;
    for (size_t i = 0; i < rest.length; i++) {
        open = rest.bytes[i] == '(' ? i : open;
    }
    bool closed = rest.length > 0 && rest.bytes[rest.length - 1] == ')' && open < rest.length - 1;
    for (size_t i = open + 1; closed && i + 1 < rest.length; i++) {
        closed = rest.bytes[i] != ')';
    }
    if (closed && open >= 2 && rest.bytes[open - 1] == ' ') {
        rest.length = open - 1;
    }
    return rest;
}

static bool frame_of(struct text line, struct text *frame)
{
    size_t offset = 0;
    if (!frame_head(line, &offset) || offset >= line.length) {
        return false;
    }
    struct text rest = {line.bytes + offset, line.length - offset};
    *frame = frame_function(rest);
    return true;
}

static size_t digits_before(struct text text, size_t end)
{
    size_t start = end;
    while (start > 0 && text.bytes[start - 1] >= '0' && text.bytes[start - 1] <= '9') {
        start--;
    }
    return start;
}

static size_t position_start(struct text rest)
{
    size_t last = digits_before(rest, rest.length);
    if (last == rest.length || last == 0 || rest.bytes[last - 1] != ':') {
        return rest.length;
    }
    size_t first = last - 1 > 0 ? digits_before(rest, last - 1) : last - 1;
    if (first < last - 1 && first >= 2 && rest.bytes[first - 1] == ':') {
        return first - 1;
    }
    return last >= 2 ? last - 1 : rest.length;
}

static bool where_of(struct text text, struct frame_where *where)
{
    size_t space = text.length;
    for (size_t i = 0; i < text.length; i++) {
        space = text.bytes[i] == ' ' ? i : space;
    }
    size_t start = space == text.length ? 0 : space + 1;
    struct text rest = {text.bytes + start, text.length - start};
    size_t position = position_start(rest);
    if (position == rest.length) {
        return false;
    }
    where->before = (struct text){text.bytes, start};
    where->path = (struct text){rest.bytes, position};
    where->position = (struct text){rest.bytes + position, rest.length - position};
    return true;
}

static bool holds(const struct fuzz_run *run, struct text path)
{
    if (run->cell_is_root || text_equal(path, run->cell)) {
        return !run->cell_is_root;
    }
    return path.length > run->cell.length && memcmp(path.bytes, run->cell.bytes, run->cell.length) == 0 &&
           path.bytes[run->cell.length] == '/';
}

static bool refused_source(struct text normal)
{
    if (normal.length == 0 || text_is(normal, ".") || text_is(normal, "..") || looking_at(normal, 0, "../") ||
        looking_at(normal, 0, "/")) {
        return true;
    }
    return looking_at(normal, 0, "buck-out") && (normal.length == 8 || normal.bytes[8] == '/');
}

static bool relative(struct fuzz_run *run, struct text path, struct text *rest, struct buffer *refused)
{
    if (memchr(path.bytes, '\0', path.length) != NULL) {
        buffer_add_string(refused, "not a path: ");
        pyrepr_text(refused, path);
        return false;
    }
    size_t skip = path.length > run->cell.length ? run->cell.length + 1 : path.length;
    *rest = (struct text){path.bytes + skip, path.length - skip};
    struct text normal = rest->length == 0 ? *rest : layout_normpath(run->context->arena, *rest);
    if (!refused_source(normal)) {
        return true;
    }
    buffer_add_text(refused, path);
    buffer_add_string(refused, " is no source of the cell ");
    pyrepr_text(refused, run->cell);
    return false;
}

static void product_frame(struct fuzz_run *run, struct text frame, struct fuzz_result *result)
{
    struct frame_where where;
    struct text rest;
    struct buffer out;
    buffer_start(&out, run->context->arena);
    result->top_frame = fuzz_prefix(frame, FUZZ_FRAME_LIMIT);
    if (!where_of(frame, &where) || !holds(run, where.path)) {
        return;
    }
    if (!relative(run, where.path, &rest, &out)) {
        result->frame_refused = fuzz_prefix(buffer_text(&out), FUZZ_FRAME_LIMIT);
        return;
    }
    buffer_add_text(&out, where.before);
    buffer_add_text(&out, rest);
    buffer_add_text(&out, where.position);
    result->top_frame = fuzz_prefix(buffer_text(&out), FUZZ_FRAME_LIMIT);
}

bool fuzz_top_frame(struct fuzz_run *run, struct text report, struct fuzz_result *result)
{
    size_t start = 0;
    for (size_t i = 0; i <= report.length; i++) {
        if (i < report.length && report.bytes[i] != '\n') {
            continue;
        }
        struct text line = {report.bytes + start, i - start};
        struct text frame;
        start = i + 1;
        if (frame_of(line, &frame)) {
            product_frame(run, frame, result);
            return true;
        }
    }
    return true;
}
