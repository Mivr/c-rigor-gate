#include "catalog.h"

#include <stdint.h>
#include <string.h>

struct list_read {
    struct catalog_reader *reader;
    size_t pointer;
    enum catalog_object_kind list_kind;
    enum catalog_object_kind item_kind;
};

static struct catalog_book *new_book(struct catalog_scan *scan, const struct catalog_object *object)
{
    struct catalog_book *book = arena_allocate(scan->work.arena, sizeof *book);
    memset(book, 0, sizeof *book);
    book->object = object;
    book->name = text_of("");
    book->clean = true;
    return book;
}

static const struct catalog_object **read_items(struct list_read *job, size_t *count)
{
    struct catalog_scan *scan = job->reader->scan;
    const struct catalog_object *list = NULL;
    const struct catalog_object **items = NULL;
    struct list elements = {NULL, 0, 0};
    *count = 0;
    if (catalog_read_pointer(job->reader, job->pointer, job->list_kind, &list) && list != NULL) {
        catalog_split_list(scan->work.arena, &scan->units[list->unit].source, list->body, &elements);
        items = arena_allocate(scan->work.arena, (elements.count + 1) * sizeof *items);
        const struct catalog_span *spans = elements.items;
        for (size_t i = 0; i < elements.count; i++) {
            items[i] = NULL;
            catalog_reference((struct catalog_place){scan, list->unit, spans[i]}, job->item_kind, &items[i]);
        }
        *count = elements.count;
        catalog_check_array(scan, list, elements.count);
    }
    catalog_read_count(job->reader, job->pointer + 1, list, *count);
    return items;
}

static struct catalog_book *read_book(struct catalog_scan *scan, const struct catalog_object *object, bool listed);

static void read_libraries(struct catalog_reader *reader, struct catalog_book *book, bool listed)
{
    struct list_read job = {reader, BOOK_LIBRARIES, OBJECT_LIBRARIES, OBJECT_CATALOG};
    const struct catalog_object **items = read_items(&job, &book->library_count);
    book->libraries = arena_allocate(reader->scan->work.arena, (book->library_count + 1) * sizeof *book->libraries);
    for (size_t i = 0; i < book->library_count; i++) {
        book->libraries[i] = items[i] == NULL || listed ? NULL : read_book(reader->scan, items[i], true);
        book->clean = book->clean && book->libraries[i] != NULL;
    }
}

static void read_entries(struct catalog_reader *reader, struct catalog_book *book, bool listed)
{
    struct catalog_scan *scan = reader->scan;
    struct list_read job = {reader, BOOK_ENTRIES, OBJECT_ENTRIES, OBJECT_ENTRY};
    const struct catalog_object **items = read_items(&job, &book->count);
    book->entries = arena_allocate(scan->work.arena, (book->count + 1) * sizeof *book->entries);
    for (size_t i = 0; i < book->count; i++) {
        scan->current_index = listed ? SIZE_MAX : i;
        scan->current = (struct text){"", 0};
        book->entries[i] = items[i] == NULL ? NULL : catalog_entry_read(scan, items[i]);
        book->clean = book->clean && book->entries[i] != NULL;
    }
    scan->current_index = SIZE_MAX;
    scan->current = (struct text){"", 0};
}

static void check_listed(struct catalog_scan *scan, const struct catalog_book *library)
{
    if (library->scope != CATALOG_SCOPE_LIBRARY || library->library_count > 0) {
        catalog_finding(scan, "library", text_of(""), library->name);
    }
}

static struct catalog_book *read_book(struct catalog_scan *scan, const struct catalog_object *object, bool listed)
{
    struct catalog_book *book = new_book(scan, object);
    struct catalog_reader reader = {scan, object, 0, {{0, 0}}, {false}};
    size_t before = scan->findings->count;
    catalog_check_contract(scan, object->unit);
    catalog_check_array(scan, object, 0);
    if (!catalog_reader_open(&reader, object->body) || !catalog_read_string(&reader, BOOK_NAME, &book->name)) {
        book->clean = false;
        return book;
    }
    catalog_read_unsigned(&reader, BOOK_SCOPE, &book->scope);
    read_libraries(&reader, book, listed);
    read_entries(&reader, book, listed);
    if (listed) {
        check_listed(scan, book);
    }
    book->clean = book->clean && scan->findings->count == before;
    catalog_book_rules(scan, book, listed);
    return book;
}

static bool is_named(struct catalog_scan *scan, const struct catalog_object *object, struct text name)
{
    struct json_value *findings = scan->findings;
    struct catalog_reader reader = {scan, object, 0, {{0, 0}}, {false}};
    struct text found = {"", 0};
    scan->findings = json_new(scan->work.arena, JSON_ARRAY);
    bool read = catalog_reader_open(&reader, object->body) && catalog_read_string(&reader, BOOK_NAME, &found);
    scan->findings = findings;
    return !read || text_equal(found, name);
}

void catalog_book_read(struct catalog_scan *scan, struct text name)
{
    const struct catalog_object *found = NULL;
    size_t count = 0;
    for (size_t unit = 0; unit < scan->unit_count; unit++) {
        const struct catalog_object *objects = scan->units[unit].objects.items;
        for (size_t i = 0; i < scan->units[unit].objects.count; i++) {
            bool match = objects[i].kind == OBJECT_CATALOG && is_named(scan, &objects[i], name);
            found = match ? &objects[i] : found;
            count += match ? 1 : 0;
        }
    }
    if (count != 1) {
        catalog_finding(scan, count == 0 ? "catalog-missing" : "catalog-twice", text_of(""), name);
        return;
    }
    scan->book = read_book(scan, found, false);
}
