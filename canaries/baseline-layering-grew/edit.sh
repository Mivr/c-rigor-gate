set -eu
# util_sign: a second core symbol across the data edge, so the edge has two edge-kind-violation findings.
printf '\nint32_t util_sign(int32_t value);\nint32_t util_sign(int32_t value) { return core_sign(value); }\n' >> util/util.c
grep -q 'core_sign(value)' util/util.c
