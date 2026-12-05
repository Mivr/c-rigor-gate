#ifndef RIGOR_SCAN_TOOL_H
#define RIGOR_SCAN_TOOL_H

#include "json.h"
#include "work.h"

enum tool_exit { TOOL_DONE = 0, TOOL_FAILED = 1, TOOL_MISUSED = 2 };

bool tool_is_value_error(const struct failure *failure);
bool tool_exit_with(struct work work, const char *prefix);
void tool_keep_failure(struct arena *arena, struct failure *failure);
enum tool_exit tool_report(const struct failure *failure);
bool tool_write_output(struct work work, const char *path, struct text contents);
bool tool_write_json(struct work work, const char *path, const struct json_value *document);

enum tool_exit cscan_main(struct work work, int argument_count, char **arguments);
enum tool_exit facts_modes_main(struct work work, int argument_count, char **arguments);
enum tool_exit facts_inert_main(struct work work, int argument_count, char **arguments);
enum tool_exit tp_facts_main(struct work work, int argument_count, char **arguments);
enum tool_exit structure_scan_main(struct work work, int argument_count, char **arguments);
enum tool_exit catalog_scan_main(struct work work, int argument_count, char **arguments);
enum tool_exit catalog_confirm_main(struct work work, int argument_count, char **arguments);
enum tool_exit catalog_lock_main(struct work work, int argument_count, char **arguments);

#endif
