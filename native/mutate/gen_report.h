#ifndef RIGOR_GEN_REPORT_H
#define RIGOR_GEN_REPORT_H

#include "generator.h"
#include "output_root.h"
#include "product_root.h"

struct file_names {
    struct product_root root;
    struct output_root output_root;
    const struct list *system_roots;
};

bool file_names_show(struct work work, const struct file_names *names, struct text path, struct text *shown);
bool gen_report_render(struct generator *generator, const struct file_names *names, struct text *contents);

#endif
