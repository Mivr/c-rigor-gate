#ifndef RIGOR_TEXT_LIST_H
#define RIGOR_TEXT_LIST_H

#include "text.h"

struct text_list {
    struct text *items;
    size_t count;
};

#endif
