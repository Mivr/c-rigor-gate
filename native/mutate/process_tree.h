#ifndef RIGOR_PROCESS_TREE_H
#define RIGOR_PROCESS_TREE_H

#include <stdbool.h>
#include <sys/types.h>

void process_tree_adopt(void);
double process_tree_waited(pid_t runner, const char *ended);
double process_tree_processor(void);
void process_tree_kill(pid_t session);
void process_tree_end(pid_t session);

#endif
