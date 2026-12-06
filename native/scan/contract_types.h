#ifndef RIGOR_SCAN_CONTRACT_TYPES_H
#define RIGOR_SCAN_CONTRACT_TYPES_H

#include "text_set.h"

enum contract_type_use { CONTRACT_TYPE_FINE, CONTRACT_TYPE_OFF_LIST, CONTRACT_TYPE_NOT_POINTER };

struct contract_names {
    struct text_set typedefs;
    struct text_set tags;
};

struct contract_type_verdict {
    enum contract_type_use use;
    struct text name;
};

struct contract_type_verdict contract_type_judge(const struct contract_names *names, struct text type);
enum contract_holding { CONTRACT_HOLDS_NONE, CONTRACT_HOLDS_HANDLE, CONTRACT_HOLDS_ARRAY };

struct text contract_type_handle(const struct contract_names *names, struct text type);
enum contract_holding contract_type_holding(const struct contract_names *names, struct text type);
bool contract_type_reaches_handle(const struct contract_names *names, struct text type);
bool contract_type_mentions_handle(const struct contract_names *names, struct text type);
bool contract_type_has_typeof(struct text type);
struct text contract_code_name(const struct contract_names *names, struct text code);
bool contract_type_is_open(const struct contract_names *names, struct text type);

#endif
