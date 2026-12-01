#ifndef RIGOR_BUNDLE_COPY_H
#define RIGOR_BUNDLE_COPY_H

#include "pyaccess.h"
#include "verdict_copy.h"

bool bundle_copy_tree(struct pyaccess access, struct copied_file tree, const char *what);

#endif
