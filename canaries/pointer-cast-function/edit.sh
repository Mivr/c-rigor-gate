set -eu
printf '\ntypedef void (*util_cb_t)(void);\nutil_cb_t util_fn_cast(void (*handler)(int));\nutil_cb_t util_fn_cast(void (*handler)(int)) {\n    return (util_cb_t)(void *)handler;\n}\n' >> util/util.c
