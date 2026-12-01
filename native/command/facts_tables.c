#include "facts_tables.h"

#include "gate_files.h"
#include "grade_policy.h"

bool facts_tables_load(struct command *command, struct facts_paths paths, struct facts_tables *tables)
{
    struct arena *arena = command_arena(command);
    struct failure *failure = command_failure(command);
    const struct grade_policy_source source = {paths.policy, 0};
    const char *third = NULL;
    return grade_policy_load(&command->context, source, &tables->document) && facts_load_directory(arena, paths.facts, &tables->facts, failure) &&
           structure_load_directory(arena, paths.structure, &tables->structures, failure) &&
           gate_files_third_party((struct signing){arena, failure}, &third) && third_party_load(arena, third, &tables->third, failure);
}

bool facts_tables_check(struct command *command, struct facts_tables *tables)
{
    return policy_tables_read(&command->context, tables->document, &tables->tables) && policy_tables_check_labels(&command->context, &tables->tables);
}
