#include "guard_tracker.h"

static void settle(struct guard_tracker *tracker, unsigned following)
{
    struct arena *arena = tracker->names->arena;
    bool calls = following == NAME_OPEN_PARENTHESIS && names_is(tracker->names, tracker->before_pending, NAME_CALL_PREVIOUS);
    if (calls) {
        fact_add(arena, &tracker->calls, tracker->pending.name, tracker->pending.place);
    } else {
        fact_add(arena, &tracker->misuse, names_spelling(tracker->names, NAME_GUARD_CALL), tracker->pending.place);
    }
    tracker->is_pending = false;
}

static void open_body(struct guard_tracker *tracker)
{
    struct owner owner = owner_of(tracker->names, span_of(&tracker->head));
    const unsigned *names = owner.names.items;
    tracker->opened_function = owner.kind == OWNER_FUNCTION;
    tracker->function = tracker->opened_function ? names_spelling(tracker->names, names[0]) : text_of("<unknown>");
    tracker->depth = 1;
}

static void track_file_scope(struct guard_tracker *tracker, unsigned name)
{
    if (name == NAME_OPEN_BRACE) {
        open_body(tracker);
    } else if (name == NAME_SEMICOLON) {
        tracker->head.count = 0;
    } else if (name != NAME_CLOSE_BRACE) {
        head_add(tracker->names, &tracker->head, name);
    }
}

static void track(struct guard_tracker *tracker, unsigned name)
{
    if (tracker->depth == 0) {
        track_file_scope(tracker, name);
        return;
    }
    tracker->depth += (name == NAME_OPEN_BRACE) - (name == NAME_CLOSE_BRACE);
    if (tracker->depth > 0) {
        return;
    }
    tracker->function = text_of("");
    if (tracker->opened_function) {
        tracker->head.count = 0;
    } else {
        head_add(tracker->names, &tracker->head, NAME_BOTH_BRACES);
    }
}

void guard_tracker_feed(struct guard_tracker *tracker, struct token token, struct place place)
{
    if (tracker->is_pending) {
        settle(tracker, token.name);
    }
    if (token.name == NAME_GUARD_CALL) {
        tracker->is_pending = true;
        tracker->pending.name = tracker->function.length > 0 ? tracker->function : text_of("<file scope>");
        tracker->pending.place = place;
        tracker->before_pending = tracker->previous;
    }
    track(tracker, token.name);
    tracker->previous = token.name;
}

void guard_tracker_finish(struct guard_tracker *tracker)
{
    if (tracker->is_pending) {
        settle(tracker, NAME_NONE);
    }
}
