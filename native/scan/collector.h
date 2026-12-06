#ifndef RIGOR_SCAN_COLLECTOR_H
#define RIGOR_SCAN_COLLECTOR_H

#include "attribute_tracker.h"
#include "escape_tracker.h"
#include "extension_tracker.h"
#include "file_scope_names.h"
#include "guard_tracker.h"
#include "scanned_files.h"
#include "store_tracker.h"
#include "toolchain_code.h"

struct product_macro {
    bool undefines;
    bool gate;
    unsigned name;
    struct place place;
    struct text rest;
    const struct scanned_file *file;
};

struct entered_header {
    size_t macro_count;
    struct scanned_file *file;
};

struct name_use {
    unsigned name;
    unsigned file;
    long long line;
};

struct collector {
    struct work work;
    struct names *names;
    struct scanned_files files;
    struct scanned_file *current;
    long long number;
    struct list stack;
    struct place place;
    long brace_depth;
    unsigned previous;
    struct extension_tracker extensions;
    unsigned previous_system;
    unsigned pending_call;
    struct attribute_tracker attributes;
    struct toolchain_code toolchain;
    struct file_scope_names file_scope;
    struct guard_tracker guards;
    struct store_tracker stores;
    struct escape_tracker escapes;
    struct list macros;
    struct list entered;
    struct id_map toolchain_macros;
    struct id_map declared;
    struct list uses;
    struct list call_sites;
    struct list calls;
    struct list pragmas;
    struct list attribute_facts;
    struct list identifiers;
    struct list gate_identifiers;
    struct list system_includes;
    struct list line_directives;
};

void collector_open(struct collector *collector, struct work work, struct names *names, const struct file_rules *rules);
bool collector_scan(struct collector *collector, struct text text);
bool collector_scan_file(struct collector *collector, const char *path);

#endif
