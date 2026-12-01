#ifndef RIGOR_PRODUCT_FILES_H
#define RIGOR_PRODUCT_FILES_H

#include "decoupling_config.h"
#include "grading.h"

bool product_files_list(struct grading *grading);
bool product_files_take(struct grading *grading, const char *directory);
const char *product_files_find(const struct grading *grading, const char *name);
const char *product_files_salt(const struct grading *grading);
bool product_files_decoupling(const struct grading *grading, struct decoupling_config *config);

#endif
