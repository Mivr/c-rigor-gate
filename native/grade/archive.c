#include "archive.h"

#include "directory.h"
#include "file_io.h"
#include "layout_text.h"

#include <string.h>

enum { BLOCK = 512, NAME_FIELD = 100, NUMBER_FIELD = 8, SIZE_FIELD = 12, OCTAL_BITS = 3, FIRST_NAME = 0, MODE = 100, OWNER = 108, GROUP = 116 };
enum { SIZE = 124, TIME = 136, CHECKSUM = 148, KIND = 156, MAGIC = 257, MAGIC_LENGTH = 8, FILE_MODE = 0644, DIRECTORY_MODE = 0755, CHECKSUM_DIGITS = 7 };

static const unsigned long long largest_size = 077777777777ULL;

static void put_octal(char *field, size_t width, unsigned long long number)
{
    field[width - 1] = '\0';
    for (size_t i = width - 1; i > 0; i--) {
        field[i - 1] = (char)('0' + (number & 7));
        number >>= OCTAL_BITS;
    }
}

static void add_header(struct buffer *out, struct text name, char kind, size_t size)
{
    char *header = memset(buffer_reserve(out, BLOCK), 0, BLOCK);
    unsigned long long sum = 0;
    memcpy(header + FIRST_NAME, name.bytes, name.length < NAME_FIELD ? name.length : NAME_FIELD);
    put_octal(header + MODE, NUMBER_FIELD, kind == '5' ? DIRECTORY_MODE : FILE_MODE);
    put_octal(header + OWNER, NUMBER_FIELD, 0);
    put_octal(header + GROUP, NUMBER_FIELD, 0);
    put_octal(header + SIZE, SIZE_FIELD, size);
    put_octal(header + TIME, SIZE_FIELD, 0);
    header[KIND] = kind;
    memcpy(header + MAGIC, "ustar  ", MAGIC_LENGTH);
    memset(header + CHECKSUM, ' ', NUMBER_FIELD);
    for (size_t i = 0; i < BLOCK; i++) {
        sum += (unsigned char)header[i];
    }
    put_octal(header + CHECKSUM, CHECKSUM_DIGITS, sum);
    buffer_commit(out, BLOCK);
}

static void add_padded(struct buffer *out, struct text data)
{
    static const char zeros[BLOCK] = {0};
    size_t rest = data.length % BLOCK;
    buffer_add_text(out, data);
    buffer_add(out, zeros, rest == 0 ? 0 : BLOCK - rest);
}

static void add_entry(struct buffer *out, struct text name, char kind, struct text data)
{
    if (name.length > NAME_FIELD) {
        struct text terminated = {arena_copy(out->arena, name.bytes, name.length), name.length + 1};
        add_header(out, text_of("././@LongLink"), 'L', terminated.length);
        add_padded(out, terminated);
    }
    add_header(out, name, kind, data.length);
    add_padded(out, data);
}

void archive_start(struct archive *archive, struct arena *arena)
{
    buffer_start(&archive->bytes, arena);
}

bool archive_fits(size_t size)
{
    return (unsigned long long)size <= largest_size;
}

static bool refuse_large(struct arena *arena, struct text path, struct failure *failure)
{
    return failure_raise(failure, "InternalError", buffer_wrapped(arena, "a file of 8 GiB or more does not fit a tar header: ", path, ""));
}

bool archive_add_file(struct archive *archive, struct text path, struct text data, struct failure *failure)
{
    if (!archive_fits(data.length)) {
        return refuse_large(archive->bytes.arena, path, failure);
    }
    add_entry(&archive->bytes, path, '0', data);
    return true;
}

void archive_add_directory(struct archive *archive, struct text path)
{
    add_entry(&archive->bytes, buffer_wrapped(archive->bytes.arena, "", path, "/"), '5', text_of(""));
}

struct text archive_finish(struct archive *archive)
{
    static const char zeros[2 * BLOCK] = {0};
    buffer_add(&archive->bytes, zeros, sizeof zeros);
    return buffer_text(&archive->bytes);
}

static bool add_path(struct archive *archive, const char *root, struct text path, struct failure *failure);

static bool add_below(struct archive *archive, const char *root, struct text path, struct failure *failure)
{
    struct arena *arena = archive->bytes.arena;
    struct directory_listing listing;
    if (!directory_list(arena, directory_join(arena, root, path), &listing, failure)) {
        return false;
    }
    text_sort(listing.names, listing.count);
    if (path.length > 0) {
        archive_add_directory(archive, path);
    }
    for (size_t i = 0; i < listing.count; i++) {
        if (!add_path(archive, root, layout_join(arena, path, listing.names[i]), failure)) {
            return false;
        }
    }
    return true;
}

static bool add_path(struct archive *archive, const char *root, struct text path, struct failure *failure)
{
    struct arena *arena = archive->bytes.arena;
    const char *place = directory_join(arena, root, path);
    struct text data;
    if (path_is_link(place)) {
        return failure_raise(failure, "InternalError", buffer_wrapped(arena, "a link in an input: ", path, ""));
    }
    if (directory_exists(place)) {
        return add_below(archive, root, path, failure);
    }
    if (file_exceeds(place, (size_t)largest_size)) {
        return refuse_large(arena, path, failure);
    }
    return file_read(arena, place, &data, failure) && archive_add_file(archive, path, data, failure);
}

bool archive_add_tree(struct archive *archive, const char *directory, struct failure *failure)
{
    return add_below(archive, directory, text_of(""), failure);
}
