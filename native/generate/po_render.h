#ifndef RIGOR_PO_RENDER_H
#define RIGOR_PO_RENDER_H

#include "po_catalog.h"

struct text po_render_header(const struct po_catalog *catalog, struct text runtime_header);
struct text po_render_source(const struct po_catalog *catalog, struct text header);

#endif
