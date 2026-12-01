#define _POSIX_C_SOURCE 200809L

#include "interrupts.h"

#include <signal.h>
#include <stddef.h>

static const int interrupting[] = {SIGHUP, SIGINT, SIGQUIT, SIGTERM};

enum { INTERRUPTING_COUNT = sizeof interrupting / sizeof interrupting[0] };

static volatile sig_atomic_t has_come = 0;

static void note(int number)
{
    has_come = number;
}

void interrupts_catch(void)
{
    for (size_t i = 0; i < INTERRUPTING_COUNT; i++) {
        struct sigaction action;
        if (sigaction(interrupting[i], NULL, &action) == 0 && action.sa_handler != SIG_IGN) {
            action.sa_handler = note;
            action.sa_flags = 0;
            sigaction(interrupting[i], &action, NULL);
        }
    }
}

bool interrupts_came(void)
{
    return has_come != 0;
}

bool interrupts_end(void)
{
    for (size_t i = 0; i < INTERRUPTING_COUNT; i++) {
        signal(interrupting[i], SIG_IGN);
    }
    bool came = interrupts_came();
    has_come = 0;
    return came;
}
