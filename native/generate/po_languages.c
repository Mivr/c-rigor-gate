#include "c_names.h"
#include "po_catalog.h"
#include "po_error.h"
#include "pyrepr.h"
#include "report.h"
#include "text_set.h"

enum { MAX_LANGUAGES = 255 };

static bool refuse(const struct po_catalog *catalog, const char *why)
{
    struct buffer message;
    po_message_start(&message, catalog->work.arena, why);
    return report_refuse(catalog->work.failure, &message);
}

bool po_catalog_is_source(const struct po_catalog *catalog, size_t language)
{
    return text_equal(list_text(&catalog->languages, language), catalog->source_language);
}

static bool check_symbol(const struct po_catalog *catalog)
{
    if (c_name_is_identifier(catalog->symbol)) {
        return true;
    }
    struct buffer message;
    po_message_start(&message, catalog->work.arena, "symbol ");
    po_show(&message, catalog->symbol);
    buffer_add_string(&message, " is not a C identifier");
    return report_refuse(catalog->work.failure, &message);
}

static bool check_languages(const struct po_catalog *catalog)
{
    struct text_set names;
    bool unique = text_set_build(catalog->work.arena, catalog->languages.items, catalog->languages.count, &names);
    if (unique && names.count <= MAX_LANGUAGES && text_set_has(&names, catalog->source_language)) {
        return true;
    }
    return refuse(catalog, "langs must be unique, at most 255, and contain the source language");
}

static struct text_set translation_names(const struct po_catalog *catalog)
{
    const struct po_language *translations = catalog->translations.items;
    struct text *names = arena_allocate(catalog->work.arena, (catalog->translations.count + 1) * sizeof *names);
    for (size_t i = 0; i < catalog->translations.count; i++) {
        names[i] = translations[i].name;
    }
    struct text_set set;
    text_set_build(catalog->work.arena, names, catalog->translations.count, &set);
    return set;
}

static bool check_translations(const struct po_catalog *catalog)
{
    struct text_set names = translation_names(catalog);
    bool same = names.count + 1 == catalog->languages.count;
    for (size_t i = 0; same && i < catalog->languages.count; i++) {
        same = text_set_has(&names, list_text(&catalog->languages, i)) != po_catalog_is_source(catalog, i);
    }
    if (same) {
        return true;
    }
    struct buffer message;
    po_message_start(&message, catalog->work.arena, "po languages [");
    for (size_t i = 0; i < names.count; i++) {
        buffer_add_string(&message, i == 0 ? "" : ", ");
        pyrepr_text(&message, names.items[i]);
    }
    buffer_add_string(&message, "] differ from langs without the source language");
    return report_refuse(catalog->work.failure, &message);
}

static bool check_file_counts(const struct po_catalog *catalog)
{
    const struct po_language *translations = catalog->translations.items;
    for (size_t i = 0; i < catalog->translations.count; i++) {
        if (translations[i].files.count != catalog->pots.count) {
            struct buffer message;
            buffer_start(&message, catalog->work.arena);
            buffer_add_text(&message, translations[i].name);
            buffer_add_string(&message, ": ");
            buffer_add_unsigned(&message, translations[i].files.count);
            buffer_add_string(&message, " po files for ");
            buffer_add_unsigned(&message, catalog->pots.count);
            buffer_add_string(&message, " pots");
            return report_refuse(catalog->work.failure, &message);
        }
    }
    return true;
}

bool po_catalog_check_languages(const struct po_catalog *catalog)
{
    if (!check_symbol(catalog) || !check_languages(catalog)) {
        return false;
    }
    if (catalog->pots.count == 0) {
        return refuse(catalog, "no pot files");
    }
    return check_translations(catalog) && check_file_counts(catalog);
}
