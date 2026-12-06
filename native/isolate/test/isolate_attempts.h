#ifndef RIGOR_ISOLATE_ATTEMPTS_H
#define RIGOR_ISOLATE_ATTEMPTS_H

enum attempt_exit { attempt_held = 0, attempt_allowed = 10, attempt_denied = 11, attempt_forked_denied = 12, attempt_usage = 2 };

int isolate_attempt(int count, char **words);
int isolate_attempt_more(int count, char **words);
int isolate_attempt_read(int count, char **words);

#endif
