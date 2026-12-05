#ifndef RIGOR_SCAN_UNIT_FILES_H
#define RIGOR_SCAN_UNIT_FILES_H

#include "scanned_files.h"

enum { NO_LINE = -1 };

struct source_bytes {
    struct text data;
    size_t *newlines;
    size_t newline_count;
    size_t line_count;
    size_t longest_line;
};

struct unit_file {
    struct text path;
    struct text shown;
    struct text vendor_library;
    struct source_bytes source;
    bool is_shown;
    bool is_read;
    bool compiler;
    bool system;
    bool gate;
    bool located;
};

struct unit_files {
    struct work work;
    struct names *names;
    const struct file_rules *rules;
    struct id_map by_path;
    struct list files;
};

struct unit_file *unit_files_find(struct unit_files *files, struct text path);
struct unit_file *unit_files_at(const struct unit_files *files, size_t index);
struct text unit_files_show(struct unit_files *files, struct unit_file *file);
bool unit_files_read(struct unit_files *files, struct unit_file *file);
long long source_line(const struct source_bytes *source, size_t offset);

#endif
