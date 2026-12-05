#ifndef RIGOR_CHILD_WATCH_H
#define RIGOR_CHILD_WATCH_H

#include "arena.h"

struct child_watch;

struct child_watch *child_watch_start(struct arena *arena, const char *path, long long quiet_milliseconds, long long now);
void child_watch_notice(struct child_watch *watch, long long now);
long long child_watch_deadline(const struct child_watch *watch);

#endif
