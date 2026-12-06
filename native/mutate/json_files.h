#ifndef RIGOR_JSON_FILES_H
#define RIGOR_JSON_FILES_H

#include "json.h"
#include "pyaccess.h"
#include "work.h"

struct pyaccess json_access(struct work work);
bool json_parse_line(struct work work, struct text line, struct json_value **value);
bool json_file_read(struct work work, const char *path, struct json_value **value);
bool json_file_name(struct work work, const struct json_value *path, const char **name);
bool json_file_read_at(struct work work, const struct json_value *path, struct json_value **value);
bool json_file_bytes(struct work work, const struct json_value *value, struct text *contents);
bool json_file_write(struct work work, const char *path, const struct json_value *value);
struct json_value *json_file_hash(struct work work, const char *path);

#endif
