#ifndef RIGOR_SCAN_CONTRACT_RECORDS_H
#define RIGOR_SCAN_CONTRACT_RECORDS_H

#include "contract_scan.h"

void contract_records_find(struct contract_scan *contract);
bool contract_records_allow(const struct contract_scan *contract, const struct node *field);

#endif
