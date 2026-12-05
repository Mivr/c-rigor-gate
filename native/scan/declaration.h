#ifndef RIGOR_SCAN_DECLARATION_H
#define RIGOR_SCAN_DECLARATION_H

#include "names.h"

struct name_span {
    const unsigned *names;
    size_t count;
};

enum owner_kind { OWNER_UNKNOWN, OWNER_FUNCTION, OWNER_INITIALISER, OWNER_AGGREGATE };

struct owner {
    enum owner_kind kind;
    struct list names;
};

void head_add(struct names *names, struct list *head, unsigned name);
struct name_span span_of(const struct list *list);
struct name_span span_part(struct name_span span, size_t start, size_t end);
bool span_has(struct name_span span, unsigned name);
bool find_opening(struct name_span span, size_t closing, size_t *opening);
bool find_closing(struct name_span span, size_t opening, size_t *closing);
size_t top_equals(struct name_span span);
struct list declared_in(struct names *names, struct name_span span);
struct owner owner_of(struct names *names, struct name_span head);

#endif
