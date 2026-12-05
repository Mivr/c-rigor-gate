#ifndef RIGOR_SCAN_SCANNED_FILES_H
#define RIGOR_SCAN_SCANNED_FILES_H

#include "id_map.h"
#include "names.h"
#include "output_root.h"
#include "product_root.h"

struct file_rules {
    struct list system_roots;
    struct list vendor_markers;
    struct list gate_markers;
    struct output_root output_root;
    struct product_root product_root;
};

struct scanned_file {
    struct text path;
    struct text normal;
    struct text shown;
    unsigned path_name;
    unsigned index;
    bool is_shown;
    bool compiler;
    bool system;
    bool vendor;
    bool gate;
    struct id_map spelled;
    bool has_header_place;
    size_t header_place;
};

struct scanned_files {
    struct work work;
    struct names *names;
    const struct file_rules *rules;
    struct id_map by_path;
    struct list files;
};

struct file_request {
    struct list system_roots;
    struct list vendor_markers;
    struct list gate_markers;
    const char *product_cell;
    const char *product_root;
    const char *out;
};

bool file_rules_open(struct work work, const struct file_request *request, struct file_rules *rules);
bool file_rules_open_product(struct work work, const struct file_request *request, struct file_rules *rules);
struct scanned_file *scanned_files_find(struct scanned_files *files, struct text path);
struct scanned_file *scanned_files_known(const struct scanned_files *files, unsigned path_name);
bool scanned_files_show(struct scanned_files *files, struct scanned_file *file);
bool path_is_gate(struct arena *arena, const struct file_rules *rules, struct text path);
bool path_is_below_roots(struct arena *arena, const struct file_rules *rules, struct text path);
bool path_below_deepest_root(struct arena *arena, const struct file_rules *rules, struct text path, struct text *relative);
struct text path_below_first_root(struct arena *arena, const struct file_rules *rules, struct text path);

#endif
