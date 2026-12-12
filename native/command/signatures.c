#include "signatures.h"

#include "buffer.h"
#include "child.h"
#include "files.h"
#include "layout_text.h"
#include "pytext.h"

#include <string.h>

enum { SSH_TIMEOUT_SECONDS = 60, SSH_WORD_CAPACITY = 12 };

const char signatures_approval_namespace[] = "c-rigor-gate";
const char signatures_human_namespace[] = "c-rigor-gate-human";
const char signatures_verdict_namespace[] = "c-rigor-gate-verdict";

struct ssh_words {
    const char *items[SSH_WORD_CAPACITY];
};

static bool call_ssh_keygen(struct signing signing, const struct ssh_words *words, struct text input, struct child_result *result)
{
    struct text arguments[SSH_WORD_CAPACITY + 1] = {text_of("ssh-keygen")};
    size_t count = 1;
    while (count <= SSH_WORD_CAPACITY && words->items[count - 1] != NULL) {
        arguments[count] = text_of(words->items[count - 1]);
        count++;
    }
    const char *const environment[] = {"LC_ALL=C", NULL};
    struct child_call call = {arguments, count, 1, environment, &input, SSH_TIMEOUT_SECONDS, NULL, 0};
    return child_run_or_refuse(signing.arena, &call, result, signing.failure);
}

static bool find_principals(struct signing signing, const struct signature_check *check, struct text *principals)
{
    struct ssh_words words = {{"-Y", "find-principals", "-f", check->signers_path, "-s", check->signature_path}};
    struct child_result result;
    if (!call_ssh_keygen(signing, &words, text_of(""), &result)) {
        return false;
    }
    *principals = result.code == 0 ? layout_replaced(signing.arena, result.output) : text_of("");
    return true;
}

static bool verify(struct signing signing, const struct signature_check *check, struct text principal, bool *valid)
{
    if (memchr(principal.bytes, '\0', principal.length) != NULL) {
        return failure_raise(signing.failure, "ValueError", text_of("embedded null byte"));
    }
    const char *name = arena_copy(signing.arena, principal.bytes, principal.length);
    struct ssh_words words = {{"-Y", "verify", "-f", check->signers_path, "-I", name, "-n", check->signature_namespace, "-s",
                               check->signature_path}};
    struct child_result result;
    if (!call_ssh_keygen(signing, &words, check->data, &result)) {
        return false;
    }
    *valid = *valid || result.code == 0;
    return true;
}

bool signatures_have_signer(struct signing signing, const struct signature_check *check, bool *valid)
{
    struct text principals;
    *valid = false;
    if (!find_principals(signing, check, &principals)) {
        return false;
    }
    struct list lines = pytext_splitlines(signing.arena, principals);
    for (size_t i = 0; i < lines.count; i++) {
        struct text principal = list_text(&lines, i);
        if (pytext_strip(principal).length > 0 && !verify(signing, check, principal, valid)) {
            *valid = false;
            return false;
        }
    }
    return true;
}

bool signatures_made_by_listed_key(struct signing signing, const struct signature_check *check, bool *made)
{
    struct text principals;
    *made = false;
    if (!find_principals(signing, check, &principals)) {
        return false;
    }
    if (pytext_strip(principals).length == 0) {
        return true;
    }
    struct ssh_words words = {{"-Y", "check-novalidate", "-n", check->signature_namespace, "-s", check->signature_path}};
    struct child_result result;
    if (!call_ssh_keygen(signing, &words, check->data, &result)) {
        return false;
    }
    *made = result.code == 0;
    return true;
}

static bool sign_given(struct signing signing, const char *key, const struct signature_check *wanted, struct child_result *result)
{
    struct ssh_words words = {{"-Y", "sign", "-n", wanted->signature_namespace, "-f", key}};
    return call_ssh_keygen(signing, &words, wanted->data, result);
}

bool signatures_sign_text(struct signing signing, const char *key, const struct signature_check *wanted, struct text *signature)
{
    struct child_result result;
    if (!sign_given(signing, key, wanted, &result)) {
        return false;
    }
    *signature = result.output;
    return (result.code == 0 && result.output.length > 0) ||
           failure_raise(signing.failure, "InternalError", text_of("ssh-keygen could not countersign the approval"));
}

struct signed_bytes {
    const char *key;
    const char *signature_namespace;
    struct text data;
    const char *path;
};

static bool public_key_of(struct signing signing, const char *key, struct text *public_key)
{
    struct ssh_words words = {{"-y", "-f", key}};
    struct child_result result;
    *public_key = text_of("");
    if (!call_ssh_keygen(signing, &words, text_of(""), &result)) {
        return false;
    }
    struct list fields = pytext_split_words(signing.arena, result.output);
    if (result.code != 0 || fields.count < 2) {
        return true;
    }
    struct buffer line;
    buffer_start(&line, signing.arena);
    buffer_add_text(&line, list_text(&fields, 0));
    buffer_add_byte(&line, ' ');
    buffer_add_text(&line, list_text(&fields, 1));
    *public_key = buffer_text(&line);
    return true;
}

static bool write_signer(struct signing signing, const struct signed_bytes *wanted, struct text public_key, const char *signers)
{
    struct buffer line;
    buffer_start(&line, signing.arena);
    buffer_add_string(&line, "signer namespaces=\"");
    buffer_add_string(&line, wanted->signature_namespace);
    buffer_add_string(&line, "\" ");
    buffer_add_text(&line, public_key);
    buffer_add_byte(&line, '\n');
    return file_write_atomic(signing.arena, signers, buffer_text(&line), signing.failure);
}

static bool verify_candidate(struct signing signing, const struct signed_bytes *wanted, bool *valid)
{
    const char *signers = files_with_suffix(signing.arena, wanted->path, ".check-signers");
    const char *candidate = files_with_suffix(signing.arena, wanted->path, ".check-signature");
    struct ssh_words words = {{"-Y", "verify", "-f", signers, "-I", "signer", "-n", wanted->signature_namespace, "-s", candidate}};
    struct child_result result;
    if (!call_ssh_keygen(signing, &words, wanted->data, &result)) {
        return false;
    }
    *valid = result.code == 0;
    return true;
}

static bool signature_holds(struct signing signing, const struct signed_bytes *wanted, struct text signature, bool *valid)
{
    const char *signers = files_with_suffix(signing.arena, wanted->path, ".check-signers");
    const char *candidate = files_with_suffix(signing.arena, wanted->path, ".check-signature");
    struct text public_key;
    struct failure ignored;
    *valid = false;
    if (!public_key_of(signing, wanted->key, &public_key)) {
        return false;
    }
    if (public_key.length == 0) {
        return true;
    }
    bool checked = write_signer(signing, wanted, public_key, signers) && file_write_atomic(signing.arena, candidate, signature, signing.failure) &&
                   verify_candidate(signing, wanted, valid);
    failure_clear(&ignored);
    file_remove_if_present(signing.arena, signers, &ignored);
    file_remove_if_present(signing.arena, candidate, &ignored);
    return checked;
}

static bool keep_checked(struct signing signing, const struct signed_bytes *wanted, const struct child_result *result, bool *made)
{
    *made = false;
    if (result->code != 0 || result->output.length == 0) {
        return true;
    }
    return signature_holds(signing, wanted, result->output, made) &&
           (!*made || file_write_atomic(signing.arena, wanted->path, result->output, signing.failure));
}

bool signatures_sign_approval(struct signing signing, const char *key, struct text data, const char *path)
{
    const struct signature_check given = {.data = data, .signature_namespace = signatures_approval_namespace};
    const struct signed_bytes wanted = {key, signatures_approval_namespace, data, path};
    struct child_result result;
    bool made = false;
    return sign_given(signing, key, &given, &result) && keep_checked(signing, &wanted, &result, &made) &&
           (made || failure_raise(signing.failure, "InternalError", text_of("ssh-keygen could not sign the approval")));
}

static bool refuse_signing(struct signing signing, const struct child_result *result)
{
    bool said = result->code == 0 && result->output.length > 0;
    struct buffer message;
    buffer_start(&message, signing.arena);
    buffer_add_string(&message, "signing failed: ");
    buffer_add_text(&message, said ? text_of("the signature does not verify for the key") : pytext_strip(layout_replaced(signing.arena, result->errors)));
    return failure_raise(signing.failure, "InternalError", buffer_text(&message));
}

bool signatures_sign_verdict(struct signing signing, const char *key, struct text written, const char *path)
{
    const struct text arguments[] = {text_of("ssh-keygen"), text_of("-Y"), text_of("sign"), text_of("-n"), text_of(signatures_verdict_namespace),
                                     text_of("-f"), text_of(key)};
    struct child_call call = {.arguments = arguments, .count = sizeof arguments / sizeof arguments[0], .native_from = sizeof arguments / sizeof arguments[0],
                              .input = &written, .timeout_seconds = SSH_TIMEOUT_SECONDS};
    const struct signed_bytes wanted = {key, signatures_verdict_namespace, written, files_with_suffix(signing.arena, path, ".sig")};
    struct child_result result;
    bool made = false;
    return child_run_or_refuse(signing.arena, &call, &result, signing.failure) && keep_checked(signing, &wanted, &result, &made) &&
           (made || refuse_signing(signing, &result));
}
