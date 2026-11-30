set -eu
# #31: //util:util was the L2 module of the base product, where a surviving mutant was an info finding. A new
# function no test checks now leaves survivors, and every survivor is an error.
printf '\nint32_t util_twice(int32_t a);\nint32_t util_twice(int32_t a) {\n    return a + a;\n}\n' >> util/util.c
