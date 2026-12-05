#include "tree_limits.h"

enum { MERGE_QUIET_SECONDS = 900, NIGHTLY_QUIET_SECONDS = 3600, LONGEST_SECONDS = 14400 };

struct tree_limits tree_limits(bool is_merge)
{
    return (struct tree_limits){is_merge ? MERGE_QUIET_SECONDS : NIGHTLY_QUIET_SECONDS, LONGEST_SECONDS};
}
