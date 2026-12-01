#include "store_tracker.h"

struct store_frame {
    struct store_declaration declaration;
    enum store_scope scope;
};

static void reset(struct store_tracker *tracker, size_t first_entry)
{
    struct store_declaration fresh = {first_entry, NAME_NONE, false, false, false};
    tracker->entries.count = first_entry;
    tracker->current = fresh;
    tracker->parentheses = 0;
    tracker->brackets = 0;
    tracker->is_pending = false;
}

static void open_brace(struct store_tracker *tracker)
{
    struct store_declaration current = tracker->current;
    struct store_frame *frame = list_add(tracker->names->arena, &tracker->frames, sizeof *frame);
    frame->declaration = current;
    frame->scope = tracker->scope;
    tracker->scope = current.aggregate && !current.function && !current.equals ? STORE_AGGREGATE : STORE_OTHER;
    reset(tracker, tracker->entries.count);
}

static void close_brace(struct store_tracker *tracker)
{
    if (tracker->frames.count == 0) {
        tracker->scope = STORE_FILE;
        reset(tracker, 0);
        return;
    }
    const struct store_frame *frames = tracker->frames.items;
    struct store_frame frame = frames[--tracker->frames.count];
    bool goes_on = tracker->scope == STORE_AGGREGATE || frame.declaration.equals;
    tracker->scope = frame.scope;
    reset(tracker, goes_on ? tracker->current.first_entry : frame.declaration.first_entry);
    if (goes_on) {
        tracker->current = frame.declaration;
    }
}

static const char *stored_where(const struct store_tracker *tracker)
{
    if (tracker->current.first == NAME_TYPEDEF) {
        return "typedef ";
    }
    return tracker->scope == STORE_AGGREGATE ? "member " : "object ";
}

static void end_declaration(struct store_tracker *tracker)
{
    const struct fact *entries = tracker->entries.items;
    size_t first = tracker->current.first_entry;
    if (tracker->scope != STORE_OTHER && !tracker->current.function) {
        for (size_t i = first; i < tracker->entries.count; i++) {
            unsigned name = names_add_joined(tracker->names, stored_where(tracker), entries[i].name);
            fact_add(tracker->names->arena, &tracker->found, names_spelling(tracker->names, name), entries[i].place);
        }
    }
    reset(tracker, first);
}

static void open_parenthesis(struct store_tracker *tracker)
{
    bool declares = tracker->parentheses == 0 && tracker->brackets == 0 && !tracker->current.equals;
    if (declares && !names_is(tracker->names, tracker->previous, NAME_LABEL | NAME_SIZEOF_LIKE)) {
        tracker->current.function = true;
    }
    tracker->parentheses++;
}

static void read_bracket(struct store_tracker *tracker, unsigned name)
{
    if (name == NAME_OPEN_PARENTHESIS) {
        open_parenthesis(tracker);
    } else if (name == NAME_CLOSE_PARENTHESIS) {
        tracker->parentheses -= tracker->parentheses > 0 ? 1 : 0;
    } else if (name == NAME_OPEN_BRACKET) {
        tracker->brackets++;
    } else if (name == NAME_CLOSE_BRACKET) {
        tracker->brackets -= tracker->brackets > 0 ? 1 : 0;
    }
}

static void read_word(struct store_tracker *tracker, unsigned name, struct place place)
{
    read_bracket(tracker, name);
    bool outside = tracker->parentheses == 0 && !tracker->current.equals;
    if (name == NAME_EQUALS && tracker->parentheses == 0 && tracker->brackets == 0) {
        tracker->current.equals = true;
    } else if (outside && names_is_declarable(tracker->names, name)) {
        tracker->is_pending = true;
        tracker->pending.name = names_spelling(tracker->names, name);
        tracker->pending.place = place;
    }
    tracker->current.aggregate = tracker->current.aggregate || names_is(tracker->names, name, NAME_AGGREGATE);
}

static void keep_pending(struct store_tracker *tracker, unsigned following)
{
    if (tracker->is_pending && !names_is(tracker->names, following, NAME_DECLARATOR_END)) {
        struct fact *entry = list_add(tracker->names->arena, &tracker->entries, sizeof *entry);
        *entry = tracker->pending;
    }
    tracker->is_pending = false;
}

void store_tracker_feed(struct store_tracker *tracker, struct token token, struct place place)
{
    keep_pending(tracker, token.name);
    if (tracker->current.first == NAME_NONE) {
        tracker->current.first = token.name;
    }
    bool outside = tracker->parentheses == 0;
    if (outside && token.name == NAME_OPEN_BRACE) {
        open_brace(tracker);
    } else if (outside && token.name == NAME_CLOSE_BRACE) {
        close_brace(tracker);
    } else if (outside && token.name == NAME_SEMICOLON) {
        end_declaration(tracker);
    } else {
        read_word(tracker, token.name, place);
    }
    tracker->previous = token.name;
}
