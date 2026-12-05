#ifndef RIGOR_PRODUCT_LAYOUT_H
#define RIGOR_PRODUCT_LAYOUT_H

#include "globs.h"
#include "judge.h"

struct layout_glob {
    struct text pattern;
    struct glob glob;
};

struct layout_globs {
    struct layout_glob *items;
    size_t count;
};

struct product_config {
    struct text name;
    struct layout_globs include;
    struct layout_globs exclude;
};

struct layout_entry {
    struct text raw;
    struct text path;
    const struct json_value *mode;
};

struct layout_entries {
    struct layout_entry *items;
    size_t count;
};

struct layout_buck {
    struct text path;
    struct text text;
};

struct layout_bucks {
    struct layout_buck *items;
    size_t count;
};

bool product_load(struct judge_context *context, const char *path, struct product_config *config);
bool product_load_deeper(struct judge_context *context, const char *path, size_t extra_frames, struct product_config *config);
bool layout_globs_match(const struct layout_globs *globs, struct path_parts parts);
struct layout_globs layout_always(struct arena *arena);
bool layout_copies(struct arena *arena, const struct product_config *config, const struct layout_globs *always, struct text path);
bool layout_is_build_file(struct arena *arena, struct text path);
bool layout_is_code_name(struct arena *arena, struct text path);
bool layout_is_gate_excluded(struct arena *arena, const struct layout_globs *always, struct text path);
void layout_coverage(struct judge_context *context, const struct product_config *config, const struct layout_entries *entries,
                     const struct layout_bucks *bucks);
#endif
