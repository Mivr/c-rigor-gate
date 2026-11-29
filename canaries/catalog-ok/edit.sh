set -eu
cp -r "$CANARY_DIR/../_catalog/files/." .
# #34: i18n_format takes a byte buffer followed by its size (`char *out, size_t cap`), so its facts make //i18n:i18n a
# parser, which must be fuzzed: a green product has a c_fuzz target for it. The input is the message template.
mkdir fz
cat > fz/BUCK <<'CANARY_EOF'
load("@gate//rules:c.bzl", "c_fuzz")

c_fuzz(name = "i18n_fuzz", srcs = ["i18n_fuzz.c"], deps = ["//i18n:i18n"])
CANARY_EOF
cat > fz/i18n_fuzz.c <<'CANARY_EOF'
#include <stddef.h>
#include <stdint.h>

#include "i18n/i18n.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

/* The input bytes (up to 64, to the first NUL) are the one template of a one-language catalog with one integer
 * argument; the output buffer is small on purpose, so the overflow path runs too. */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char text[65];
    char out[16];
    size_t n = size < 64U ? size : 64U;
    size_t k;
    for (k = 0; k < n; k++) {
        text[k] = (char)data[k];
    }
    text[n] = '\0';
    const char *const str[1] = {text};
    const uint8_t n_args[1] = {1};
    const i18n_catalog_t catalog = {1, 1, str, n_args};
    const i18n_arg_t arg[1] = {{I18N_INT, -42, NULL}};
    return i18n_format(&catalog, 0, 0, arg, 1, out, sizeof out) == 2 ? -1 : 0;
}
CANARY_EOF
