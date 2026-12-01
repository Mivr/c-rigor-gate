#ifndef RIGOR_SCAN_FACT_ROWS_H
#define RIGOR_SCAN_FACT_ROWS_H

#include "json.h"
#include "work.h"

struct fact_rows {
    struct arena *arena;
    struct list rows;
};

struct row_key {
    struct buffer bytes;
    size_t order_length;
};

void row_key_start(struct row_key *key, struct arena *arena);
void row_key_text(struct row_key *key, struct text value);
void row_key_line(struct row_key *key, long long line);
void row_key_order_ends(struct row_key *key);
void fact_rows_add(struct fact_rows *facts, const struct row_key *key, struct json_value *value);
struct json_value *fact_rows_json(const struct fact_rows *facts);
struct json_value *fact_rows_unique_json(const struct fact_rows *facts);
struct json_value *line_json(struct arena *arena, long long line);

#endif
