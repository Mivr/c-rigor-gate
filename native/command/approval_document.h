#ifndef RIGOR_APPROVAL_DOCUMENT_H
#define RIGOR_APPROVAL_DOCUMENT_H

#include "json.h"
#include "signatures.h"

bool approval_document_is_kind(const struct json_value *value);
bool approval_document_parse(struct signing signing, struct text data, struct json_value **document);
struct json_value *approval_document_resolved(struct arena *arena, struct json_value *valid, struct json_value *problems);
struct json_value *approval_document_error(struct arena *arena, struct text error);

#endif
