#include "user.h"
#include "selftest/scratch_pf/shape.h"
int32_t user_area(int32_t w, int32_t h) { struct shape s = { w, h }; return s.w * s.h; }
