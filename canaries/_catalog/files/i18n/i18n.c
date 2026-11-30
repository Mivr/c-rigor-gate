#include "i18n.h"

const char *i18n_text(const i18n_catalog_t *c, uint8_t lang, uint16_t msgid)
{
    if (c == NULL || lang >= c->n_langs || msgid >= c->n_msgs) {
        return NULL;
    }
    return c->str[(size_t)msgid * c->n_langs + lang];
}
