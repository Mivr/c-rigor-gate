#include "tree_limits.h"

enum { MERGE_QUIET_SECONDS = 3, NIGHTLY_QUIET_SECONDS = 6, LONGEST_SECONDS = 12 };

struct tree_limits tree_limits(bool is_merge)
{
    return (struct tree_limits){is_merge ? MERGE_QUIET_SECONDS : NIGHTLY_QUIET_SECONDS, LONGEST_SECONDS};
}
