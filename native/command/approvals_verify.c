#include "approvals_verify.h"

#include "approval_document.h"
#include "approval_names.h"
#include "directory.h"
#include "file_io.h"
#include "files.h"
#include "git_run.h"
#include "human_signers.h"
#include "native_text.h"
#include "repo_path.h"
#include "sha256.h"

#include <string.h>
#include <sys/stat.h>

enum { STEM_LENGTH = 64 };

struct verification {
    struct signing signing;
    const struct approval_sources *sources;
    struct json_value *valid;
    struct json_value *problems;
};

struct checked_approval {
    struct text stem;
    const char *json_path;
    struct text data;
    struct json_value *document;
};

static bool refuse_path(struct signing signing, const char *before, const char *path)
{
    struct buffer message;
    buffer_start(&message, signing.arena);
    buffer_add_string(&message, before);
    buffer_add_text(&message, native_text_decode(signing.arena, path));
    return failure_raise(signing.failure, "InternalError", buffer_text(&message));
}

static void add_problem(struct verification *verification, struct text name, const char *reason)
{
    struct arena *arena = verification->signing.arena;
    struct json_value *finding = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, finding, "file", json_string(arena, repo_path_display(arena, name)));
    json_put_literal(arena, finding, "reason", json_literal(arena, reason));
    json_put_literal(arena, finding, "rule", json_literal(arena, "forged-approval"));
    json_put_literal(arena, finding, "severity", json_literal(arena, "error"));
    json_append(arena, verification->problems, finding);
}

static void add_strangers(struct verification *verification, const struct directory_listing *listing)
{
    for (size_t i = 0; i < listing->count; i++) {
        if (!approval_names_is_approval_file(listing->names[i])) {
            add_problem(verification, listing->names[i], "unrecognised-file");
        }
    }
}

static struct text stem_of(struct text name)
{
    return (struct text){name.bytes, STEM_LENGTH};
}

static bool is_json_name(struct text name)
{
    return approval_names_is_approval_file(name) && text_ends_with(name, text_of(".json"));
}

static struct text_set stems_of(struct arena *arena, const struct directory_listing *listing)
{
    struct text *stems = arena_allocate(arena, (listing->count + 1) * sizeof *stems);
    size_t count = 0;
    for (size_t i = 0; i < listing->count; i++) {
        if (is_json_name(listing->names[i])) {
            stems[count++] = stem_of(listing->names[i]);
        }
    }
    struct text_set set;
    text_set_build(arena, stems, count, &set);
    return set;
}

static void add_orphans(struct verification *verification, const struct directory_listing *listing, const struct text_set *stems)
{
    for (size_t i = 0; i < listing->count; i++) {
        struct text name = listing->names[i];
        if (approval_names_is_approval_file(name) && !is_json_name(name) && !text_set_has(stems, stem_of(name))) {
            add_problem(verification, name, "orphan-signature");
        }
    }
}

static bool rejected_reason(const struct verification *verification, struct signature_check check, const char **reason)
{
    bool by_agent = false;
    check.signers_path = verification->sources->allowed_signers;
    if (!signatures_made_by_listed_key(verification->signing, &check, &by_agent)) {
        return false;
    }
    *reason = by_agent ? "signer-role-insufficient" : "human-signature-rejected";
    return true;
}

static bool human_reason(const struct verification *verification, const struct checked_approval *approval, const char **reason)
{
    struct signing signing = verification->signing;
    struct signature_check check = {approval->data, files_with_suffix(signing.arena, approval->json_path, ".human.sig"),
                                    verification->sources->human_signers, signatures_human_namespace};
    mode_t type = 0;
    if (!files_look_behind(signing.arena, check.signature_path, &type, signing.failure)) {
        return false;
    }
    if (!S_ISREG(type)) {
        *reason = "human-signature-missing";
        return true;
    }
    bool accepted = false;
    if (!signatures_have_signer(signing, &check, &accepted)) {
        return false;
    }
    return accepted || rejected_reason(verification, check, reason);
}

static bool signed_reason(const struct verification *verification, struct checked_approval *approval, const char **reason)
{
    struct signing signing = verification->signing;
    struct signature_check check = {approval->data, files_with_suffix(signing.arena, approval->json_path, ".sig"),
                                    verification->sources->allowed_signers, signatures_approval_namespace};
    bool accepted = false;
    if (!signatures_have_signer(signing, &check, &accepted)) {
        return false;
    }
    if (!accepted) {
        *reason = "signature-rejected";
        return true;
    }
    if (!approval_document_parse(signing, approval->data, &approval->document)) {
        return false;
    }
    if (approval->document == NULL) {
        *reason = "malformed";
        return true;
    }
    return human_reason(verification, approval, reason);
}

static bool file_reason(struct signing signing, const struct checked_approval *approval, const char **reason)
{
    const char *signature = files_with_suffix(signing.arena, approval->json_path, ".sig");
    mode_t type = 0;
    mode_t signature_type = 0;
    if (!files_look(signing.arena, approval->json_path, &type, signing.failure) ||
        !files_look_behind(signing.arena, signature, &signature_type, signing.failure)) {
        return false;
    }
    *reason = S_ISREG(signature_type) ? NULL : "unsigned";
    *reason = S_ISREG(type) ? *reason : "unrecognised-file";
    return true;
}

static bool is_named_by_hash(struct arena *arena, const struct checked_approval *approval)
{
    struct buffer digest;
    buffer_start(&digest, arena);
    sha256_hex(&digest, approval->data);
    return text_equal(buffer_text(&digest), approval->stem);
}

static bool check_approval(const struct verification *verification, struct checked_approval *approval, const char **reason)
{
    struct signing signing = verification->signing;
    if (!file_reason(signing, approval, reason)) {
        return false;
    }
    if (*reason != NULL) {
        return true;
    }
    if (!file_read(signing.arena, approval->json_path, &approval->data, signing.failure)) {
        return files_failed_as_bytes(signing.arena, approval->json_path, signing.failure);
    }
    if (!is_named_by_hash(signing.arena, approval)) {
        *reason = "name-mismatch";
        return true;
    }
    return signed_reason(verification, approval, reason);
}

static bool applies(const struct verification *verification, const struct checked_approval *approval, bool *answer)
{
    struct text commit = json_get_literal(approval->document, "repo_sha")->string;
    struct git git = {verification->signing.arena, verification->signing.failure, verification->sources->repository};
    *answer = false;
    return git_commit_exists(&git, commit, answer) &&
           (!*answer || git_is_ancestor(&git, commit, verification->sources->head, answer));
}

static bool keep_applicable(struct verification *verification, const struct checked_approval *approval)
{
    struct arena *arena = verification->signing.arena;
    bool applicable = false;
    if (!applies(verification, approval, &applicable)) {
        return false;
    }
    if (applicable) {
        json_put_literal(arena, approval->document, "stem", json_string(arena, approval->stem));
        json_append(arena, verification->valid, approval->document);
    }
    return true;
}

static bool take_approval(struct verification *verification, struct text stem)
{
    struct arena *arena = verification->signing.arena;
    struct buffer name;
    buffer_start(&name, arena);
    buffer_add_text(&name, stem);
    buffer_add_string(&name, ".json");
    struct checked_approval approval = {.stem = stem,
                                        .json_path = directory_join(arena, verification->sources->directory, buffer_text(&name))};
    const char *reason = NULL;
    if (!check_approval(verification, &approval, &reason)) {
        return false;
    }
    if (reason == NULL) {
        return keep_applicable(verification, &approval);
    }
    add_problem(verification, buffer_text(&name), reason);
    return true;
}

static bool verify_names(struct verification *verification, const struct directory_listing *listing)
{
    const struct approval_sources *sources = verification->sources;
    struct signing signing = verification->signing;
    if (!file_is_regular(sources->allowed_signers)) {
        return refuse_path(signing, "allowed_signers file not found: ", sources->allowed_signers);
    }
    if (!human_signers_check(signing, sources->human_signers, sources->allowed_signers)) {
        return false;
    }
    struct text_set stems = stems_of(signing.arena, listing);
    add_strangers(verification, listing);
    add_orphans(verification, listing, &stems);
    for (size_t i = 0; i < stems.count; i++) {
        if (!take_approval(verification, stems.items[i])) {
            return false;
        }
    }
    return true;
}

struct json_value *approvals_verify(struct signing signing, const struct approval_sources *sources)
{
    struct verification verification = {signing, sources, json_new(signing.arena, JSON_ARRAY),
                                        json_new(signing.arena, JSON_ARRAY)};
    struct directory_listing listing = {NULL, 0};
    if (sources->directory != NULL) {
        if (!directory_exists(sources->directory)) {
            refuse_path(signing, "approvals path is not a directory: ", sources->directory);
            return NULL;
        }
        if (!directory_list(signing.arena, sources->directory, &listing, signing.failure)) {
            files_failed_as_bytes(signing.arena, sources->directory, signing.failure);
            return NULL;
        }
        if (listing.count > 0 && !verify_names(&verification, &listing)) {
            return NULL;
        }
    }
    return approval_document_resolved(signing.arena, verification.valid, verification.problems);
}
