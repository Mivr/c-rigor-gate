/* Gate-owned marker of the PCRE2 10.49 build of `//third_party/pcre2:pcre2`. The configuration itself is the release's
 * src/config.h (config.h.generic, unchanged) and the defines of third_party/pcre2/BUCK: 8-bit code units, Unicode, no JIT,
 * no 16- or 32-bit library, the release's default limits (the gate sets its own per match, native/src/regex.c). A change
 * there is a gate change (docs/third-party.md). */
#ifndef GATE_PCRE2_CONFIG_H
#define GATE_PCRE2_CONFIG_H
#endif /* GATE_PCRE2_CONFIG_H */
