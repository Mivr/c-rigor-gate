#include "symbols_hooks.h"

#include "symbols_fuzz.h"

static const char *const sanitizer_hook_prefixes[] = {"__asan_", "__ubsan_", "__lsan_", "__msan_", "__tsan_", "__hwasan_",
                                                      "__dfsan_", "__sanitizer_", "__sancov_", "__llvm_profile_"};

bool symbols_sanitizer_hook(struct text symbol)
{
    bool hook = false;
    for (size_t index = 0; index < sizeof sanitizer_hook_prefixes / sizeof sanitizer_hook_prefixes[0]; index++) {
        hook = hook || text_starts_with(symbol, text_of(sanitizer_hook_prefixes[index]));
    }
    return hook;
}

void symbols_hook_findings(const struct symbols_target *target)
{
    if (symbols_fuzz_target(target->facts->kind)) {
        return;
    }
    struct arena *arena = target->context->arena;
    bool judged = symbols_fuzz_hooks_judged(target);
    for (size_t i = 0; i < target->facts->unit_count; i++) {
        const struct facts_unit *unit = &target->facts->units[i];
        for (size_t j = 0; j < unit->defined.count; j++) {
            struct text symbol = unit->defined.items[j];
            if (symbols_sanitizer_hook(symbol) && !(judged && symbols_fuzz_hook(symbol))) {
                struct json_value *finding = symbols_finding(target->context, "sanitizer-hook-defined", target->facts->label);
                json_put_text(arena, finding, "unit", unit->name);
                json_put_text(arena, finding, "symbol", symbol);
            }
        }
    }
}
