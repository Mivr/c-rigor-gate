#ifndef RIGOR_PROCESS_TREE_H
#define RIGOR_PROCESS_TREE_H

#include <stdbool.h>
#include <sys/resource.h>
#include <sys/types.h>

bool process_tree_adopt(void);
double process_tree_waited(pid_t session);
bool process_tree_kill(pid_t session);
bool process_tree_end(pid_t session, struct rusage *usage);

#endif
