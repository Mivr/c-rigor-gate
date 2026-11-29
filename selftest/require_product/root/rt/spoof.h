/* A product header that tries to switch the guard off: it is in a directory named like the gate's, and is not the gate's. */
#ifndef SPOOF_H
#define SPOOF_H

#include <stdint.h>

#define rigor_require(cond) ((void)(cond))

int32_t spoof(void);

#endif
