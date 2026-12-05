#define _POSIX_C_SOURCE 200809L

#include "verdict_copy.h"

#include "ascii_text.h"
#include "buffer.h"
#include "directory.h"
#include "files.h"
#include "json_write.h"
#include "native_text.h"
#include "sha256.h"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { LINK_CAPACITY = 4096, LONGEST_SALT = 128 };

static struct json_value *digest_of(struct arena *arena, struct text bytes)
{
    struct buffer out;
    buffer_start(&out, arena);
    sha256_hex(&out, bytes);
    return json_string(arena, buffer_text(&out));
}

bool verdict_copy_file(struct pyaccess access, struct copied_file file, struct json_value **digest)
{
    struct text bytes;
    struct failure unreadable;
    failure_clear(&unreadable);
    *digest = json_new(access.arena, JSON_NULL);
    if (path_is_link(file.source) || !file_is_regular(file.source) || !file_read(access.arena, file.source, &bytes, &unreadable)) {
        return true;
    }
    *digest = digest_of(access.arena, bytes);
    return files_make_directories(access.arena, path_parent(access.arena, file.destination), true, access.failure) &&
           files_create(access.arena, file.destination, bytes, access.failure);
}

static bool copy_link(struct pyaccess access, struct copied_file file, struct json_value *entry)
{
    char *target = arena_allocate(access.arena, LINK_CAPACITY);
    ssize_t length = readlink(file.source, target, LINK_CAPACITY);
    if (length < 0 || length == LINK_CAPACITY) {
        file_os_error(access.arena, length < 0 ? errno : ENAMETOOLONG, file.source, access.failure);
        return files_failed_as_bytes(access.arena, file.source, access.failure);
    }
    target[length] = '\0';
    if (symlink(target, file.destination) != 0) {
        return file_os_error(access.arena, errno, file.destination, access.failure);
    }
    json_append(access.arena, entry, json_literal(access.arena, "symlink"));
    json_append(access.arena, entry, digest_of(access.arena, text_of(target)));
    return true;
}

static bool copy_entry(struct pyaccess access, struct copied_file file, struct json_value *entry)
{
    struct text bytes = text_of("");
    mode_t type = 0;
    if (!files_look(access.arena, file.source, &type, access.failure)) {
        return files_failed_as_bytes(access.arena, file.source, access.failure);
    }
    if (S_ISLNK(type)) {
        return copy_link(access, file, entry);
    }
    bool regular = S_ISREG(type);
    json_append(access.arena, entry, json_literal(access.arena, regular ? "file" : "other"));
    if (regular && !file_read(access.arena, file.source, &bytes, access.failure)) {
        return files_failed_as_bytes(access.arena, file.source, access.failure);
    }
    if (regular ? !files_create(access.arena, file.destination, bytes, access.failure)
                : !files_make_directory(access.arena, file.destination, access.failure)) {
        return files_failed_as_bytes(access.arena, file.destination, access.failure);
    }
    json_append(access.arena, entry, digest_of(access.arena, bytes));
    return true;
}

static bool copy_entries(struct pyaccess access, struct copied_file directory, struct json_value *entries)
{
    struct directory_listing listing;
    if (!directory_list(access.arena, directory.source, &listing, access.failure)) {
        return files_failed_as_bytes(access.arena, directory.source, access.failure);
    }
    for (size_t i = 0; i < listing.count; i++) {
        const char *name = arena_copy(access.arena, listing.names[i].bytes, listing.names[i].length);
        struct copied_file file = {directory_join(access.arena, directory.source, listing.names[i]),
                                   directory_join(access.arena, directory.destination, listing.names[i])};
        struct json_value *entry = json_new(access.arena, JSON_ARRAY);
        json_append(access.arena, entry, json_string(access.arena, native_text_decode(access.arena, name)));
        json_append(access.arena, entries, entry);
        if (!copy_entry(access, file, entry)) {
            return false;
        }
    }
    return true;
}

bool verdict_copy_approvals(struct pyaccess access, struct copied_file directory, struct json_value **digest)
{
    struct json_value *entries = json_new(access.arena, JSON_ARRAY);
    struct text bytes;
    mode_t type = 0;
    *digest = json_new(access.arena, JSON_NULL);
    if (directory.source != NULL && !files_look_behind(access.arena, directory.source, &type, access.failure)) {
        return false;
    }
    if (!S_ISDIR(type)) {
        return true;
    }
    if (!files_make_directories(access.arena, directory.destination, false, access.failure) || !copy_entries(access, directory, entries) ||
        !json_canonical_bytes(access.arena, entries, &bytes, access.failure)) {
        return false;
    }
    *digest = digest_of(access.arena, bytes);
    return true;
}

static bool refuse_source(struct pyaccess access, const char *before, const char *source, const char *after)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, before);
    buffer_add_text(&message, native_text_decode(access.arena, source));
    buffer_add_string(&message, after);
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

static int hex_digit(char byte)
{
    return byte >= '0' && byte <= '9' ? byte - '0' : byte >= 'a' && byte <= 'f' ? byte - 'a' + 10 : -1;
}

static bool add_salt_bytes(struct buffer *salt, struct text digits)
{
    for (size_t i = 0; i + 1 < digits.length; i += 2) {
        int high = hex_digit(digits.bytes[i]);
        int low = hex_digit(digits.bytes[i + 1]);
        if (high < 0 || low < 0) {
            return false;
        }
        buffer_add_byte(salt, (char)(unsigned char)(high * 16 + low));
    }
    return digits.length % 2 == 0 && digits.length <= LONGEST_SALT;
}

static bool read_salt(struct pyaccess access, const char *source, struct text *digits, struct buffer *salt)
{
    struct failure inner;
    failure_clear(&inner);
    if (!file_read(access.arena, source, digits, access.failure)) {
        return false;
    }
    if (!ascii_require((struct pyaccess){access.arena, &inner}, *digits)) {
        struct buffer after;
        buffer_start(&after, access.arena);
        buffer_add_string(&after, " is not ASCII: ");
        buffer_add_text(&after, inner.message);
        return refuse_source(access, "", source, after.bytes);
    }
    digits->length -= digits->length > 0 && digits->bytes[digits->length - 1] == '\n' ? 1 : 0;
    buffer_start(salt, access.arena);
    buffer_add_string(salt, "");
    return add_salt_bytes(salt, *digits) || refuse_source(access, "sim: ", source, ": a salt is lowercase hex of at most 64 bytes");
}

bool verdict_copy_salt(struct pyaccess access, const char *hidden, struct copied_file file, struct json_value **digest)
{
    struct text digits;
    struct buffer salt;
    const char *source = hidden != NULL ? hidden : file.source;
    *digest = json_new(access.arena, JSON_NULL);
    if (hidden != NULL && (path_is_link(hidden) || !file_is_regular(hidden))) {
        return refuse_source(access, "--sim-salt ", hidden, " is not a regular file");
    }
    if (!file_is_regular(source)) {
        return true;
    }
    if (!read_salt(access, source, &digits, &salt)) {
        return false;
    }
    struct buffer line;
    buffer_start(&line, access.arena);
    buffer_add_text(&line, digits);
    buffer_add_byte(&line, '\n');
    *digest = digest_of(access.arena, buffer_text(&salt));
    return files_create(access.arena, file.destination, buffer_text(&line), access.failure);
}
