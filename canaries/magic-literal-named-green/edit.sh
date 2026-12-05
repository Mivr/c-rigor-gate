set -eu
perl -0pi -e 's/int \*util_make_ramp\(/enum { RAMP_STEP = 7 };\n\nint *util_make_ramp(/; s/    int v = 0;\n/    int v = RAMP_STEP - RAMP_STEP;\n/' util/util.c
grep -q 'int v = RAMP_STEP - RAMP_STEP;' util/util.c
