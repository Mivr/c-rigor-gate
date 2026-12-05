#include "entropy.h"

#include <math.h>
#include <string.h>

static const char *const placeholder_words[] = {
    "access", "account", "actual", "add", "api", "app", "application", "auth", "authorization", "bearer", "change",
    "client", "code", "copy", "credential", "credentials", "demo", "dummy", "enter", "example", "fake", "fill", "for",
    "generated", "get", "goes", "here", "insert", "jwt", "key", "local", "long", "lived", "new", "oauth", "own", "paste",
    "personal", "placeholder", "put", "real", "replace", "sample", "secret", "service", "some", "string", "temp", "test",
    "testing", "tests", "the", "this", "token", "tokens", "user", "valid", "value", "with", "your"};

struct neumaier {
    double sum;
    double compensation;
    bool started;
};

static void neumaier_add(struct neumaier *total, double term)
{
    if (!total->started) {
        total->sum = term;
        total->started = true;
        return;
    }
    double next = total->sum + term;
    if (fabs(total->sum) >= fabs(term)) {
        total->compensation += (total->sum - next) + term;
    } else {
        total->compensation += (term - next) + total->sum;
    }
    total->sum = next;
}

static double neumaier_result(const struct neumaier *total)
{
    if (!total->started) {
        return 0.0;
    }
    bool add = total->compensation != 0.0 && isfinite(total->compensation);
    return add ? total->sum + total->compensation : total->sum;
}

static double share_term(size_t count, size_t size)
{
    double share = (double)count / (double)size;
    double logarithm = log2(share);
    return share * logarithm;
}

static size_t count_of(struct text token, unsigned char wanted)
{
    size_t count = 0;
    for (size_t i = 0; i < token.length; i++) {
        count += (unsigned char)token.bytes[i] == wanted ? 1 : 0;
    }
    return count;
}

double entropy_shannon(struct text token)
{
    unsigned long long seen[4] = {0, 0, 0, 0};
    struct neumaier total = {0.0, 0.0, false};
    for (size_t i = 0; i < token.length; i++) {
        unsigned char byte = (unsigned char)token.bytes[i];
        unsigned long long bit = 1ULL << (byte % 64);
        if ((seen[byte / 64] & bit) == 0) {
            seen[byte / 64] |= bit;
            neumaier_add(&total, share_term(count_of(token, byte), token.length));
        }
    }
    return token.length == 0 ? 0.0 : -neumaier_result(&total);
}

static bool placeholder_word(struct text segment)
{
    for (size_t i = 0; i < sizeof placeholder_words / sizeof placeholder_words[0]; i++) {
        if (text_is(segment, placeholder_words[i])) {
            return true;
        }
    }
    return false;
}

static bool is_placeholder(struct text token)
{
    size_t start = 0;
    size_t segments = 0;
    for (size_t i = 0; i <= token.length; i++) {
        if (i < token.length && token.bytes[i] != '-' && token.bytes[i] != '_') {
            continue;
        }
        if (!placeholder_word((struct text){token.bytes + start, i - start})) {
            return false;
        }
        segments++;
        start = i + 1;
    }
    return segments > 1;
}

static bool all_hex(struct text token)
{
    for (size_t i = 0; i < token.length; i++) {
        if (strchr("0123456789abcdefABCDEF", token.bytes[i]) == NULL || token.bytes[i] == '\0') {
            return false;
        }
    }
    return token.length > 0;
}

bool entropy_looks_random(struct text token)
{
    if (token.length < 20 || is_placeholder(token)) {
        return false;
    }
    return entropy_shannon(token) >= entropy_floor(token.length, all_hex(token));
}
