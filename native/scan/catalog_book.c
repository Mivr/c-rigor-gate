#include "catalog.h"

#include <stdint.h>
#include <string.h>

enum book_form { FORM_NONE, FORM_RUNTIME, FORM_SUBSYSTEM, FORM_FOREIGN, FORM_LIBRARY };

static enum book_form form_of(unsigned long long scope)
{
    if (scope == 0) {
        return FORM_RUNTIME;
    }
    if (scope <= CATALOG_SCOPE_LAST_SUBSYSTEM) {
        return FORM_SUBSYSTEM;
    }
    return scope == CATALOG_SCOPE_FOREIGN ? FORM_FOREIGN : scope == CATALOG_SCOPE_LIBRARY ? FORM_LIBRARY : FORM_NONE;
}

static struct text first_word(struct text name)
{
    size_t end = 0;
    while (end < name.length && name.bytes[end] != '.') {
        end++;
    }
    return (struct text){name.bytes, end};
}

static struct text prefix_of(const struct catalog_book *book)
{
    enum book_form form = form_of(book->scope);
    struct text first = first_word(book->name);
    bool second = form == FORM_SUBSYSTEM || form == FORM_FOREIGN;
    return second && first.length < book->name.length ? (struct text){book->name.bytes + first.length + 1, book->name.length - first.length - 1} : first;
}

static void book_rule(struct catalog_scan *scan, const char *rule, const struct catalog_book *book)
{
    catalog_finding(scan, rule, text_of(""), book->name);
}

static bool name_holds(const struct catalog_book *book, enum book_form form)
{
    size_t words = 0;
    bool formed = catalog_name_form(book->name, &words);
    if (form == FORM_RUNTIME) {
        return text_is(book->name, "rt");
    }
    if (form == FORM_LIBRARY) {
        return formed && words == 1;
    }
    return formed && words == 2 && (form == FORM_SUBSYSTEM || text_is(prefix_of(book), "foreign"));
}

static void frame_rules(struct catalog_scan *scan, const struct catalog_book *book)
{
    enum book_form form = form_of(book->scope);
    if (form == FORM_NONE) {
        book_rule(scan, "catalog-scope", book);
    }
    if (form != FORM_NONE && !name_holds(book, form)) {
        book_rule(scan, "catalog-name", book);
    }
    if (book->count == 0 || book->count > CATALOG_ENTRY_LIMIT) {
        book_rule(scan, "entry-count", book);
    }
    if (book->library_count > CATALOG_LIBRARY_LIMIT || (form != FORM_SUBSYSTEM && book->library_count > 0)) {
        book_rule(scan, "library", book);
    }
}

static bool listed_by_library(const struct catalog_book *book, const struct catalog_entry *entry)
{
    for (size_t i = 0; i < book->library_count; i++) {
        const struct catalog_book *library = book->libraries[i];
        for (size_t j = 0; library != NULL && j < library->count; j++) {
            if (library->entries[j] == entry) {
                return true;
            }
        }
    }
    return false;
}

static void twice_rule(struct catalog_scan *scan, const struct catalog_book *book, size_t index)
{
    const struct catalog_entry *entry = book->entries[index];
    for (size_t earlier = 0; earlier < index && book->count <= CATALOG_ENTRY_LIMIT; earlier++) {
        if (book->entries[earlier] != NULL && text_equal(book->entries[earlier]->name, entry->name)) {
            catalog_finding(scan, "entry-twice", text_of(""), entry->name);
            return;
        }
    }
}

static bool is_borrowed_badly(const struct catalog_book *book, const struct catalog_entry *entry, enum book_form form)
{
    return form == FORM_LIBRARY || (form == FORM_SUBSYSTEM && !listed_by_library(book, entry));
}

static void place_rules(struct catalog_scan *scan, const struct catalog_book *book, size_t index)
{
    const struct catalog_entry *entry = book->entries[index];
    enum book_form form = form_of(book->scope);
    bool prefixed = text_equal(first_word(entry->name), prefix_of(book));
    twice_rule(scan, book, index);
    if (form == FORM_RUNTIME && !prefixed) {
        catalog_finding(scan, "entry-name", text_of(""), prefix_of(book));
    }
    if ((form == FORM_FOREIGN || form == FORM_LIBRARY) && entry->border != 2) {
        catalog_finding(scan, "border", text_of(""), text_of("a foreign or library entry is external"));
    }
    if (!prefixed && is_borrowed_badly(book, entry, form)) {
        catalog_finding(scan, "library", text_of(""), prefix_of(book));
    }
}

void catalog_book_rules(struct catalog_scan *scan, struct catalog_book *book, bool listed)
{
    size_t before = scan->findings->count;
    frame_rules(scan, book);
    for (size_t i = 0; i < book->count; i++) {
        if (book->entries[i] == NULL) {
            continue;
        }
        scan->current_index = listed ? SIZE_MAX : i;
        scan->current = book->entries[i]->name;
        place_rules(scan, book, i);
        book->clean = book->clean && book->entries[i]->clean;
    }
    scan->current_index = SIZE_MAX;
    scan->current = (struct text){"", 0};
    book->clean = book->clean && scan->findings->count == before;
}
