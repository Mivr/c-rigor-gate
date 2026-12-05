#ifndef RIGOR_EVENT_LOG_H
#define RIGOR_EVENT_LOG_H

#include "arena.h"
#include "failure.h"
#include "json.h"

enum event_command { EVENT_BXL, EVENT_BUILD };

struct event_log {
    const char *path;
    enum event_command command;
};

struct verification {
    struct text target;
    struct text errors;
    long long code;
    bool was_run;
    bool has_failed;
};

struct event_summary {
    size_t executed;
    size_t cached;
    struct json_value *platforms;
    struct verification *verifications;
    size_t verification_count;
    struct text farm_failure;
};

bool event_log_read(struct arena *arena, const struct event_log *log, struct event_summary *summary, struct failure *failure);

#endif
