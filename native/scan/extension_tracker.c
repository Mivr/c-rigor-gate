#include "extension_tracker.h"

#include "names.h"

static bool spelled(const struct names *names, unsigned name, const char *spelling)
{
    return text_is(names_spelling(names, name), spelling);
}

static bool opens_operand(const struct names *names, unsigned last, unsigned before)
{
    bool doubled = last == before;
    if (last == NAME_AMPERSAND) {
        return doubled;
    }
    if (spelled(names, last, "+") || spelled(names, last, "-")) {
        return !doubled;
    }
    return last == NAME_OPEN_BRACKET || names_is(names, last, NAME_BEFORE_VALUE);
}

static bool takes_label_address(const struct extension_tracker *tracker, struct token token)
{
    const unsigned *behind = tracker->behind;
    bool pair = token.kind == TOKEN_IDENTIFIER && behind[0] == NAME_AMPERSAND && behind[1] == NAME_AMPERSAND;
    return pair && opens_operand(tracker->names, behind[2], behind[3]);
}

static bool starts_declaration(unsigned name)
{
    return name == NAME_NONE || name == NAME_SEMICOLON || name == NAME_OPEN_BRACE || name == NAME_CLOSE_BRACE;
}

static void note_extension_mark(struct extension_tracker *tracker, unsigned name, const struct place *place)
{
    if (tracker->pending && name != NAME_OPEN_PARENTHESIS) {
        fact_add(tracker->arena, tracker->facts, names_spelling(tracker->names, NAME_EXTENSION_MARK), tracker->place);
    }
    tracker->pending = name == NAME_EXTENSION_MARK && starts_declaration(tracker->behind[0]);
    tracker->place = *place;
}

void extension_tracker_feed(struct extension_tracker *tracker, struct token token, bool gate, const struct place *place)
{
    if (takes_label_address(tracker, token)) {
        struct list *facts = gate ? tracker->gate_facts : tracker->facts;
        fact_add(tracker->arena, facts, names_spelling(tracker->names, NAME_LOGICAL_AND), *place);
    }
    note_extension_mark(tracker, gate ? NAME_NONE : token.name, place);
    tracker->behind[3] = tracker->behind[2];
    tracker->behind[2] = tracker->behind[1];
    tracker->behind[1] = tracker->behind[0];
    tracker->behind[0] = token.name;
}
