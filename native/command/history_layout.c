#include "history_layout.h"

#include "repo_path.h"
#include "utf8.h"

struct history_layout history_layout_of(struct arena *arena, const struct product_config *product)
{
    return (struct history_layout){product, layout_always(arena)};
}

bool history_layout_copies(struct arena *arena, const struct history_layout *layout, const struct git_entry *entry)
{
    struct utf8_problem problem;
    if (layout->product == NULL || utf8_find_problem(entry->path, &problem) || repo_path_unsafe_reason(entry->path) != NULL) {
        return false;
    }
    return layout_copies(arena, layout->product, &layout->always, entry->path) &&
           (text_is(entry->mode, "100644") || text_is(entry->mode, "100755"));
}
