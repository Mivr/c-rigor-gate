#ifndef I18N_H
#define I18N_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint16_t n_msgs;
    uint8_t n_langs;
    const char *const *str;
    const uint8_t *n_args;
} i18n_catalog_t;

const char *i18n_text(const i18n_catalog_t *c, uint8_t lang, uint16_t msgid);

#endif
