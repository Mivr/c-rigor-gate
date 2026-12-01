#include "baselines_snapshot.h"

#include "directory.h"
#include "files.h"
#include "json_write.h"
#include "native_text.h"
#include "sha256.h"
#include "utf8.h"

#include <string.h>
#include <sys/stat.h>

struct snapshot {
    struct pyaccess access;
    const char *source;
    const char *destination;
    struct json_value *bound;
};

static bool refuse_path(struct pyaccess access, const char *path, const char *after)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, "baselines: ");
    buffer_add_text(&message, native_text_decode(access.arena, path));
    buffer_add_string(&message, after);
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

static bool require_directory(struct pyaccess access, const char *path)
{
    mode_t type = 0;
    return files_look(access.arena, path, &type, access.failure) && (S_ISDIR(type) || refuse_path(access, path, " is not a directory"));
}

static bool read_regular(struct pyaccess access, const char *path, struct text *bytes)
{
    mode_t type = 0;
    if (!files_look(access.arena, path, &type, access.failure) || (!S_ISREG(type) && !refuse_path(access, path, " is not a regular file"))) {
        return false;
    }
    return file_read(access.arena, path, bytes, access.failure);
}

static bool require_text(struct pyaccess access, struct text bytes, struct text where)
{
    struct failure ignored;
    failure_clear(&ignored);
    if (utf8_require_valid(access.arena, bytes, &ignored)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_text(&message, where);
    buffer_add_string(&message, ": not UTF-8");
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

static struct text digest_of(struct arena *arena, struct text bytes)
{
    struct buffer digest;
    buffer_start(&digest, arena);
    sha256_hex(&digest, bytes);
    return buffer_text(&digest);
}

static struct text without_suffix(struct text name, const char *suffix)
{
    return text_ends_with(name, text_of(suffix)) ? (struct text){name.bytes, name.length - strlen(suffix)} : text_of("");
}

static struct text shown_name(struct arena *arena, struct text name)
{
    return native_text_decode(arena, arena_copy(arena, name.bytes, name.length));
}

static void bind(const struct snapshot *snapshot, struct text name, struct json_value *bytes)
{
    struct arena *arena = snapshot->access.arena;
    struct json_value *pair = json_new(arena, JSON_ARRAY);
    json_append(arena, pair, json_string(arena, shown_name(arena, name)));
    json_append(arena, pair, bytes);
    json_append(arena, snapshot->bound, pair);
}

static bool copy_file(const struct snapshot *snapshot, struct text name, struct text *bytes)
{
    struct pyaccess access = snapshot->access;
    return read_regular(access, directory_join(access.arena, snapshot->source, name), bytes) &&
           (snapshot->destination == NULL ||
            files_create(access.arena, directory_join(access.arena, snapshot->destination, name), *bytes, access.failure));
}

static bool refuse_version(const struct snapshot *snapshot, struct text name)
{
    return refuse_path(snapshot->access, directory_join(snapshot->access.arena, snapshot->source, name),
                       " is not a version named <sha256 of its bytes>.toml");
}

static bool take_version(const struct snapshot *snapshot, struct text check, struct text name)
{
    struct pyaccess access = snapshot->access;
    struct text stem = without_suffix(name, baselines_suffix);
    struct text bytes;
    if (!baselines_is_sha256(stem)) {
        return refuse_version(snapshot, name);
    }
    if (!copy_file(snapshot, name, &bytes)) {
        return false;
    }
    if (!text_equal(digest_of(access.arena, bytes), stem)) {
        return refuse_version(snapshot, name);
    }
    struct baseline ignored;
    struct baseline_source source = {check, bytes, native_text_decode(access.arena, directory_join(access.arena, snapshot->source, name))};
    bind(snapshot, name, json_string(access.arena, stem));
    return require_text(access, bytes, name) && baselines_parse(access, &source, &ignored);
}

static struct snapshot below(const struct snapshot *above, struct text name)
{
    struct arena *arena = above->access.arena;
    const char *destination = above->destination == NULL ? NULL : directory_join(arena, above->destination, name);
    return (struct snapshot){above->access, directory_join(arena, above->source, name), destination, json_new(arena, JSON_ARRAY)};
}

static bool take_versions(const struct snapshot *snapshot, struct text name)
{
    struct pyaccess access = snapshot->access;
    struct text check = without_suffix(name, baselines_versions_suffix);
    struct snapshot inner = below(snapshot, name);
    struct directory_listing listing;
    if (!baselines_require_check(access, shown_name(access.arena, check)) || !require_directory(access, inner.source) ||
        (inner.destination != NULL && !files_make_directory(access.arena, inner.destination, access.failure)) ||
        !directory_list(access.arena, inner.source, &listing, access.failure)) {
        return false;
    }
    for (size_t i = 0; i < listing.count; i++) {
        if (!take_version(&inner, check, listing.names[i])) {
            return false;
        }
    }
    bind(snapshot, name, inner.bound);
    return true;
}

static bool take_current(const struct snapshot *snapshot, struct text name)
{
    struct pyaccess access = snapshot->access;
    struct text bytes;
    struct text where = native_text_decode(access.arena, directory_join(access.arena, snapshot->source, name));
    if (!copy_file(snapshot, name, &bytes) || !require_text(access, bytes, shown_name(access.arena, name))) {
        return false;
    }
    struct baseline ignored;
    struct baseline_source source = {shown_name(access.arena, without_suffix(name, baselines_suffix)), bytes, where};
    bind(snapshot, name, json_string(access.arena, digest_of(access.arena, bytes)));
    return baselines_parse(access, &source, &ignored);
}

static bool take_name(const struct snapshot *snapshot, struct text name)
{
    if (text_ends_with(name, text_of(baselines_versions_suffix))) {
        return take_versions(snapshot, name);
    }
    if (text_ends_with(name, text_of(baselines_suffix))) {
        return take_current(snapshot, name);
    }
    return refuse_path(snapshot->access, directory_join(snapshot->access.arena, snapshot->source, name),
                       " is neither <check>.toml nor <check>.versions/");
}

static bool bound_digest(const struct snapshot *snapshot, struct text *digest)
{
    struct pyaccess access = snapshot->access;
    struct text bytes;
    if (!json_canonical_bytes(access.arena, snapshot->bound, &bytes, access.failure)) {
        return false;
    }
    *digest = digest_of(access.arena, bytes);
    return true;
}

static bool take_baselines(const struct snapshot *snapshot, struct text *digest)
{
    struct pyaccess access = snapshot->access;
    struct directory_listing listing;
    if ((snapshot->destination != NULL && !files_make_directories(access.arena, snapshot->destination, false, access.failure)) ||
        !directory_list(access.arena, snapshot->source, &listing, access.failure)) {
        return false;
    }
    for (size_t i = 0; i < listing.count; i++) {
        if (!take_name(snapshot, listing.names[i])) {
            return false;
        }
    }
    return bound_digest(snapshot, digest);
}

bool baselines_snapshot(struct pyaccess access, const char *product_directory, const char *destination, struct text *digest)
{
    const char *source = directory_join(access.arena, product_directory, text_of(baselines_directory));
    const struct snapshot snapshot = {access, source, destination, json_new(access.arena, JSON_ARRAY)};
    mode_t type = 0;
    *digest = text_of("");
    return files_look(access.arena, source, &type, access.failure) &&
           (type == 0 || (require_directory(access, source) && take_baselines(&snapshot, digest)));
}

static bool load_version(struct pyaccess access, const char *path, struct text check, struct baseline_version *version)
{
    struct text bytes;
    struct text name = text_after_last(text_of(path), '/');
    if (!read_regular(access, path, &bytes)) {
        return false;
    }
    version->digest = digest_of(access.arena, bytes);
    struct text shown = shown_name(access.arena, name);
    if (!text_equal(without_suffix(name, baselines_suffix), version->digest)) {
        struct buffer message;
        buffer_start(&message, access.arena);
        buffer_add_string(&message, "baselines: the version ");
        buffer_add_text(&message, shown);
        buffer_add_string(&message, " does not have the sha256 its name says");
        return pyaccess_raise(access, "InternalError", buffer_text(&message));
    }
    struct baseline_source source = {check, bytes, shown};
    return require_text(access, bytes, shown) && baselines_parse(access, &source, &version->entries);
}

static bool load_versions(struct pyaccess access, const char *folder, struct text check, struct baseline_versions *versions)
{
    struct directory_listing listing;
    if (!directory_list(access.arena, folder, &listing, access.failure)) {
        return false;
    }
    versions->items = arena_allocate(access.arena, (listing.count + 1) * sizeof *versions->items);
    for (size_t i = 0; i < listing.count; i++) {
        if (!load_version(access, directory_join(access.arena, folder, listing.names[i]), check, &versions->items[i])) {
            return false;
        }
        versions->count++;
    }
    return true;
}

static bool load_current(struct pyaccess access, const char *path, struct text check, struct baseline *listed)
{
    struct baseline_source source = {check, text_of(""), native_text_decode(access.arena, path)};
    return read_regular(access, path, &source.bytes) && require_text(access, source.bytes, source.where) &&
           baselines_parse(access, &source, listed);
}

bool baselines_load(struct pyaccess access, const char *directory, struct text check, struct baseline_versions *versions)
{
    const char *base = directory_join(access.arena, directory, check);
    const char *path = files_with_suffix(access.arena, base, baselines_suffix);
    const char *folder = files_with_suffix(access.arena, base, baselines_versions_suffix);
    *versions = (struct baseline_versions){false, {NULL, 0}, NULL, 0};
    mode_t current = 0;
    mode_t earlier = 0;
    if (!files_look_behind(access.arena, path, &current, access.failure) || !files_look_behind(access.arena, folder, &earlier, access.failure)) {
        return false;
    }
    if (!S_ISREG(current)) {
        return true;
    }
    versions->present = true;
    return load_current(access, path, check, &versions->listed) && (!S_ISDIR(earlier) || load_versions(access, folder, check, versions));
}
