#define _POSIX_C_SOURCE 200809L

#include "realpath.h"

#include "buffer.h"
#include "file_io.h"
#include "look.h"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct seen_link {
    struct text path;
    bool resolved;
    struct text target;
};

struct resolver {
    struct arena *arena;
    struct failure *failure;
    struct seen_link *seen;
    size_t seen_count;
    size_t capacity;
};

static struct text joined(struct arena *arena, struct text head, struct text tail)
{
    if (tail.length > 0 && tail.bytes[0] == '/') {
        return tail;
    }
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_text(&out, head);
    if (head.length > 0 && head.bytes[head.length - 1] != '/') {
        buffer_add_byte(&out, '/');
    }
    buffer_add_text(&out, tail);
    return buffer_text(&out);
}

static struct text parent_of(struct text path, struct text *name)
{
    size_t cut = path.length;
    while (cut > 0 && path.bytes[cut - 1] != '/') {
        cut--;
    }
    name->bytes = path.bytes + cut;
    name->length = path.length - cut;
    struct text head = {path.bytes, cut};
    size_t slashes = 0;
    while (slashes < head.length && head.bytes[slashes] == '/') {
        slashes++;
    }
    while (slashes < head.length && head.length > 0 && head.bytes[head.length - 1] == '/') {
        head.length--;
    }
    return head;
}

static struct seen_link *seen_find(struct resolver *resolver, struct text path)
{
    for (size_t i = 0; i < resolver->seen_count; i++) {
        if (text_equal(resolver->seen[i].path, path)) {
            return &resolver->seen[i];
        }
    }
    return NULL;
}

static struct seen_link *seen_add(struct resolver *resolver, struct text path)
{
    if (resolver->seen_count == resolver->capacity) {
        size_t capacity = resolver->capacity * 2 + 8;
        struct seen_link *items = arena_allocate(resolver->arena, capacity * sizeof *items);
        if (resolver->seen_count > 0) {
            memcpy(items, resolver->seen, resolver->seen_count * sizeof *items);
        }
        resolver->seen = items;
        resolver->capacity = capacity;
    }
    struct seen_link *link = &resolver->seen[resolver->seen_count++];
    link->path = path;
    link->resolved = false;
    return link;
}

static bool is_link(struct resolver *resolver, struct text path, bool *link)
{
    struct stat status;
    if (memchr(path.bytes, '\0', path.length) != NULL) {
        return failure_raise(resolver->failure, "ValueError", text_of("lstat: embedded null character in path"));
    }
    const char *zero = arena_copy(resolver->arena, path.bytes, path.length);
    *link = look_at(zero, &status) && S_ISLNK(status.st_mode);
    return true;
}

static struct text read_link(struct resolver *resolver, struct text path)
{
    const char *zero = arena_copy(resolver->arena, path.bytes, path.length);
    struct buffer out;
    buffer_start(&out, resolver->arena);
    size_t capacity = 256;
    while (true) {
        char *target = buffer_reserve(&out, capacity);
        ssize_t length = readlink(zero, target, capacity);
        if (length < 0) {
            look_note(zero, errno);
            return text_of("");
        }
        if ((size_t)length < capacity) {
            buffer_commit(&out, (size_t)length);
            return buffer_text(&out);
        }
        capacity *= 2;
    }
}

struct walk {
    struct text path;
    struct text rest;
    bool complete;
};

static bool join_real(struct resolver *resolver, struct walk *walk);

static bool step_pardir(struct resolver *resolver, struct walk *walk)
{
    struct text name;
    if (walk->path.length == 0) {
        walk->path = text_of("..");
        return true;
    }
    walk->path = parent_of(walk->path, &name);
    if (text_is(name, "..")) {
        walk->path = joined(resolver->arena, joined(resolver->arena, walk->path, text_of("..")), text_of(".."));
    }
    return true;
}

static void give_up(struct resolver *resolver, struct walk *walk, struct text path)
{
    walk->path = joined(resolver->arena, path, walk->rest);
    walk->complete = false;
}

static bool revisit(struct resolver *resolver, struct walk *walk, const struct seen_link *link, struct text newpath)
{
    if (link->resolved) {
        walk->path = link->target;
    } else {
        give_up(resolver, walk, newpath);
    }
    return true;
}

static bool follow(struct resolver *resolver, struct walk *walk, struct text newpath)
{
    struct seen_link *link = seen_find(resolver, newpath);
    if (link != NULL) {
        return revisit(resolver, walk, link, newpath);
    }
    size_t index = resolver->seen_count;
    seen_add(resolver, newpath);
    struct walk inner = {walk->path, read_link(resolver, newpath), true};
    if (!join_real(resolver, &inner)) {
        return false;
    }
    walk->path = inner.path;
    if (!inner.complete) {
        give_up(resolver, walk, inner.path);
        return true;
    }
    resolver->seen[index].resolved = true;
    resolver->seen[index].target = inner.path;
    return true;
}

static bool component(struct resolver *resolver, struct walk *walk, struct text name)
{
    if (name.length == 0 || text_is(name, ".")) {
        return true;
    }
    if (text_is(name, "..")) {
        return step_pardir(resolver, walk);
    }
    struct text newpath = joined(resolver->arena, walk->path, name);
    bool link = false;
    if (!is_link(resolver, newpath, &link)) {
        return false;
    }
    if (!link) {
        walk->path = newpath;
        return true;
    }
    return follow(resolver, walk, newpath);
}

static bool join_real(struct resolver *resolver, struct walk *walk)
{
    if (walk->rest.length > 0 && walk->rest.bytes[0] == '/') {
        walk->rest.bytes++;
        walk->rest.length--;
        walk->path = text_of("/");
    }
    while (walk->rest.length > 0 && walk->complete) {
        const char *slash = memchr(walk->rest.bytes, '/', walk->rest.length);
        size_t cut = slash == NULL ? walk->rest.length : (size_t)(slash - walk->rest.bytes);
        struct text name = {walk->rest.bytes, cut};
        walk->rest.bytes += slash == NULL ? cut : cut + 1;
        walk->rest.length -= slash == NULL ? cut : cut + 1;
        if (!component(resolver, walk, name)) {
            return false;
        }
    }
    return true;
}

static size_t initial_slashes(struct text path)
{
    if (path.length == 0 || path.bytes[0] != '/') {
        return 0;
    }
    return path.length > 1 && path.bytes[1] == '/' && (path.length == 2 || path.bytes[2] != '/') ? 2 : 1;
}

static size_t add_part(struct text *parts, size_t count, struct text part, size_t initial)
{
    if (part.length == 0 || text_is(part, ".")) {
        return count;
    }
    bool keep = !text_is(part, "..") || (initial == 0 && count == 0) || (count > 0 && text_is(parts[count - 1], ".."));
    if (keep) {
        parts[count] = part;
        return count + 1;
    }
    return count > 0 ? count - 1 : 0;
}

static struct text normalized(struct arena *arena, struct text path)
{
    size_t initial = initial_slashes(path);
    struct text *parts = arena_allocate(arena, (path.length + 1) * sizeof *parts);
    size_t count = 0;
    size_t start = 0;
    while (start <= path.length) {
        const char *slash = start < path.length ? memchr(path.bytes + start, '/', path.length - start) : NULL;
        size_t end = slash == NULL ? path.length : (size_t)(slash - path.bytes);
        count = add_part(parts, count, (struct text){path.bytes + start, end - start}, initial);
        start = end + 1;
    }
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "//", initial);
    for (size_t i = 0; i < count; i++) {
        buffer_add_string(&out, i > 0 ? "/" : "");
        buffer_add_text(&out, parts[i]);
    }
    return out.length == 0 ? text_of(".") : buffer_text(&out);
}

bool python_realpath(struct arena *arena, struct text path, struct text *resolved, struct failure *failure)
{
    struct resolver resolver = {arena, failure, NULL, 0, 0};
    struct walk walk = {{"", 0}, path, true};
    if (!join_real(&resolver, &walk)) {
        return false;
    }
    if (walk.path.length == 0 || walk.path.bytes[0] != '/') {
        struct text directory;
        if (!file_current_directory(arena, &directory, failure)) {
            return false;
        }
        walk.path = joined(arena, directory, walk.path);
    }
    *resolved = normalized(arena, walk.path);
    return true;
}
