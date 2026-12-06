#ifndef RIGOR_PERF_JUDGE_H
#define RIGOR_PERF_JUDGE_H

#include "json.h"
#include "pyaccess.h"

struct perf_records {
    struct json_value **items;
    size_t count;
    const struct json_value *probe;
};

enum perf_usable { PERF_USABLE, PERF_RECORD_BAD, PERF_UNAVAILABLE };

struct perf_measure {
    const char *cost_class;
    struct text first_size;
    struct text last_size;
};

bool perf_parse_records(struct pyaccess access, struct text path, struct text data, struct perf_records *records);
struct perf_records perf_records_of(struct json_value **items, size_t count);
bool perf_worker_counts(struct pyaccess access, const struct perf_records *records);
enum perf_usable perf_usable(const struct perf_records *records);
bool perf_limit(struct pyaccess access, const struct perf_measure *measure, struct text first_count, struct text *bound);
bool perf_exceeded(struct pyaccess access, struct text cost_class, const struct perf_records *records, struct json_value **found);
struct json_value *perf_status_of(struct arena *arena, const struct perf_records *records);

#endif
