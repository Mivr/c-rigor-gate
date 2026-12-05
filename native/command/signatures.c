#include "signatures.h"

#include "buffer.h"
#include "child.h"
#include "files.h"
#include "layout_text.h"
#include "pytext.h"

#include <string.h>

enum { SSH_TIMEOUT_SECONDS = 60, SSH_WORD_CAPACITY = 12, ARMOUR_LINE_LIMIT = 76 };

const char signatures_approval_namespace[] = "c-rigor-gate";
const char signatures_human_namespace[] = "c-rigor-gate-human";
const char signatures_verdict_namespace[] = "c-rigor-gate-verdict";
static const char armour_begin[] = "-----BEGIN SSH SIGNATURE-----\n";
static const char armour_end[] = "-----END SSH SIGNATURE-----\n";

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

static bool is_base64_byte(char byte)
{
    return (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9') || byte == '+' || byte == '/' ||
           byte == '=';
}

static bool is_armour_body(struct text body)
{
    size_t run = 0;
    if (body.length == 0 || body.bytes[body.length - 1] != '\n') {
        return false;
    }
    for (size_t i = 0; i < body.length; i++) {
        bool ends_line = body.bytes[i] == '\n';
        if ((ends_line && run == 0) || (!ends_line && (!is_base64_byte(body.bytes[i]) || run == ARMOUR_LINE_LIMIT))) {
            return false;
        }
        run = ends_line ? 0 : run + 1;
    }
    return true;
}

static bool is_armoured(struct text signature)
{
    struct text begin = text_of(armour_begin);
    struct text end = text_of(armour_end);
    if (signature.length <= begin.length + end.length || !text_starts_with(signature, begin) || !text_ends_with(signature, end)) {
        return false;
    }
    return is_armour_body((struct text){signature.bytes + begin.length, signature.length - begin.length - end.length});
}

bool signatures_sign_text(struct signing signing, const char *key, const struct signature_check *wanted, struct text *signature)
{
    struct ssh_words words = {{"-Y", "sign", "-n", wanted->signature_namespace, "-f", key}};
    struct child_result result;
    if (!call_ssh_keygen(signing, &words, wanted->data, &result)) {
        return false;
    }
    *signature = result.output;
    return (result.code == 0 && is_armoured(result.output)) ||
           failure_raise(signing.failure, "InternalError", text_of("ssh-keygen could not countersign the approval"));
}

bool signatures_sign_approval(struct signing signing, const char *key, struct text data, struct text *signature)
{
    struct ssh_words words = {{"-Y", "sign", "-n", signatures_approval_namespace, "-f", key}};
    struct child_result result;
    *signature = text_of("");
    if (!call_ssh_keygen(signing, &words, data, &result)) {
        return false;
    }
    if (result.code == 0 && is_armoured(result.output)) {
        *signature = result.output;
    }
    return true;
}

static bool refuse_signing(struct signing signing, const struct child_result *result)
{
    struct buffer message;
    buffer_start(&message, signing.arena);
    buffer_add_string(&message, "signing failed: ");
    buffer_add_text(&message, pytext_strip(layout_replaced(signing.arena, result->errors)));
    return failure_raise(signing.failure, "InternalError", buffer_text(&message));
}

bool signatures_sign_verdict(struct signing signing, const char *key, const char *path)
{
    const struct text arguments[] = {text_of("ssh-keygen"), text_of("-Y"), text_of("sign"), text_of("-n"),
                                     text_of(signatures_verdict_namespace), text_of("-f"), text_of(key), text_of(path)};
    struct child_call call = {.arguments = arguments, .count = sizeof arguments / sizeof arguments[0], .native_from = sizeof arguments / sizeof arguments[0],
                              .timeout_seconds = SSH_TIMEOUT_SECONDS};
    struct child_result result;
    if (!child_run_or_refuse(signing.arena, &call, &result, signing.failure)) {
        return false;
    }
    bool made = result.code == 0 && file_is_regular(files_with_suffix(signing.arena, path, ".sig"));
    return made || refuse_signing(signing, &result);
}
