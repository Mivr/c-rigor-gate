#include "decoupling_run.h"

static void behaviour(struct decoupling_run *run, struct text label, const char *reason, struct text detail)
{
    struct decoupling_violation violation = {label, " : ", detail, reason, "reason", reason, {"", 0}, 0};
    decoupling_violate(run, DECOUPLING_BEHAVIOUR, &violation);
}

static void dep_behaviour(struct decoupling_run *run, struct text label, struct text dep)
{
    struct decoupling_violation violation = {label, " -> ", dep, "dep", "reason", "dep", {"", 0}, 0};
    decoupling_violate(run, DECOUPLING_BEHAVIOUR, &violation);
}

static void judge_contract(struct decoupling_run *run, const struct decoupling_target *target)
{
    struct text_set outside;
    for (size_t i = 0; i < decoupling_link_count(target); i++) {
        struct text dep = decoupling_dep(target, i);
        if (!decoupling_is_in(&run->config, DECOUPLING_CONTRACT, dep) && !decoupling_is_in(&run->config, DECOUPLING_MAY_USE, dep)) {
            dep_behaviour(run, target->label, dep);
        }
    }
    if (decoupling_outside(run, target, &outside)) {
        for (size_t i = 0; i < outside.count; i++) {
            if (!text_set_has(&run->config.allow, outside.items[i])) {
                behaviour(run, target->label, "symbol", outside.items[i]);
            }
        }
    }
    if (decoupling_has_state(run, target)) {
        struct decoupling_violation violation = {target->label, " : ", text_of("static-data"), NULL, "reason", "static-data", {"", 0}, 0};
        decoupling_violate(run, DECOUPLING_BEHAVIOUR, &violation);
    }
}

void decoupling_judge_contracts(struct decoupling_run *run)
{
    for (size_t i = 0; i < run->head.count; i++) {
        unsigned wanted = TRAIT_CONTRACT | TRAIT_MODULE;
        if ((run->traits[i] & wanted) == wanted && !text_is(run->head.targets[i].kind, "c_binary")) {
            judge_contract(run, &run->head.targets[i]);
        }
    }
}
