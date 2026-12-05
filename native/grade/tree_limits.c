#include "tree_limits.h"

enum { QUIET_SECONDS = 900, LONGEST_SECONDS = 14400 };

struct tree_limits tree_limits(void)
{
    return (struct tree_limits){QUIET_SECONDS, LONGEST_SECONDS};
}
