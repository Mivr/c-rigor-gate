#include "glue_state.h"

#include "c_names.h"
#include "glue_wiring.h"
#include "glue_words.h"

enum { SELECTOR_WORDS = 3, READ_WORDS = 3 };

bool glue_state_type(const struct glue_module *module, const char *what, struct text name)
{
    if (c_name_is_identifier(name) && !c_name_is_keyword(name)) {
        return true;
    }
    return glue_refuse(module, what, name, "is not a C identifier");
}

static bool selector_known(const struct glue_module *module, const struct glue_selector *selector)
{
    const struct glue_selector *selectors = module->selectors.items;
    for (size_t i = 0; i < module->selectors.count; i++) {
        if (text_equal(selectors[i].name, selector->name) || text_equal(selectors[i].member, selector->member)) {
            return true;
        }
    }
    return false;
}

static bool check_selector(const struct glue_module *module, const struct glue_selector *selector)
{
    if (module->state.length == 0) {
        return glue_refuse(module, "selector", selector->name, "needs the module's state type (--state)");
    }
    if (!glue_is_dotted(selector->name)) {
        return glue_refuse(module, "selector", selector->name, "is not words of [a-z][a-z0-9_]* joined by dots");
    }
    if (!glue_is_word(selector->member)) {
        return glue_refuse(module, "selector member", selector->member, "is not a word of [a-z][a-z0-9_]*");
    }
    if (selector_known(module, selector)) {
        return glue_refuse(module, "selector", selector->name, "or its member is listed twice");
    }
    return glue_state_type(module, "selector type", selector->type);
}

static bool add_fold(const struct glue_module *module, struct glue_selector *selector, struct text name)
{
    struct glue_use use;
    if (!glue_wiring_entry_use(module, name, &use)) {
        return false;
    }
    const struct glue_use *folds = selector->folds.items;
    for (size_t i = 0; i < selector->folds.count; i++) {
        if (folds[i].entry == use.entry) {
            return glue_refuse(module, "fold", name, "is listed twice for one selector");
        }
    }
    *(struct glue_use *)list_add(module->work.arena, &selector->folds, sizeof use) = use;
    return true;
}

bool glue_state_selector(struct glue_module *module, struct text spec)
{
    struct list words = {0};
    if (!glue_split(module, spec, &words)) {
        return false;
    }
    if (words.count < SELECTOR_WORDS) {
        return glue_refuse(module, "selector", spec, "is not NAME MEMBER TYPE [ENTRY ...]");
    }
    struct glue_selector selector = {list_text(&words, 0), list_text(&words, 1), list_text(&words, 2), {0}};
    if (!check_selector(module, &selector)) {
        return false;
    }
    for (size_t i = SELECTOR_WORDS; i < words.count; i++) {
        if (!add_fold(module, &selector, list_text(&words, i))) {
            return false;
        }
    }
    *(struct glue_selector *)list_add(module->work.arena, &module->selectors, sizeof selector) = selector;
    return true;
}

static bool read_known(const struct glue_module *module, const struct glue_read *read)
{
    const struct glue_read *reads = module->reads.items;
    for (size_t i = 0; i < module->reads.count; i++) {
        if (text_equal(reads[i].selector, read->selector) || text_equal(reads[i].word, read->word)) {
            return true;
        }
    }
    return false;
}

bool glue_state_read(struct glue_module *module, struct text spec)
{
    struct list words = {0};
    if (!glue_split(module, spec, &words)) {
        return false;
    }
    if (words.count != READ_WORDS) {
        return glue_refuse(module, "read", spec, "is not SELECTOR TYPE WORD");
    }
    struct glue_read read = {list_text(&words, 0), list_text(&words, 1), list_text(&words, 2)};
    if (!glue_is_dotted(read.selector) || !glue_is_word(read.word)) {
        return glue_refuse(module, "read", spec, "needs a dotted selector name and a word of [a-z][a-z0-9_]*");
    }
    if (read_known(module, &read)) {
        return glue_refuse(module, "read", spec, "names a selector or a word twice");
    }
    if (!glue_state_type(module, "read type", read.type)) {
        return false;
    }
    *(struct glue_read *)list_add(module->work.arena, &module->reads, sizeof read) = read;
    return true;
}
