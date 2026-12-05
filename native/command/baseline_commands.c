#include "baseline_commands.h"

#include "approval_sign.h"
#include "baseline_approvals.h"
#include "baseline_seed.h"
#include "baselines_snapshot.h"
#include "cli.h"
#include "directory.h"
#include "files.h"
#include "native_text.h"
#include "product_layout.h"
#include "sha256.h"

enum { SEED_PRODUCT, SEED_CHECK, SEED_RESULT, SEED_COMMIT, SEED_KEY, SEED_APPROVALS, SEED_REASON, SEED_OPTIONS };
enum { DIGEST_PRODUCT, DIGEST_OPTIONS };

static const struct option_spec seed_options[] = {
    {"--product", OPTION_VALUE, 1, true},    {"--check", OPTION_VALUE, 1, true}, {"--result", OPTION_VALUE, 1, true},
    {"--repo-sha", OPTION_VALUE, 1, false},  {"--key", OPTION_VALUE, 1, false},  {"--approvals", OPTION_VALUE, 1, false},
    {"--reason", OPTION_VALUE, 1, false}};
static const struct option_spec digest_options[] = {{"--product", OPTION_VALUE, 1, true}};

static const struct option_parser seed_parser = {"rigor baseline seed",
                                                 "usage: rigor baseline seed [-h] --product PRODUCT --check CHECK --result\n"
                                                 "                           RESULT [--repo-sha REPO_SHA] [--key KEY]\n"
                                                 "                           [--approvals APPROVALS] [--reason REASON]\n",
                                                 seed_options, SEED_OPTIONS};
static const struct option_parser digest_parser = {"rigor baseline digest", "usage: rigor baseline digest [-h] --product PRODUCT\n",
                                                   digest_options, DIGEST_OPTIONS};

struct seeding {
    struct command *command;
    struct text product;
    struct text check;
    struct text digest;
    struct text scope;
    const char *approvals;
    const char *key;
};

static struct pyaccess access_of(const struct command *command)
{
    return (struct pyaccess){command_arena(command), command_failure(command)};
}

static bool print_pair(struct command *command, const char *label, struct text value)
{
    struct buffer line;
    command_message(command, &line);
    buffer_add_string(&line, label);
    buffer_add_text(&line, value);
    return command_print(command, &line);
}

static bool seed_bytes(struct seeding *seeding, struct text *file)
{
    struct command *command = seeding->command;
    struct product_config product;
    struct json_value *document = NULL;
    struct baseline entries;
    if (!product_load(&command->context, command_option(command, SEED_PRODUCT), &product) ||
        !judge_read_json(&command->context, command_option(command, SEED_RESULT), &document)) {
        return false;
    }
    seeding->product = product.name;
    return baseline_seed_entries(access_of(command), seeding->check, document, &entries) &&
           baseline_seed_render(access_of(command), seeding->check, &entries, file);
}

static bool write_seeded(struct seeding *seeding, struct text file, struct buffer *line)
{
    struct arena *arena = command_arena(seeding->command);
    struct failure *failure = command_failure(seeding->command);
    const char *folder = directory_join(arena, path_parent(arena, command_option(seeding->command, SEED_PRODUCT)), text_of(baselines_directory));
    const char *base = directory_join(arena, folder, seeding->check);
    const char *current = files_with_suffix(arena, base, baselines_suffix);
    const char *versions = files_with_suffix(arena, base, baselines_versions_suffix);
    struct buffer digest;
    buffer_start(&digest, arena);
    sha256_hex(&digest, file);
    seeding->digest = buffer_text(&digest);
    const char *version = files_with_suffix(arena, directory_join(arena, versions, seeding->digest), baselines_suffix);
    command_message(seeding->command, line);
    buffer_add_string(line, "wrote ");
    buffer_add_text(line, native_text_decode(arena, current));
    buffer_add_string(line, " and ");
    buffer_add_text(line, native_text_decode(arena, version));
    return files_make_directories(arena, versions, true, failure) && file_write_atomic(arena, current, file, failure) &&
           file_write_atomic(arena, version, file, failure);
}

static bool print_sign_step(const struct seeding *seeding)
{
    const char *commit = command_option(seeding->command, SEED_COMMIT);
    struct buffer line;
    command_message(seeding->command, &line);
    buffer_add_string(&line, "sign: gate/rigor approve --kind ");
    buffer_add_string(&line, baselines_approval_kind);
    buffer_add_string(&line, " --scope '");
    buffer_add_text(&line, seeding->scope);
    buffer_add_string(&line, "' --reason REASON --repo-sha ");
    buffer_add_text(&line, commit == NULL || commit[0] == '\0' ? text_of("<graded commit>") : command_option_text(seeding->command, SEED_COMMIT));
    buffer_add_string(&line, " --key KEY --out DIR");
    return command_print(seeding->command, &line);
}

static bool sign_seeded(const struct seeding *seeding)
{
    struct command *command = seeding->command;
    bool own_reason = command_option(command, SEED_REASON) != NULL;
    struct approval_request request = {.kind = text_of(baselines_approval_kind),
                                       .scope = seeding->scope,
                                       .reason = own_reason ? command_option_text(command, SEED_REASON)
                                                            : text_of("baseline seeded when the check landed (#35)"),
                                       .commit = command_option_text(command, SEED_COMMIT),
                                       .key = seeding->key,
                                       .directory = seeding->approvals};
    const char *path = NULL;
    if (!approval_sign_create((struct signing){command_arena(command), command_failure(command)}, &request, &path) ||
        !print_pair(command, "approval: ", native_text_decode(command_arena(command), path))) {
        return false;
    }
    struct buffer line;
    command_message(command, &line);
    buffer_add_string(&line, "needs a human countersignature: gate/rigor countersign --approval ");
    buffer_add_text(&line, native_text_decode(command_arena(command), path));
    buffer_add_string(&line, " --key <the human key of gate/human_signers>");
    return command_print(command, &line);
}

static bool print_removals(const struct seeding *seeding, const struct named_versions *named)
{
    struct command *command = seeding->command;
    struct arena *arena = command_arena(command);
    struct buffer line;
    command_message(command, &line);
    buffer_add_string(&line, "then remove the approval of the previous version of ");
    buffer_add_text(&line, seeding->product);
    buffer_add_byte(&line, ' ');
    buffer_add_text(&line, seeding->check);
    buffer_add_string(&line, ": one signed version per product and check (docs/baselines.md)");
    if (!command_print(command, &line)) {
        return false;
    }
    for (size_t i = 0; i < named->count; i++) {
        const char *path = files_with_suffix(arena, directory_join(arena, seeding->approvals, named->items[i].stem), ".json");
        if (!text_equal(named->items[i].digest, seeding->digest) && !print_pair(command, "remove: ", native_text_decode(arena, path))) {
            return false;
        }
    }
    return true;
}

static bool print_steps(struct seeding *seeding)
{
    struct command *command = seeding->command;
    struct arena *arena = command_arena(command);
    struct named_versions named;
    struct text prefix = baselines_version_scope(arena, seeding->product, seeding->check, text_of(""));
    seeding->scope = baselines_version_scope(arena, seeding->product, seeding->check, seeding->digest);
    return print_pair(command, "sha256: ", seeding->digest) && print_pair(command, "scope: ", seeding->scope) &&
           baseline_approvals_versions(access_of(command), seeding->approvals, prefix, &named) &&
           (seeding->key == NULL ? print_sign_step(seeding) : sign_seeded(seeding)) && print_removals(seeding, &named);
}

static bool run_seed(struct command *command, int *exit_code)
{
    struct seeding seeding = {.command = command,
                              .check = command_option_text(command, SEED_CHECK),
                              .approvals = command_option(command, SEED_APPROVALS),
                              .key = command_option(command, SEED_KEY)};
    struct text file;
    struct buffer line;
    *exit_code = EXIT_PASS;
    if (seeding.key != NULL && (command_option(command, SEED_COMMIT) == NULL || seeding.approvals == NULL)) {
        return judge_internal_error(&command->context, text_of("baseline seed: --key needs --repo-sha and --approvals"));
    }
    return seed_bytes(&seeding, &file) && write_seeded(&seeding, file, &line) && command_print(command, &line) && print_steps(&seeding);
}

static bool run_digest(struct command *command, int *exit_code)
{
    struct arena *arena = command_arena(command);
    struct product_config product;
    struct text digest;
    const char *path = NULL;
    *exit_code = EXIT_PASS;
    return product_load(&command->context, command_option(command, DIGEST_PRODUCT), &product) &&
           files_absolute(arena, command_option(command, DIGEST_PRODUCT), &path, command_failure(command)) &&
           baselines_snapshot(access_of(command), path_parent(arena, path), NULL, &digest) &&
           print_pair(command, "", digest.length > 0 ? digest : text_of("none"));
}

const struct command_entry baseline_seed_command = {"baseline", "seed", &seed_parser, NULL, run_seed};
const struct command_entry baseline_digest_command = {"baseline", "digest", &digest_parser, NULL, run_digest};
