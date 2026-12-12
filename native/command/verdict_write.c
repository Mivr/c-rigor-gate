#include "verdict_write.h"

#include "directory.h"
#include "file_io.h"
#include "json_write.h"
#include "native_text.h"
#include "sha256.h"
#include "text_set.h"

#include <string.h>

enum { GATE_COLUMN = 14 };

static const char result_suffix[] = ".json";

static bool is_listed(const struct text_set *gates, struct text name)
{
    return text_set_has(gates, (struct text){name.bytes, name.length - strlen(result_suffix)});
}

static bool unlisted_results(struct pyaccess access, const char *directory, const struct gate_order *order, struct json_value **unlisted)
{
    struct directory_listing listing;
    struct text_set gates;
    text_set_build(access.arena, order->items, order->count, &gates);
    *unlisted = json_new(access.arena, JSON_ARRAY);
    if (!directory_list(access.arena, directory, &listing, access.failure)) {
        return false;
    }
    struct text *names = arena_allocate(access.arena, (listing.count + 1) * sizeof *names);
    size_t count = 0;
    for (size_t i = 0; i < listing.count; i++) {
        if (text_ends_with(listing.names[i], text_of(result_suffix)) && !is_listed(&gates, listing.names[i])) {
            names[count++] = native_text_decode(access.arena, arena_copy(access.arena, listing.names[i].bytes, listing.names[i].length));
        }
    }
    text_sort(names, count);
    for (size_t i = 0; i < count; i++) {
        json_append(access.arena, *unlisted, json_string(access.arena, names[i]));
    }
    return true;
}

static struct json_value *gate_metadata(struct arena *arena, const struct gate_documents *documents)
{
    struct json_value *metadata = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < documents->order->count; i++) {
        if (documents->items[i] != NULL) {
            json_put(arena, metadata, documents->order->items[i], json_get_literal(documents->items[i], "metadata"));
        }
    }
    return metadata;
}

static bool core_digest(struct pyaccess access, const struct json_value *core, struct json_value **digest)
{
    struct text bytes;
    struct buffer out;
    if (!json_canonical_bytes(access.arena, core, &bytes, access.failure)) {
        return false;
    }
    buffer_start(&out, access.arena);
    sha256_hex(&out, bytes);
    *digest = json_string(access.arena, buffer_text(&out));
    return true;
}

static struct json_value *metadata_of(struct arena *arena, const struct verdict_place *place, const struct gate_documents *documents)
{
    struct json_value *metadata = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, metadata, "gate_metadata", gate_metadata(arena, documents));
    json_put_literal(arena, metadata, "order_file", json_string(arena, native_text_decode(arena, place->order_file)));
    json_put_literal(arena, metadata, "results_dir", json_string(arena, native_text_decode(arena, place->results)));
    return metadata;
}

bool verdict_write(struct command *command, const struct verdict_place *place, const struct gate_documents *documents, struct json_value *core)
{
    struct pyaccess access = judge_access(&command->context);
    struct json_value *verdict = json_new(access.arena, JSON_OBJECT);
    struct json_value *metadata = metadata_of(access.arena, place, documents);
    struct json_value *unlisted = NULL;
    struct json_value *digest = NULL;
    struct text bytes;
    if (!unlisted_results(access, place->results, documents->order, &unlisted) || !core_digest(access, core, &digest)) {
        return false;
    }
    json_put_literal(access.arena, metadata, "unlisted_results", unlisted);
    json_put_literal(access.arena, verdict, "core", core);
    json_put_literal(access.arena, verdict, "core_sha256", digest);
    json_put_literal(access.arena, verdict, "metadata", metadata);
    if (!json_canonical_bytes(access.arena, verdict, &bytes, access.failure) || !file_write_atomic(access.arena, place->out, bytes, access.failure)) {
        return false;
    }
    if (place->written != NULL) {
        *place->written = bytes;
    }
    return true;
}

static bool print_gate(struct command *command, const struct json_value *entry)
{
    struct buffer line;
    struct text gate = json_get_literal(entry, "id")->string;
    command_message(command, &line);
    buffer_add_string(&line, "  ");
    buffer_add_text(&line, gate);
    for (size_t i = gate.length; i < GATE_COLUMN; i++) {
        buffer_add_byte(&line, ' ');
    }
    buffer_add_byte(&line, ' ');
    buffer_add_text(&line, json_get_literal(entry, "status")->string);
    return command_print(command, &line);
}

bool verdict_print(struct command *command, const struct json_value *core, const char *after)
{
    const struct json_value *gates = json_get_literal(core, "gates");
    for (size_t i = 0; i < gates->count; i++) {
        if (!print_gate(command, gates->items[i])) {
            return false;
        }
    }
    struct buffer line;
    command_message(command, &line);
    buffer_add_string(&line, "verdict: ");
    buffer_add_text(&line, json_get_literal(core, "overall")->string);
    buffer_add_string(&line, after);
    return command_print(command, &line);
}
