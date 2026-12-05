#include "tree_limits.h"

enum { QUIET_SECONDS = 3, LONGEST_SECONDS = 12 };

struct tree_limits tree_limits(void)
{
    return (struct tree_limits){QUIET_SECONDS, LONGEST_SECONDS};
}
