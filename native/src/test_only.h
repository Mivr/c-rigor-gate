#ifndef RIGOR_TEST_ONLY_H
#define RIGOR_TEST_ONLY_H

#include "facts.h"
#include "layering.h"

bool test_only_kind(struct text kind);
bool test_only_unit(struct text name);
bool test_only_fixture(const struct facts *module);
bool test_only_module(const struct facts *module, const struct text_list *testkit);

#endif
