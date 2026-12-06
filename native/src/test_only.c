#include "test_only.h"

static const char *const test_kinds[] = {"c_test", "c_fuzz"};

bool test_only_kind(struct text kind)
{
    for (size_t i = 0; i < sizeof test_kinds / sizeof test_kinds[0]; i++) {
        if (text_is(kind, test_kinds[i])) {
            return true;
        }
    }
    return false;
}

bool test_only_unit(struct text name)
{
    bool inside = text_starts_with(name, text_of("tests/"));
    for (size_t index = 0; !inside && index < name.length; index++) {
        struct text rest = {name.bytes + index, name.length - index};
        inside = name.bytes[index] == '/' && text_starts_with(rest, text_of("/tests/"));
    }
    return inside;
}

bool test_only_fixture(const struct facts *module)
{
    bool fixture = text_is(module->kind, "c_library") && module->unit_count > 0;
    for (size_t index = 0; fixture && index < module->unit_count; index++) {
        fixture = test_only_unit(module->units[index].name);
    }
    return fixture;
}

bool test_only_module(const struct facts *module, const struct text_list *testkit)
{
    bool listed = testkit != NULL && layering_any(testkit, module->label);
    return test_only_kind(module->kind) || listed || test_only_fixture(module);
}
