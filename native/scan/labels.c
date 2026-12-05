#include "labels.h"

#include "pytext.h"

static const char *const gate_targets[] = {
    "rt:require", "rt:conv", "ctest:ctest", "ctest:perf", "third_party/lvgl:lvgl", "third_party/mbedtls:mbedtls",
    "third_party/tls_peer:tls_peer",
};

static const char gate_prefix[] = "gate//";

static bool is_gate_target(struct text target)
{
    for (size_t i = 0; i < sizeof gate_targets / sizeof gate_targets[0]; i++) {
        if (text_is(target, gate_targets[i])) {
            return true;
        }
    }
    return false;
}

struct text label_bind(struct arena *arena, struct text label, const struct label_cells *cells)
{
    size_t separator = text_find(label, text_of("//"), 0);
    if (cells->gate.length == 0 || separator == label.length) {
        return label;
    }
    struct text cell = separator > 0 ? text_slice(label, 0, separator) : cells->product;
    struct text target = text_from(label, separator + 2);
    if (!text_equal(cell, cells->gate) || !is_gate_target(target)) {
        return label;
    }
    return text_concat(arena, text_of(gate_prefix), target);
}

bool label_is_of_gate(struct text label)
{
    return text_starts_with(label, text_of(gate_prefix));
}
