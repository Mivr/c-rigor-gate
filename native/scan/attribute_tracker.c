#include "attribute_tracker.h"

static void outside(struct attribute_tracker *tracker, unsigned name)
{
    if (names_is(tracker->names, name, NAME_ATTRIBUTE)) {
        tracker->mode = ATTRIBUTE_KEYWORD;
        tracker->depth = 0;
    } else if (name == NAME_OPEN_BRACKET && tracker->previous == NAME_OPEN_BRACKET) {
        tracker->mode = ATTRIBUTE_BRACKETS;
        tracker->depth = 2;
    }
}

static void after_keyword(struct attribute_tracker *tracker, unsigned name)
{
    if (name != NAME_OPEN_PARENTHESIS) {
        tracker->mode = ATTRIBUTE_OUTSIDE;
        return;
    }
    tracker->depth++;
    if (tracker->depth == 2) {
        tracker->mode = ATTRIBUTE_PARENTHESES;
    }
}

static void inside(struct attribute_tracker *tracker, unsigned name)
{
    bool parentheses = tracker->mode == ATTRIBUTE_PARENTHESES;
    unsigned opening = parentheses ? NAME_OPEN_PARENTHESIS : NAME_OPEN_BRACKET;
    unsigned closing = parentheses ? NAME_CLOSE_PARENTHESIS : NAME_CLOSE_BRACKET;
    tracker->depth += (name == opening) - (name == closing);
    if (tracker->depth <= 0) {
        tracker->mode = ATTRIBUTE_OUTSIDE;
    }
}

bool attribute_tracker_feed(struct attribute_tracker *tracker, struct token token)
{
    bool listed = false;
    if (tracker->mode == ATTRIBUTE_OUTSIDE) {
        outside(tracker, token.name);
    } else if (tracker->mode == ATTRIBUTE_KEYWORD) {
        after_keyword(tracker, token.name);
    } else {
        listed = token.kind == TOKEN_IDENTIFIER;
        inside(tracker, token.name);
    }
    tracker->previous = token.name;
    return listed;
}
