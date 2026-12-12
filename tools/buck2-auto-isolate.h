#pragma once

#include <sys/types.h>

int isolate_action(const char *work_root, uid_t uid);
int confine_action(void);
