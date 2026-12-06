#include "header_paths.h"

#include "layout_text.h"
#include "paths.h"
#include "pytext.h"

static const char tree_marker[] = "/buck-headers/";
static const char output_start[] = "buck-out/";

static struct text plain_path(struct arena *arena, struct text path)
{
    struct text normal = layout_normpath(arena, path);
    return text_starts_with(normal, text_of("./")) ? text_from(normal, 2) : normal;
}

static bool is_root_relative(const struct header_place *place, struct text path)
{
    bool everywhere = place->root.length == 0 || text_is(place->root, ".");
    return everywhere || path_is_under(path, place->root);
}

static struct text root_relative(const struct header_place *place, struct text path)
{
    bool everywhere = place->root.length == 0 || text_is(place->root, ".");
    return everywhere ? path : text_from(path, place->root.length + 1);
}

struct text header_reading(struct arena *arena, const struct header_place *place, struct text path)
{
    struct text normal = plain_path(arena, path);
    struct text marker = text_of(tree_marker);
    size_t last = normal.length;
    for (size_t found = text_find(normal, marker, 0); found < normal.length; found = text_find(normal, marker, found + 1)) {
        last = found;
    }
    if (last < normal.length) {
        return text_from(normal, last + marker.length);
    }
    return is_root_relative(place, normal) && !text_starts_with(normal, text_of(output_start)) ? root_relative(place, normal) : normal;
}

static bool is_product_tree(struct arena *arena, const struct header_place *place, struct text path)
{
    struct list parts = pytext_split_on(arena, path, '/');
    bool kind = parts.count > 3 && (text_is(list_text(&parts, 2), "gen") || text_is(list_text(&parts, 2), "art"));
    return kind && text_equal(list_text(&parts, 3), place->cell) && text_contains(path, tree_marker);
}

bool header_is_product(struct arena *arena, const struct header_place *place, struct text path)
{
    struct text normal = plain_path(arena, path);
    if (normal.length == 0 || normal.bytes[0] == '/') {
        return false;
    }
    if (text_starts_with(normal, text_of(output_start))) {
        return is_product_tree(arena, place, normal);
    }
    return is_root_relative(place, normal);
}

static size_t word_end(struct text rule, size_t start, struct buffer *word)
{
    size_t place = start;
    while (place < rule.length && rule.bytes[place] != ' ' && rule.bytes[place] != '\n' && rule.bytes[place] != '\t') {
        bool escaped = rule.bytes[place] == '\\' && place + 1 < rule.length && rule.bytes[place + 1] == ' ';
        place += escaped ? 1 : 0;
        buffer_add_byte(word, rule.bytes[place]);
        place++;
    }
    return place;
}

struct list header_dependencies(struct arena *arena, struct text rule)
{
    struct list found = {NULL, 0, 0};
    size_t place = text_find(rule, text_of(": "), 0);
    place = place < rule.length ? place + 2 : rule.length;
    while (place < rule.length) {
        struct buffer word;
        buffer_start(&word, arena);
        bool joined = rule.bytes[place] == '\\' && place + 1 < rule.length && rule.bytes[place + 1] == '\n';
        size_t next = joined || rule.bytes[place] == ' ' || rule.bytes[place] == '\n' || rule.bytes[place] == '\t' ? place + 1 : word_end(rule, place, &word);
        if (buffer_text(&word).length > 0) {
            list_add_text(arena, &found, buffer_text(&word));
        }
        place = next;
    }
    return found;
}
