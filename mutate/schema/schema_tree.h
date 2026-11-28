/* The process tree of a mutant run (T142, docs/mutate-schema.md "Limits and the process tree").
 *
 * The fork loop of schema_rt.c runs one mutant at a time in a child. That child is a ctest runner, which forks one
 * process per test and puts it in a process group of its own (`setpgid(0, 0)` in ctest/ctest.c); a test may fork again,
 * start a session, or leave an orphan. So "the mutant" is every descendant of the fork loop, whatever its group or
 * session. The fork loop makes itself a child subreaper: an orphaned descendant becomes its child, can be found by its
 * parent chain in /proc, killed and reaped. Nothing here allocates; the tables are static.
 */
#ifndef RIGOR_SCHEMA_TREE_H
#define RIGOR_SCHEMA_TREE_H

#include <sys/types.h>

/* Once, before the first fork: become a child subreaper, block SIGCHLD (so rigor_tree_nap can wait for it) and check
 * that /proc shows this process under its own pid. 0, or -1 when the tree could not be controlled here. */
int rigor_tree_init(void);

/* In a forked child, before it becomes the test run: give it back the signal mask the fork loop started with. */
int rigor_tree_child(void);

/* CPU time, in ms, that the live and the not yet reaped descendants have used, the reaped children of each included. */
int rigor_tree_cpu_ms(long *ms);

/* Sleep at most `ms`; returns early when a child changed state. */
void rigor_tree_nap(long ms);

/* Kill (SIGKILL) and reap every descendant until none is left. 0, or -1 when some could not be reaped. A tree that has
 * already ended costs one waitpid. */
int rigor_tree_reap(void);

#endif
