#ifndef RIGOR_SCAN_CONTRACT_SCAN_H
#define RIGOR_SCAN_CONTRACT_SCAN_H

#include "contract_types.h"
#include "contract_uses.h"

struct contract_scan {
    struct unit_scan *scan;
    struct text_set contract_files;
    struct text_set glue_files;
    struct id_map declared;
    struct id_map file_scope;
    struct list typedefs;
    struct list tags;
    struct contract_names names;
    struct fact_rows found;
    struct list records;
    struct id_map function_rows;
    struct list functions;
};

typedef void contract_visit(struct contract_scan *contract, const struct node *node);

void contract_walk(struct contract_scan *contract, contract_visit *visit);
struct text contract_handle_of(const struct contract_scan *contract, const struct node *node);

#endif
