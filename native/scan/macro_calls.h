#ifndef RIGOR_SCAN_MACRO_CALLS_H
#define RIGOR_SCAN_MACRO_CALLS_H

#include "ast_node.h"

size_t macro_word_end(struct text source, size_t start);
struct text macro_call_text(struct text source, size_t start);
bool number_word_matches(struct text word, const struct node *literal);

#endif
