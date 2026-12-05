#include "c_names.h"
#include "po_catalog.h"
#include "po_error.h"
#include "pytext.h"
#include "report.h"

#include <stdlib.h>

enum { MAX_WORDS = 48 };

struct naming {
    struct po_catalog *catalog;
    struct text prefix;
    struct json_value *overrides;
    struct json_value *shared;
};

static struct text joined_words(struct arena *arena, struct text msgid)
{
    struct buffer words;
    buffer_start(&words, arena);
    for (size_t i = 0; i < msgid.length && words.length <= MAX_WORDS; i++) {
        if (c_name_is_alphanumeric(msgid.bytes[i])) {
            c_name_add_upper(&words, text_slice(msgid, i, i + 1));
        } else if (words.length > 0 && words.bytes[words.length - 1] != '_') {
            buffer_add_byte(&words, '_');
        }
    }
    struct text cut = text_slice(buffer_text(&words), 0, words.length < MAX_WORDS ? words.length : MAX_WORDS);
    while (cut.length > 0 && cut.bytes[cut.length - 1] == '_') {
        cut.length--;
    }
    return cut;
}

static struct text full_name(const struct naming *naming, struct text words)
{
    struct buffer name;
    buffer_start(&name, naming->catalog->work.arena);
    buffer_add_text(&name, naming->prefix);
    buffer_add_byte(&name, '_');
    buffer_add_text(&name, words);
    return buffer_text(&name);
}

static bool refuse_msgid(const struct naming *naming, const char *before, struct text msgid, struct text after)
{
    struct buffer message;
    po_message_start(&message, naming->catalog->work.arena, before);
    po_show(&message, msgid);
    buffer_add_text(&message, after);
    return report_refuse(naming->catalog->work.failure, &message);
}

static bool check_words(const struct naming *naming, const struct po_name_override *override)
{
    bool valid = override->words.length > 0 && override->words.length <= MAX_WORDS && !c_name_is_digit(override->words.bytes[0]);
    for (size_t i = 0; valid && i < override->words.length; i++) {
        char byte = override->words.bytes[i];
        valid = c_name_is_digit(byte) || (byte >= 'A' && byte <= 'Z') || byte == '_';
    }
    if (valid) {
        return true;
    }
    struct buffer why;
    po_message_start(&why, naming->catalog->work.arena, ": ");
    po_show(&why, override->words);
    buffer_add_string(&why, " is not [A-Z0-9_]+ without a leading digit, at most 48 characters");
    return refuse_msgid(naming, "names: msgid ", override->msgid, buffer_text(&why));
}

static int compare_overrides(const void *left, const void *right)
{
    const struct json_member *first = left;
    const struct json_member *second = right;
    return text_compare(first->key, second->key);
}

static struct json_member *sorted_overrides(struct naming *naming)
{
    struct arena *arena = naming->catalog->work.arena;
    const struct po_name_override *overrides = naming->catalog->overrides.items;
    naming->overrides = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < naming->catalog->overrides.count; i++) {
        struct json_value *known = json_get(naming->overrides, overrides[i].msgid);
        if (known != NULL) {
            known->string = overrides[i].words;
        } else {
            json_put(arena, naming->overrides, overrides[i].msgid, json_string(arena, overrides[i].words));
        }
    }
    struct json_member *sorted = arena_allocate(arena, (naming->overrides->count + 1) * sizeof *sorted);
    for (size_t i = 0; i < naming->overrides->count; i++) {
        sorted[i] = naming->overrides->members[i];
    }
    if (naming->overrides->count > 0) {
        qsort(sorted, naming->overrides->count, sizeof *sorted, compare_overrides);
    }
    return sorted;
}

static bool check_overrides(struct naming *naming)
{
    const struct json_member *sorted = sorted_overrides(naming);
    for (size_t i = 0; i < naming->overrides->count; i++) {
        struct po_name_override override = {sorted[i].key, sorted[i].value->string};
        if (json_get(naming->catalog->positions, override.msgid) == NULL) {
            return refuse_msgid(naming, "names: unknown msgid ", override.msgid, text_of(""));
        }
        if (!check_words(naming, &override)) {
            return false;
        }
    }
    return true;
}

static bool derive_name(struct naming *naming, struct po_message *message)
{
    struct arena *arena = naming->catalog->work.arena;
    struct text words = joined_words(arena, message->msgid);
    if (words.length == 0) {
        return refuse_msgid(naming, "msgid ", message->msgid, text_of(": no letter or digit to name it by"));
    }
    message->name = full_name(naming, c_name_is_digit(words.bytes[0]) ? text_concat(arena, text_of("N"), words) : words);
    struct json_value *uses = json_get(naming->shared, message->name);
    if (uses == NULL) {
        json_put(arena, naming->shared, message->name, json_integer(arena, 1));
    } else {
        uses->integer++;
    }
    return true;
}

static bool derive_names(struct naming *naming)
{
    struct po_message *messages = naming->catalog->messages.items;
    for (size_t i = 0; i < naming->catalog->messages.count; i++) {
        if (!derive_name(naming, &messages[i])) {
            return false;
        }
    }
    return true;
}

static bool check_overrides_needed(const struct naming *naming)
{
    const struct po_message *messages = naming->catalog->messages.items;
    for (size_t i = 0; i < naming->catalog->messages.count; i++) {
        bool renamed = json_get(naming->overrides, messages[i].msgid) != NULL;
        if (renamed && json_get(naming->shared, messages[i].name)->integer == 1) {
            struct text why = text_concat(naming->catalog->work.arena, text_of(" has the unique enum name "), messages[i].name);
            return refuse_msgid(naming, "names: entry not needed: msgid ", messages[i].msgid, why);
        }
    }
    return true;
}

static bool refuse_shared_name(const struct naming *naming, const struct po_message *message, const struct json_value *owner)
{
    struct buffer why;
    po_message_start(&why, naming->catalog->work.arena, ": enum name ");
    buffer_add_text(&why, message->name);
    buffer_add_string(&why, " is also the name of ");
    if (owner->kind == JSON_NULL) {
        buffer_add_string(&why, "the count");
    } else {
        buffer_add_string(&why, "msgid ");
        po_show(&why, owner->string);
    }
    return refuse_msgid(naming, "msgid ", message->msgid, buffer_text(&why));
}

static bool settle_names(const struct naming *naming)
{
    struct arena *arena = naming->catalog->work.arena;
    struct po_message *messages = naming->catalog->messages.items;
    struct json_value *owners = json_new(arena, JSON_OBJECT);
    json_put(arena, owners, full_name(naming, text_of("_COUNT")), json_new(arena, JSON_NULL));
    for (size_t i = 0; i < naming->catalog->messages.count; i++) {
        const struct json_value *words = json_get(naming->overrides, messages[i].msgid);
        messages[i].name = words == NULL ? messages[i].name : full_name(naming, words->string);
        const struct json_value *owner = json_get(owners, messages[i].name);
        if (owner != NULL) {
            return refuse_shared_name(naming, &messages[i], owner);
        }
        json_put(arena, owners, messages[i].name, json_string(arena, messages[i].msgid));
    }
    return true;
}

bool po_catalog_name_messages(struct po_catalog *catalog)
{
    struct buffer prefix;
    buffer_start(&prefix, catalog->work.arena);
    c_name_add_upper(&prefix, catalog->symbol);
    struct naming naming = {.catalog = catalog, .prefix = buffer_text(&prefix), .shared = json_new(catalog->work.arena, JSON_OBJECT)};
    return check_overrides(&naming) && derive_names(&naming) && check_overrides_needed(&naming) && settle_names(&naming);
}
