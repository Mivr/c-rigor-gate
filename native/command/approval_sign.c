#include "approval_sign.h"

#include "approval_document.h"
#include "approval_names.h"
#include "buffer.h"
#include "directory.h"
#include "files.h"
#include "git_run.h"
#include "json_write.h"
#include "native_text.h"
#include "pyrepr.h"
#include "sha256.h"

static bool refuse(struct signing signing, const char *message)
{
    return failure_raise(signing.failure, "InternalError", text_of(message));
}

static bool check_request(struct signing signing, const struct approval_request *request)
{
    if (!approval_document_is_kind(json_string(signing.arena, request->kind))) {
        struct buffer message;
        buffer_start(&message, signing.arena);
        buffer_add_string(&message, "unknown approval kind: ");
        pyrepr_text(&message, request->kind);
        return failure_raise(signing.failure, "InternalError", buffer_text(&message));
    }
    if (request->scope.length == 0 || request->reason.length == 0) {
        return refuse(signing, "scope and reason must be non-empty");
    }
    return git_is_commit_id(request->commit) || refuse(signing, "repo-sha must be a full lowercase 40-hex commit id");
}

static bool request_bytes(struct signing signing, const struct approval_request *request, struct text *data)
{
    struct json_value *document = json_new(signing.arena, JSON_OBJECT);
    json_put_literal(signing.arena, document, "kind", json_string(signing.arena, request->kind));
    json_put_literal(signing.arena, document, "scope", json_string(signing.arena, request->scope));
    json_put_literal(signing.arena, document, "reason", json_string(signing.arena, request->reason));
    json_put_literal(signing.arena, document, "repo_sha", json_string(signing.arena, request->commit));
    return json_canonical_bytes(signing.arena, document, data, signing.failure);
}

static bool sign_written(struct signing signing, const char *json_path, const char *key, struct text data)
{
    struct text signature;
    if (!signatures_sign_approval(signing, key, data, &signature)) {
        return false;
    }
    if (signature.length == 0) {
        return refuse(signing, "ssh-keygen could not sign the approval");
    }
    return file_write_atomic(signing.arena, files_with_suffix(signing.arena, json_path, ".sig"), signature, signing.failure);
}

static bool remove_unsigned(struct signing signing, const char *json_path)
{
    struct failure problem;
    failure_clear(&problem);
    if (!file_remove_if_present(signing.arena, json_path, &problem) ||
        !file_remove_if_present(signing.arena, files_with_suffix(signing.arena, json_path, ".sig"), &problem)) {
        *signing.failure = problem;
    }
    return false;
}

bool approval_sign_create(struct signing signing, const struct approval_request *request, const char **path)
{
    struct text data;
    if (!check_request(signing, request) || !request_bytes(signing, request, &data) ||
        !files_make_directories(signing.arena, request->directory, true, signing.failure)) {
        return false;
    }
    struct buffer name;
    buffer_start(&name, signing.arena);
    sha256_hex(&name, data);
    buffer_add_string(&name, ".json");
    *path = directory_join(signing.arena, request->directory, buffer_text(&name));
    if (!file_write_atomic(signing.arena, *path, data, signing.failure)) {
        return false;
    }
    return sign_written(signing, *path, request->key, data) || remove_unsigned(signing, *path);
}

static bool is_named_approval(struct signing signing, struct text name, struct text data)
{
    struct buffer wanted;
    buffer_start(&wanted, signing.arena);
    sha256_hex(&wanted, data);
    buffer_add_string(&wanted, ".json");
    return approval_names_is_approval_file(name) && text_equal(name, buffer_text(&wanted));
}

bool approval_sign_counter(struct signing signing, const char *json_path, const char *key, const char **path)
{
    struct signature_check wanted = {.signature_namespace = signatures_human_namespace};
    if (!file_read(signing.arena, json_path, &wanted.data, signing.failure)) {
        return false;
    }
    if (!is_named_approval(signing, text_after_last(text_of(json_path), '/'), wanted.data)) {
        struct buffer message;
        buffer_start(&message, signing.arena);
        buffer_add_string(&message, "not an approval file named by its sha256: ");
        buffer_add_text(&message, native_text_decode(signing.arena, json_path));
        return failure_raise(signing.failure, "InternalError", buffer_text(&message));
    }
    struct text signature;
    if (!signatures_sign_text(signing, key, &wanted, &signature)) {
        return false;
    }
    *path = files_with_suffix(signing.arena, json_path, ".human.sig");
    return file_write_atomic(signing.arena, *path, signature, signing.failure);
}
