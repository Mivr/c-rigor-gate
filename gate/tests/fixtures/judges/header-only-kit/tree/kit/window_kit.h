#ifndef WINDOW_KIT_H
#define WINDOW_KIT_H
#include "window.h"
#include "ctest/ctest.h"
#define CHECK_WINDOW(t, x, want) (CHECK_EQ_I64((t), in_window((x), 10, 20), (want)))
#endif
