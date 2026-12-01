#include "po_catalog.h"

#include "po_error.h"
#include "po_template.h"
#include "report.h"

enum { MAX_MESSAGES = 65535 };

struct pot {
    struct po_file file;
    struct po_entries entries;
    struct po_entries *tables;
    size_t number;
};

static bool refuse(const struct po_catalog *catalog, const char *why)
{
    struct buffer message;
    po_message_start(&message, catalog->work.arena, why);
    return report_refuse(catalog->work.failure, &message);
}

static void match_translations(struct po_catalog *catalog)
{
    const struct po_language *translations = catalog->translations.items;
    catalog->translation_of = arena_allocate(catalog->work.arena, catalog->languages.count * sizeof *catalog->translation_of);
    for (size_t language = 0; language < catalog->languages.count; language++) {
        catalog->translation_of[language] = 0;
        for (size_t i = 0; i < catalog->translations.count; i++) {
            if (text_equal(translations[i].name, list_text(&catalog->languages, language))) {
                catalog->translation_of[language] = i;
            }
        }
    }
}

static const struct po_file *file_of(const struct po_catalog *catalog, const struct pot *pot, size_t language)
{
    const struct po_language *translations = catalog->translations.items;
    const struct po_file *files = translations[catalog->translation_of[language]].files.items;
    return &files[pot->number];
}

static bool read_translation(const struct po_catalog *catalog, const struct pot *pot, size_t language)
{
    const struct po_file *file = file_of(catalog, pot, language);
    struct po_entries *table = &pot->tables[language];
    if (!po_read(catalog->work, file, table)) {
        return false;
    }
    for (size_t i = 0; i < table->count; i++) {
        if (po_find(&pot->entries, table->items[i].msgid) == NULL) {
            struct po_place place = {file->name, table->items[i].line, &table->items[i].msgid, pot->file.name};
            return po_fail_with_subject(catalog->work, &place, "not in ", "");
        }
    }
    return true;
}

static bool read_pot(const struct po_catalog *catalog, struct pot *pot)
{
    if (!po_read(catalog->work, &pot->file, &pot->entries)) {
        return false;
    }
    pot->tables = arena_allocate(catalog->work.arena, catalog->languages.count * sizeof *pot->tables);
    for (size_t language = 0; language < catalog->languages.count; language++) {
        if (!po_catalog_is_source(catalog, language) && !read_translation(catalog, pot, language)) {
            return false;
        }
    }
    return true;
}

static bool translate(const struct po_catalog *catalog, const struct pot *pot, size_t language, struct po_message *message)
{
    const struct po_entry *translated = po_find(&pot->tables[language], message->msgid);
    struct po_place place = {.msgid = &message->msgid, .subject = list_text(&catalog->languages, language)};
    place.path = translated == NULL ? pot->file.name : file_of(catalog, pot, language)->name;
    place.line = translated == NULL ? po_find(&pot->entries, message->msgid)->line : translated->line;
    if (translated == NULL || translated->msgstr.length == 0) {
        return po_fail_with_subject(catalog->work, &place, "no ", " translation (empty or missing msgstr)");
    }
    message->texts[language] = translated->msgstr;
    return po_check_translation(catalog->work, &place, message->msgid, translated->msgstr);
}

static bool read_message(const struct po_catalog *catalog, const struct pot *pot, const struct po_entry *entry, struct po_message *message)
{
    struct po_place place = {.path = pot->file.name, .line = entry->line, .msgid = &entry->msgid};
    if (!po_count_arguments(catalog->work, &place, entry->msgid, &message->arguments)) {
        return false;
    }
    message->msgid = entry->msgid;
    message->texts = arena_allocate(catalog->work.arena, catalog->languages.count * sizeof *message->texts);
    for (size_t language = 0; language < catalog->languages.count; language++) {
        message->texts[language] = entry->msgid;
        if (!po_catalog_is_source(catalog, language) && !translate(catalog, pot, language, message)) {
            return false;
        }
    }
    return true;
}

static bool check_same(const struct po_catalog *catalog, const struct po_message *known, const struct po_message *message, struct po_place *place)
{
    size_t changed = catalog->languages.count;
    for (size_t language = 0; language < catalog->languages.count; language++) {
        struct text name = list_text(&catalog->languages, language);
        bool earlier = changed == catalog->languages.count || text_compare(name, list_text(&catalog->languages, changed)) < 0;
        if (earlier && !text_equal(known->texts[language], message->texts[language])) {
            changed = language;
        }
    }
    if (changed == catalog->languages.count) {
        return true;
    }
    place->subject = list_text(&catalog->languages, changed);
    return po_fail_with_subject(catalog->work, place, "also in an earlier pot, with a different ", " translation");
}

static bool add_message(struct po_catalog *catalog, const struct pot *pot, const struct po_entry *entry)
{
    struct po_message message = {.arguments = 0};
    if (!read_message(catalog, pot, entry, &message)) {
        return false;
    }
    const struct json_value *position = json_get(catalog->positions, entry->msgid);
    if (position != NULL) {
        const struct po_message *messages = catalog->messages.items;
        struct po_place place = {.path = pot->file.name, .line = entry->line, .msgid = &entry->msgid};
        return check_same(catalog, &messages[position->integer], &message, &place);
    }
    struct json_value *next = json_integer(catalog->work.arena, (long long)catalog->messages.count);
    json_put(catalog->work.arena, catalog->positions, entry->msgid, next);
    struct po_message *added = list_add(catalog->work.arena, &catalog->messages, sizeof *added);
    *added = message;
    return true;
}

static bool add_pot(struct po_catalog *catalog, size_t number)
{
    const struct po_file *pots = catalog->pots.items;
    struct pot pot = {.file = pots[number], .number = number};
    if (!read_pot(catalog, &pot)) {
        return false;
    }
    for (size_t i = 0; i < pot.entries.count; i++) {
        if (!add_message(catalog, &pot, &pot.entries.items[i])) {
            return false;
        }
    }
    return true;
}

static bool check_message_count(const struct po_catalog *catalog)
{
    if (catalog->messages.count == 0) {
        return refuse(catalog, "the pot files hold no message");
    }
    if (catalog->messages.count <= MAX_MESSAGES) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, catalog->work.arena);
    buffer_add_unsigned(&message, catalog->messages.count);
    buffer_add_string(&message, " messages do not fit a uint16_t msgid");
    return report_refuse(catalog->work.failure, &message);
}

bool po_catalog_build(struct po_catalog *catalog)
{
    if (!po_catalog_check_languages(catalog)) {
        return false;
    }
    match_translations(catalog);
    catalog->positions = json_new(catalog->work.arena, JSON_OBJECT);
    for (size_t number = 0; number < catalog->pots.count; number++) {
        if (!add_pot(catalog, number)) {
            return false;
        }
    }
    return check_message_count(catalog) && po_catalog_name_messages(catalog);
}
