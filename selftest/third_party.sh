#!/usr/bin/env bash
# Self-test of the gate-owned third-party libraries (T009): mbedTLS 3.6 on RE.
#  * red: a dep on any label outside third_party/ALLOWED_LABELS fails `buckfiles`; a module that
#    depends on the library without policy permission fails `symbols`; a module that defines
#    `mbedtls_ssl_read` (or any mbedtls_/psa_ name) fails `symbols` (collision); a wrong sha256 or a
#    tarball whose file set differs from the manifest fails the build;
#  * green: the library's exports are computed by the build (spot checks, and the libc imports are
#    exactly the reviewed set); a permitted module passes both fact gates;
#  * a throwaway product (third_party/tls_peer/selftest: a client module and its c_test) runs TLS 1.3 and
#    1.2 sessions with the client-only library against the gate-owned in-memory peer
#    (gate//third_party/tls_peer:tls_peer: a renamed private copy of the same release with a server
#    enabled, and a test PKI), in `release` and in `san`: every bad identity, close_notify both ways,
#    truncation, alerts;
#  * red (T012): the peer is test-only. A c_library / c_binary / c_fuzz naming it, any other spelling of
#    its label or of its internals, a dep on a test or on what a test derives, an alias, a transitive
#    route through a test, a product defining srv_*/tls_peer_* names, a product calling the peer
#    without the dependency, and a header-only include are all refused.
#  * T107: LVGL 9.6.0 (gate//third_party/lvgl:lvgl): the allowlist spellings, the computed exports and the reviewed libc
#    imports, a throwaway test (selftest/third_party/lvgl) that hands LVGL its pool, renders into memory, clicks a
#    button, deletes everything and checks the memory comes back, in `release` and in `san`, and the same
#    permission / collision gates as for mbedTLS.
# Needs bash, python3 (stdlib), tools/buck2 and the RE farm. Run it twice: the second run is warm.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
scratch="selftest/scratch_tp"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT
RIGOR=(gate/rigor)
LIB='gate//third_party/mbedtls:mbedtls'
PEER='gate//third_party/tls_peer:tls_peer'

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; T0=$(date +%s); }
took() { echo "  ($(( $(date +%s) - T0 )) s)"; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }
run() {
  local log="$1" rc; shift
  "${B[@]}" "$@" 2>&1 | strip_ansi > "$log"; rc="${PIPESTATUS[0]}"
  # One line per buck2 call for the action tally at the end: exit code, step, executed (remote + local)
  # actions. A fully cached build prints no "Commands:" line; any other log without one counts as 1.
  local n
  n="$(sed -n 's/^.*Commands: [0-9]* (cached: [0-9]*, remote: \([0-9]*\), local: \([0-9]*\)).*$/\1 \2/p' "$log" | tail -1)"
  if [ -z "$n" ]; then if grep -q 'BUILD SUCCEEDED' "$log"; then n="0 0"; else n="1 0"; fi; fi
  echo "$rc $step $n" | awk '{print $1, $2, $3 + $4}' >> "$out/actions.txt"
  return "$rc"
}
must_pass() { local log="$out/$step.log"; run "$log" "$@" || fail "$CUR: buck2 $* failed" "$log"; }

cat > "$out/tool.py" <<'PY'
import json, os, re, shutil, sys

def collect(log, dest):
    """copy every `root//<pkg>:<name>_facts|_symbols <path>` of a --show-output log to DEST/<name>.json"""
    os.makedirs(dest, exist_ok=True)
    for line in open(log):
        m = re.match(r"^root//\S+:(\w+?)_(?:facts|symbols)\s+(\S+)$", line.strip())
        if m:
            shutil.copy(m.group(2), os.path.join(dest, m.group(1) + ".json"))

# What each fixture module defines (#31: every listed module that is not a test is held to its exports list).
EXPORTS = {"tp_ok": "tp_ok_init", "tp_noperm": "tp_noperm_init", "tp_collide": "mbedtls_ssl_read",
           "tp_prefix": "psa_fake_helper",
           "tls_client": "tls_client_close tls_client_eof tls_client_handshake tls_client_incoming tls_client_outgoing "
                         "tls_client_read tls_client_start tls_client_stop tls_client_verify_flags tls_client_version "
                         "tls_client_write",
           "r_direct": "r_direct", "r_via_alias": "r_via_alias", "r_via_test": "r_via_test",
           "r_collide": "srv_mbedtls_ssl_read srv_start tls_peer_step", "r_undeclared": "r_undeclared",
           "lvt_ok": "lvt_ok_start", "lvt_noperm": "lvt_noperm_start", "lvt_collide": "lv_malloc",
           "lvt_prefix": "lv_fake_helper", "lvt_undef": "lvt_undef_start", "lvt_redef": "lvt_redef_start",
           "box": "box_ttf box_ttf_len"}

def policy(dest, specs):
    """policy DEST SPEC...  SPEC = [pkg/]name[;third=1][;peer=1][;libc=1][;mutdata=1]: the global block of hello.toml plus modules"""
    head = open("policy/hello.toml").read().split("[module.")[0]
    text = head
    for spec in specs:
        name, *opts = spec.split(";")
        pkg, _, name = name.rpartition("/")
        text += '[module."//selftest/scratch_tp/%s:%s"]\n' % (pkg or "p", name)
        if name in EXPORTS:
            text += "exports = [%s]\n" % ", ".join('"%s"' % e for e in EXPORTS[name].split())
        labels = (["gate//third_party/mbedtls:mbedtls"] if "third=1" in opts else []) + \
                 (["gate//third_party/tls_peer:tls_peer"] if "peer=1" in opts else []) + \
                 (["gate//third_party/lvgl:lvgl"] if "lvgl=1" in opts else [])
        if labels:
            text += "third_party = [%s]\n" % ", ".join('"%s"' % l for l in labels)
        if "mutdata=1" in opts:
            text += "allow_mutable_data = true   # the TLS client fixture keeps its session in static buffers (g_entropy, g_ca, g_in_*, g_out_len)\n"
        if "libc=1" in opts:
            text += 'allow = ["memcpy", "memmove", "memset", "strlen", "memcmp"]\n'
        text += "\n"
    open(dest, "w").write(text)

def mkfd(allfacts, dest, names):
    os.makedirs(dest, exist_ok=True)
    for name in list(names) + ["ctest"]:
        shutil.copy(os.path.join(allfacts, name + ".json"), os.path.join(dest, name + ".json"))

def check(result, expected):
    doc = json.load(open(result))
    got = sorted(f["rule"] + (":" + (f.get("symbol") or f.get("dep")) if (f.get("symbol") or f.get("dep")) else "")
                 for f in doc["findings"] if f["severity"] == "error")
    want = sorted(expected)
    if got != want:
        print("  wanted %s\n  got    %s" % (want, got)); sys.exit(1)
    if (doc["status"] == "PASS") != (not want):
        print("  status %s does not match findings" % doc["status"]); sys.exit(1)

# The libc/compiler-runtime symbols the pinned configuration may import. A new one means the
# configuration or the release changed and someone must look (docs/third-party.md).
REVIEWED_IMPORTS = {
    "__errno_location", "__udivti3", "bcmp", "calloc", "clock_gettime", "explicit_bzero", "free", "getpid",
    "getrandom", "gmtime_r", "inet_pton", "memchr", "memcpy", "memmove", "memset", "snprintf", "strchr",
    "strcmp", "strlen", "strstr", "time"}
MUST_EXPORT = {"mbedtls_ssl_handshake", "mbedtls_ssl_read", "mbedtls_ssl_write", "mbedtls_x509_crt_verify",
               "mbedtls_x509_crt_parse", "psa_crypto_init", "mbedtls_platform_set_time", "mbedtls_hardware_poll",
               "mbedtls_ctr_drbg_seed", "mbedtls_gate_time_unset"}
MUST_NOT_EXPORT = {"mbedtls_net_connect", "mbedtls_net_send", "mbedtls_ssl_ticket_setup", "mbedtls_ssl_cookie_setup",
                   "mbedtls_ssl_handshake_server_step", "mbedtls_md5", "mbedtls_sha1", "mbedtls_des_crypt_ecb",
                   "mbedtls_dhm_init", "mbedtls_ssl_conf_psk", "mbedtls_timing_get_timer", "mbedtls_debug_print_msg",
                   "mbedtls_x509_crt_parse_file", "mbedtls_pk_parse_keyfile", "mbedtls_x509write_crt_init",
                   "mbedtls_platform_entropy_poll", "mbedtls_aes_crypt_cbc", "mbedtls_camellia_init"}

def exports(path):
    doc = json.load(open(path))
    if doc["kind"] != "c_third_party" or doc["label"] != "gate//third_party/mbedtls:mbedtls":
        print("  unexpected kind/label %s %s" % (doc["kind"], doc["label"])); sys.exit(1)
    defined = {s for u in doc["units"] for s in u["defined"]}
    undefined = {s for u in doc["units"] for s in u["undefined"]} - defined
    bad = False
    if len(defined) < 500:
        print("  only %d exported symbols" % len(defined)); bad = True
    odd = sorted(s for s in defined if not s.startswith(("mbedtls_", "psa_")))
    if odd:
        print("  exports outside the reserved prefixes: %s" % odd[:10]); bad = True
    if MUST_EXPORT - defined:
        print("  missing exports: %s" % sorted(MUST_EXPORT - defined)); bad = True
    if MUST_NOT_EXPORT & defined:
        print("  exports that the configuration must not build: %s" % sorted(MUST_NOT_EXPORT & defined)); bad = True
    if undefined != REVIEWED_IMPORTS:
        print("  imports differ from the reviewed set: new %s, gone %s"
              % (sorted(undefined - REVIEWED_IMPORTS), sorted(REVIEWED_IMPORTS - undefined))); bad = True
    if any(u["weak"] for u in doc["units"]):
        print("  weak symbols in the library"); bad = True
    print("  %d exported symbols, %d imports" % (len(defined), len(undefined)))
    sys.exit(1 if bad else 0)

# LVGL (T107). The libc imports of the compiled objects: a struct copy or zeroing the compiler lowers to a call
# (memcpy, memset), and assert() in the vendored stb_truetype (__assert_fail: prints and aborts on a corrupt font).
# Nothing else: no malloc/calloc/realloc/free, no pthread, no file, socket or clock call.
LV_REVIEWED_IMPORTS = {"__assert_fail", "memcpy", "memset"}
LV_MUST_EXPORT = {"lv_init", "lv_deinit", "lv_malloc", "lv_free", "lv_mem_monitor", "lv_display_create",
                  "lv_display_delete", "lv_obj_create", "lv_button_create", "lv_label_create", "lv_image_create",
                  "lv_obj_set_flex_flow", "lv_obj_set_grid_dsc_array", "lv_theme_default_init", "lv_tiny_ttf_create_data",
                  "lv_font_montserrat_14", "lv_draw_sw_init", "lv_timer_handler", "lv_tick_inc", "lv_test_wait",
                  "lv_test_indev_create_all", "lv_test_mouse_click_at", "lvgl_gate_set_pool", "lvgl_gate_pool_take",
                  "lvgl_gate_test_display_create", "lvgl_gate_test_display_pixel"}
LV_MUST_NOT_EXPORT = {"lv_test_display_create", "lv_test_screenshot_compare", "lv_tiny_ttf_create_file_ex",
                      "lv_fs_stdio_init", "lv_fs_posix_init", "lv_fs_memfs_init", "lv_thread_init", "lv_mutex_init",
                      "lv_thread_sync_init", "lv_log_add", "lv_sdl_window_create", "lv_linux_fbdev_create",
                      "lv_evdev_create", "lv_lodepng_init", "lv_libpng_init", "lv_bmp_init", "lv_tjpgd_init",
                      "lv_draw_vg_lite_init", "lv_draw_dma2d_init", "lv_canvas_create", "lv_slider_create",
                      "lv_chart_create", "lv_textarea_create", "lv_keyboard_create", "lv_observer_get_target",
                      "lv_freetype_init", "lv_svg_decoder_init", "lv_malloc_core_clib"}

def lvexports(path):
    doc = json.load(open(path))
    if doc["kind"] != "c_third_party" or doc["label"] != "gate//third_party/lvgl:lvgl":
        print("  unexpected kind/label %s %s" % (doc["kind"], doc["label"])); sys.exit(1)
    defined = {s for u in doc["units"] for s in u["defined"]}
    undefined = {s for u in doc["units"] for s in u["undefined"]} - defined
    bad = False
    if len(defined) < 1000:
        print("  only %d exported symbols" % len(defined)); bad = True
    odd = sorted(s for s in defined if not s.startswith(("lv_", "lvgl_")))
    if odd:
        print("  exports outside the reserved prefixes: %s" % odd[:10]); bad = True
    if LV_MUST_EXPORT - defined:
        print("  missing exports: %s" % sorted(LV_MUST_EXPORT - defined)); bad = True
    if LV_MUST_NOT_EXPORT & defined:
        print("  exports that the configuration must not build: %s" % sorted(LV_MUST_NOT_EXPORT & defined)); bad = True
    if undefined != LV_REVIEWED_IMPORTS:
        print("  imports differ from the reviewed set: new %s, gone %s"
              % (sorted(undefined - LV_REVIEWED_IMPORTS), sorted(LV_REVIEWED_IMPORTS - undefined))); bad = True
    if any(u["weak"] for u in doc["units"]):
        print("  weak symbols in the library"); bad = True
    print("  %d compiled units, %d exported symbols, %d imports (%s)"
          % (len(doc["units"]), len(defined), len(undefined), ", ".join(sorted(undefined))))
    sys.exit(1 if bad else 0)

def lvresults(path, expected):
    rows = [json.loads(l) for l in open(path)]
    summary = [r for r in rows if "summary" in r]
    tests = {r["id"]: r for r in rows if "id" in r}
    want = {"lvgl/" + n for n in expected}
    if set(tests) != want:
        print("  tests differ: missing %s, extra %s" % (sorted(want - set(tests)), sorted(set(tests) - want))); sys.exit(1)
    failed = sorted(k for k, r in tests.items() if r["status"] != "pass" or r["asserts"] < 1)
    if failed or len(summary) != 1 or summary[0]["summary"]["passed"] != len(want):
        print("  not all passed: %s" % (failed or summary)); sys.exit(1)
    print("  %d tests passed" % len(want))

def fncanary(path, mode):
    """T114: the product canary. mode `pass`: the mismatched call runs in release; `caught`: san aborts it."""
    rows = [json.loads(l) for l in open(path)]
    tests = {r["id"]: r for r in rows if "id" in r}
    if set(tests) != {"fnc/mismatched_call_is_caught"}:
        print("  tests differ: %s" % sorted(tests)); sys.exit(1)
    r = tests["fnc/mismatched_call_is_caught"]
    if mode == "pass":
        ok = r["status"] == "pass" and r["asserts"] >= 1
    else:
        ok = (r["status"] != "pass" and "incorrect function type" in r["reason"] and "fnc_twice" in r["reason"])
    if not ok:
        print("  canary (%s) wrong: %s" % (mode, r)); sys.exit(1)
    print("  canary %s: %s" % (mode, r["status"]))

def results(path, expected):
    rows = [json.loads(l) for l in open(path)]
    summary = [r for r in rows if "summary" in r]
    tests = {r["id"]: r for r in rows if "id" in r}
    want = {"tls/" + n for n in expected}
    if set(tests) != want:
        print("  tests differ: missing %s, extra %s" % (sorted(want - set(tests)), sorted(set(tests) - want))); sys.exit(1)
    failed = sorted(k for k, r in tests.items() if r["status"] != "pass" or r["asserts"] < 1)
    if failed or len(summary) != 1 or summary[0]["summary"]["passed"] != len(want):
        print("  not all passed: %s" % (failed or summary)); sys.exit(1)
    print("  %d tests passed" % len(want))

def bfrules(result, expected):
    doc = json.load(open(result))
    got = sorted(f["rule"] + (":" + f["why"] if f.get("why") else "") for f in doc["findings"])
    if got != sorted(expected):
        print("  wanted %s\n  got    %s" % (sorted(expected), got)); sys.exit(1)

COMMANDS = {"bfrules": lambda a: bfrules(a[0], a[1:]), "collect": lambda a: collect(*a), "policy": lambda a: policy(a[0], a[1:]),
            "mkfd": lambda a: mkfd(a[0], a[1], a[2:]), "check": lambda a: check(a[0], a[1:]),
            "exports": lambda a: exports(a[0]), "results": lambda a: results(a[0], a[1:]),
            "lvexports": lambda a: lvexports(a[0]), "lvresults": lambda a: lvresults(a[0], a[1:]),
            "fncanary": lambda a: fncanary(a[0], a[1])}
COMMANDS[sys.argv[1]](sys.argv[2:])
PY
tool() { python3 -I "$out/tool.py" "$@"; }

# --------------------------------------------------------------------------------------
# Throwaway product package. Product build files only call the gate macros.
# --------------------------------------------------------------------------------------
mkdir -p "$scratch/p"
cp third_party/tls_peer/selftest/tls_client.c third_party/tls_peer/selftest/tls_client.h \
   third_party/tls_peer/selftest/tls_client_test.c "$scratch/p/"
cd "$scratch/p" || exit 2
cat > BUCK <<EOF
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(name = "tls_client", srcs = ["tls_client.c"], headers = ["tls_client.h"], deps = ["$LIB"])
c_test(name = "tls_client_test", srcs = ["tls_client_test.c"], deps = [":tls_client", "$LIB", "$PEER"])
c_library(name = "tp_ok", srcs = ["tp_ok.c"], deps = ["$LIB"])
c_library(name = "tp_noperm", srcs = ["tp_noperm.c"], deps = ["$LIB"])
c_library(name = "tp_collide", srcs = ["tp_collide.c"], deps = ["$LIB"])
c_library(name = "tp_prefix", srcs = ["tp_prefix.c"])
EOF
cat > tp_ok.c <<'EOF'
#include "mbedtls/ssl.h"
#include "psa/crypto.h"
int tp_ok_init(mbedtls_ssl_context *ssl) { mbedtls_ssl_init(ssl); return (int)psa_crypto_init(); }
EOF
sed 's/tp_ok_init/tp_noperm_init/' tp_ok.c > tp_noperm.c
cat > tp_collide.c <<'EOF'
#include <stddef.h>
int mbedtls_ssl_read(void *ssl, unsigned char *buf, size_t len) { (void)ssl; (void)buf; return (int)len; }
EOF
cat > tp_prefix.c <<'EOF'
int psa_fake_helper(void) { return 1; }
EOF
cd "$root" || exit 2

# The red package: every route by which a product could get the server-enabled peer into a target that
# is not a test. Its build file is NOT valid product input (that is the point: buckfiles refuses it, and
# the facts gates must refuse what buckfiles alone would not see).
mkdir -p "$scratch/red"
cat > "$scratch/red/BUCK" <<EOF
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(name = "r_direct", srcs = ["r_direct.c"], deps = ["$PEER"])
alias(name = "r_alias", actual = "$PEER")
c_library(name = "r_via_alias", srcs = ["r_via_alias.c"], deps = [":r_alias"])
c_test(name = "r_test", srcs = ["r_test.c"], deps = ["$PEER"])
c_library(name = "r_via_test", srcs = ["r_via_test.c"], deps = [":r_test"])
c_library(name = "r_collide", srcs = ["r_collide.c"])
c_library(name = "r_undeclared", srcs = ["r_undeclared.c"])
c_library(name = "r_header", srcs = ["r_header.c"])
EOF
cat > "$scratch/red/r_direct.c" <<'EOF'
#include "tls_peer.h"
int r_direct(void) { return tls_peer_start(TLS_PEER_EC_VALID, TLS_PEER_BOTH_VERSIONS); }
EOF
sed 's/r_direct/r_via_alias/' "$scratch/red/r_direct.c" > "$scratch/red/r_via_alias.c"
echo 'int r_via_test(void) { return 0; }' > "$scratch/red/r_via_test.c"   # the header is invisible through a test
cat > "$scratch/red/r_test.c" <<'EOF'
#include "ctest/ctest.h"
#include "tls_peer.h"
static void t_start(ctest_t *t) { CHECK_EQ_I64(t, tls_peer_start(TLS_PEER_EC_VALID, TLS_PEER_BOTH_VERSIONS), 0); }
CTEST_SUITE("red", { "start", t_start })
EOF
cat > "$scratch/red/r_collide.c" <<'EOF'
int srv_start(void) { return 1; }
int srv_mbedtls_ssl_read(void) { return 2; }
int tls_peer_step(void) { return 3; }
EOF
cat > "$scratch/red/r_undeclared.c" <<'EOF'
/* Declares the peer's function itself and relies on a test that links the peer to resolve it. */
int tls_peer_start(int identity, int versions);
int r_undeclared(void) { return tls_peer_start(0, 0); }
EOF
cat > "$scratch/red/r_header.c" <<'EOF'
#include "tls_peer.h"
int r_header(void) { return TLS_PEER_ERR_FULL; }
EOF

# T107: the LVGL throwaway package. Product build files only call the gate macros.
mkdir -p "$scratch/lv"
cp selftest/third_party/lvgl/lvgl_ui_test.c selftest/third_party/lvgl/fn_canary.c selftest/third_party/lvgl/font/box.ttf "$scratch/lv/"
LVGL='gate//third_party/lvgl:lvgl'
cat > "$scratch/lv/BUCK" <<EOF
load("@gate//rules:c.bzl", "c_embed", "c_library", "c_test")

c_embed(name = "box", src = "box.ttf", symbol = "box_ttf", max_bytes = 4096)
c_test(name = "fn_canary", srcs = ["fn_canary.c"])
c_test(name = "lvgl_ui_test", srcs = ["lvgl_ui_test.c"], deps = ["$LVGL", ":box"])
c_library(name = "lvt_ok", srcs = ["lvt_ok.c"], deps = ["$LVGL"])
c_library(name = "lvt_noperm", srcs = ["lvt_noperm.c"], deps = ["$LVGL"])
c_library(name = "lvt_collide", srcs = ["lvt_collide.c"], deps = ["$LVGL"])
c_library(name = "lvt_prefix", srcs = ["lvt_prefix.c"])
c_library(name = "lvt_undef", srcs = ["lvt_undef.c"], deps = ["$LVGL"])
c_library(name = "lvt_redef", srcs = ["lvt_redef.c"], deps = ["$LVGL"])
EOF
cat > "$scratch/lv/lvt_ok.c" <<'EOF'
#include "lvgl.h"
void lvt_ok_start(void) { lv_init(); }
EOF
sed 's/lvt_ok_start/lvt_noperm_start/' "$scratch/lv/lvt_ok.c" > "$scratch/lv/lvt_noperm.c"
cat > "$scratch/lv/lvt_undef.c" <<'EOF'
#include "lvgl.h"
#undef LV_COLOR_DEPTH
void lvt_undef_start(void) { lv_init(); }
EOF
cat > "$scratch/lv/lvt_redef.c" <<'EOF'
#include "lvgl.h"
#undef _LV_CONCAT
#define _LV_CONCAT(a, b) a##b
void lvt_redef_start(void) { lv_init(); }
EOF
cat > "$scratch/lv/lvt_collide.c" <<'EOF'
#include <stddef.h>
void *lv_malloc(size_t size) { (void)size; return 0; }
EOF
cat > "$scratch/lv/lvt_prefix.c" <<'EOF'
int lv_fake_helper(void) { return 1; }
EOF

# --------------------------------------------------------------------------------------
begin "buckfiles: only the allowlisted label may be named; every other cell-prefixed dep is refused"
bf() { # <name> <want-exit> <want-why|-> <dep>
  local d="$out/bf/$1"; rm -rf "$d"; mkdir -p "$d"
  printf 'load("@gate//rules:c.bzl", "c_library")\nc_library(name = "a", srcs = ["a.c"], deps = ["%s"])\n' "$4" > "$d/BUCK"
  "${RIGOR[@]}" buckfiles --root "$d" --out "$d/r.json" > "$d/o.txt" 2>&1; local rc=$?
  [ "$rc" = "$2" ] || fail "$CUR: $1 exited $rc, wanted $2" "$d/o.txt"
  if [ "$3" != - ]; then
    python3 -I -c 'import json,sys; f=json.load(open(sys.argv[1]))["findings"]; sys.exit(0 if [(x["rule"],x["why"]) for x in f]==[("bad-argument",sys.argv[2])] else 1)' "$d/r.json" "$3" \
      || fail "$CUR: $1 findings" "$d/r.json"
  fi
  echo "  $1 -> exit $rc"
}
bf curl        1 dep 'gate//third_party/curl:curl'
bf mbed_other  1 dep 'gate//third_party/mbedtls:mbedtls_symbols'
bf mbed_facts  1 dep 'gate//third_party/mbedtls:mbedtls_facts'
bf ctest       1 dep 'gate//ctest:ctest'
bf prelude     1 dep 'prelude//cxx:cxx'
bf at_label    1 dep '@gate//third_party/mbedtls:mbedtls'
bf allowed     0 -   "$LIB"
bf lvgl_allowed 0 -  "$LVGL"
bf lvgl_symbols 1 dep 'gate//third_party/lvgl:lvgl_symbols'
bf lvgl_src     1 dep 'gate//third_party/lvgl:lvgl_src'
bf lvgl_headers 1 dep 'gate//third_party/lvgl:lvgl_headers'
bf lvgl_samecell 1 dep '//third_party/lvgl:lvgl'
bf lvgl_near    1 dep 'gate//third_party/lvgl:lvgl_facts'
"${RIGOR[@]}" buckfiles --root "$scratch/p" > "$out/bf_scratch.txt" 2>&1 || fail "$CUR: the throwaway product's own BUCK" "$out/bf_scratch.txt"
"${RIGOR[@]}" buckfiles --root "$scratch/lv" > "$out/bf_scratch_lv.txt" 2>&1 || fail "$CUR: the LVGL throwaway product's own BUCK" "$out/bf_scratch_lv.txt"

# --- T012: the peer is test-only ---------------------------------------------------------------------
bfx() { # <name> <want-exit> <expected rule:why...>  (the BUCK file text on stdin)
  local name="$1" want="$2"; shift 2
  local d="$out/bfx/$name"; rm -rf "$d"; mkdir -p "$d"
  cat > "$d/BUCK"
  "${RIGOR[@]}" buckfiles --root "$d" --out "$d/r.json" > "$d/o.txt" 2>&1; local rc=$?
  [ "$rc" = "$want" ] || fail "$CUR: $name exited $rc, wanted $want" "$d/o.txt"
  tool bfrules "$d/r.json" "$@" || fail "$CUR: $name findings" "$d/r.json"
  echo "  $name -> exit $rc $*"
}
L='load("@gate//rules:c.bzl", "c_library", "c_binary", "c_test", "c_fuzz")'
bfx peer_in_test      0 <<EOF
$L
c_test(name = "t", srcs = ["t.c"], deps = [":l", "$PEER", "$LIB"])
EOF
for macro in c_library c_binary c_fuzz; do
  bfx peer_in_$macro 1 bad-argument:test-only-dep <<EOF
$L
$macro(name = "a", srcs = ["a.c"], deps = ["$PEER"])
EOF
done
bfx peer_among_good_deps 1 bad-argument:test-only-dep <<EOF
$L
c_library(name = "a", srcs = ["a.c"], deps = [":b", "$LIB", "$PEER"])
EOF
for dep in '//third_party/tls_peer:tls_peer' '@gate//third_party/tls_peer:tls_peer' 'gate//third_party/tls_peer:srv_archive' \
           'gate//third_party/tls_peer:mbedtls_srv' 'gate//third_party/tls_peer:tls_peer_symbols' \
           'gate//third_party/tls_peer:srv_lib' '//third_party/mbedtls:mbedtls'; do
  bfx "spelling_$(echo "$dep" | tr -c 'a-z0-9\n' _)" 1 bad-argument:dep <<EOF
$L
c_test(name = "t", srcs = ["t.c"], deps = ["$dep"])
EOF
done
bfx alias_of_the_peer 1 bad-call <<EOF
$L
alias(name = "p", actual = "$PEER")
c_library(name = "a", srcs = ["a.c"], deps = [":p"])
EOF
bfx native_alias_of_the_peer 1 bad-call <<EOF
$L
native.alias(name = "p", actual = "$PEER")
EOF
for dep in ':t' ':t_facts' ':t_results' ':t_coverage'; do
  bfx "dep_on_test_$(echo "$dep" | tr -c 'a-z0-9\n' _)" 1 bad-argument:test-target <<EOF
$L
c_test(name = "t", srcs = ["t.c"], deps = ["$PEER"])
c_library(name = "a", srcs = ["a.c"], deps = ["$dep"])
EOF
done

# --------------------------------------------------------------------------------------
begin "build: a wrong sha256 fails, and so does a manifest that differs from the tarball"
mkdir -p "$scratch/bad"
cat > "$scratch/bad/BUCK" <<'EOF'
load("@gate//rules:third_party.bzl", "third_party_tree")
load("//third_party/mbedtls:files.bzl", "MBEDTLS_FILES")

_URL = "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.7/mbedtls-3.6.7.tar.bz2"

third_party_tree(name = "wrong_sha", url = _URL, size_bytes = 5473689, top = "mbedtls-3.6.7", dirs = ["include", "library"],
                 sha256 = "0000000000000000000000000000000000000000000000000000000000000000", files = MBEDTLS_FILES)
third_party_tree(name = "missing_file", url = _URL, size_bytes = 5473689, top = "mbedtls-3.6.7", dirs = ["include", "library"],
                 sha256 = "a7e8bcbec0e6f761b4af24f25677626b35f762f68eef79c08677a363212d11f6",
                 files = [f for f in MBEDTLS_FILES if f != "library/aes.c"])
third_party_tree(name = "extra_file", url = _URL, size_bytes = 5473689, top = "mbedtls-3.6.7", dirs = ["include", "library"],
                 sha256 = "a7e8bcbec0e6f761b4af24f25677626b35f762f68eef79c08677a363212d11f6",
                 files = MBEDTLS_FILES + ["library/not_in_the_release.c"])
EOF
if run "$out/wrong.log" build //selftest/scratch_tp/bad:wrong_sha; then fail "$CUR: a wrong sha256 built" "$out/wrong.log"; fi
grep -qi 'sha256\|digest\|checksum' "$out/wrong.log" || fail "$CUR: wrong sha256 failed for another reason" "$out/wrong.log"
for t in missing_file extra_file; do
  if run "$out/$t.log" build //selftest/scratch_tp/bad:$t; then fail "$CUR: $t built" "$out/$t.log"; fi
  grep -q 'archive and manifest differ' "$out/$t.log" || fail "$CUR: $t failed for another reason" "$out/$t.log"
done
took

# --------------------------------------------------------------------------------------
begin "build (release): the library, its computed exports, and the facts of the throwaway modules"
must_pass build //third_party/mbedtls:mbedtls //third_party/mbedtls:mbedtls_symbols \
  //selftest/scratch_tp/p:tp_ok_facts //selftest/scratch_tp/p:tp_noperm_facts //selftest/scratch_tp/p:tp_collide_facts \
  //selftest/scratch_tp/p:tp_prefix_facts //selftest/scratch_tp/p:tls_client_facts //selftest/scratch_tp/p:tls_client_test_facts \
  //third_party/tls_peer:tls_peer_symbols //ctest:ctest_facts toolchains//:libc_symbols --show-output
tool collect "$out/$step.log" "$out/facts" || fail "$CUR: collect"
cp "$(awk '/libc_symbols/ && /buck-out/ {print $2}' "$out/$step.log" | tail -1)" "$out/libc.symbols" || fail "$CUR: no libc list"
lib="$(awk '/third_party\/mbedtls:mbedtls / && /buck-out/ {print $2}' "$out/$step.log" | tail -1)"
echo "  library: $lib ($(stat -c %s "$lib") bytes)"
took
tool exports "$out/facts/mbedtls.json" || fail "$CUR: exports"

# --------------------------------------------------------------------------------------
gate_case() { # <name> <gate> <want-exit> <policy> <facts>... -- <expected finding>...
  local name="$1" gate="$2" want="$3" pol="$4"; shift 4
  local targets=() expected=()
  while [ "$#" -gt 0 ] && [ "$1" != "--" ]; do targets+=("$1"); shift; done
  [ "${1:-}" = "--" ] && shift
  expected=("$@")
  local fd="$out/fd/$name.$gate"; rm -rf "$fd"
  tool mkfd "$out/facts" "$fd" "${targets[@]}" || fail "$CUR: no facts for ${targets[*]}"
  local res="$out/res/$name.$gate.json"; mkdir -p "$out/res"
  "${RIGOR[@]}" facts --gate "$gate" --facts "$fd" --policy "$pol" --libc "$out/libc.symbols" --out "$res" > "$out/res/$name.$gate.txt" 2>&1
  local rc=$?
  [ "$rc" = "$want" ] || fail "$CUR: $name/$gate exited $rc, wanted $want" "$out/res/$name.$gate.txt"
  tool check "$res" "${expected[@]}" || fail "$CUR: $name/$gate findings differ" "$out/res/$name.$gate.txt"
  echo "  $name/$gate -> exit $rc ${expected[*]:-}"
}
SEM=semantic-suppressions
SYM=symbols
# With the gate as the root cell Buck2 prints the library as //third_party/...; the scanners bind it to the gate's
# cell and write gate//third_party/... (#324, cscan.bind_label), as in a product grade.
PERM="third-party-not-permitted:gate//third_party/mbedtls:mbedtls"

begin "red: using the library without the policy's permission fails symbols"
tool policy "$out/p_noperm.toml" "tp_noperm"
gate_case noperm $SYM 1 "$out/p_noperm.toml" tp_noperm mbedtls -- \
  "$PERM" "undeclared-symbol:mbedtls_ssl_init" "undeclared-symbol:psa_crypto_init"
begin "red: permission is per module"
tool policy "$out/p_one.toml" "tp_ok;third=1" "tp_noperm"
gate_case one $SYM 1 "$out/p_one.toml" tp_ok tp_noperm mbedtls -- \
  "$PERM" "undeclared-symbol:mbedtls_ssl_init" "undeclared-symbol:psa_crypto_init"

begin "red: defining a symbol the library exports, or any mbedtls_/psa_ name, is a collision"
tool policy "$out/p_collide.toml" "tp_collide;third=1"
gate_case collide $SYM 1 "$out/p_collide.toml" tp_collide mbedtls -- "symbol-collision:mbedtls_ssl_read"
tool policy "$out/p_prefix.toml" "tp_prefix"
gate_case prefix $SYM 1 "$out/p_prefix.toml" tp_prefix -- "symbol-collision:psa_fake_helper"
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(1 if any("psa_fake_helper" in u["defined"] for u in d["units"]) else 0)' "$out/facts/mbedtls.json" \
  || fail "$CUR: psa_fake_helper is exported by the library after all"

begin "red: the library's facts missing from the facts directory is a finding, not a pass"
tool policy "$out/p_ok.toml" "tp_ok;third=1"
gate_case nolib $SYM 1 "$out/p_ok.toml" tp_ok -- \
  "missing-dep-facts:gate//third_party/mbedtls:mbedtls" "undeclared-symbol:mbedtls_ssl_init" "undeclared-symbol:psa_crypto_init"

begin "green: a permitted module passes both fact gates (the library is trusted, not scanned)"
gate_case ok $SYM 0 "$out/p_ok.toml" tp_ok mbedtls --
gate_case ok $SEM 0 "$out/p_ok.toml" tp_ok mbedtls --

# --------------------------------------------------------------------------------------
# T012: the TLS test peer. Green first: a product client and its c_test pass both fact gates.
PEERLIB="gate//third_party/tls_peer:tls_peer"
begin "green: the throwaway client module and its c_test (which names the peer) pass both fact gates"
tool policy "$out/p_tls.toml" "tls_client;third=1;libc=1;mutdata=1" "tls_client_test;third=1;peer=1;libc=1"
for g in $SYM $SEM; do
  gate_case tls $g 0 "$out/p_tls.toml" tls_client tls_client_test mbedtls tls_peer --
done

begin "red (T012): a product that is not a test cannot reach the peer, by any route"
red=(//selftest/scratch_tp/red:r_direct_facts //selftest/scratch_tp/red:r_via_alias_facts
     //selftest/scratch_tp/red:r_test_facts //selftest/scratch_tp/red:r_via_test_facts
     //selftest/scratch_tp/red:r_collide_facts //selftest/scratch_tp/red:r_undeclared_facts)
must_pass build "${red[@]}" --show-output
tool collect "$out/$step.log" "$out/facts" || fail "$CUR: collect"
# 1. a library names the peer, even with the policy's permission
tool policy "$out/p_r1.toml" "red/r_direct;peer=1"
gate_case direct $SYM 1 "$out/p_r1.toml" r_direct tls_peer -- "test-only-dep:$PEERLIB"
tool policy "$out/p_r1n.toml" "red/r_direct"
gate_case direct_unpermitted $SYM 1 "$out/p_r1n.toml" r_direct tls_peer -- \
  "test-only-dep:$PEERLIB" "third-party-not-permitted:$PEERLIB" "undeclared-symbol:tls_peer_start"
# 2. through an alias: the alias has no facts, so the dep cannot be resolved (fail closed)
tool policy "$out/p_r2.toml" "red/r_via_alias"
gate_case alias $SYM 1 "$out/p_r2.toml" r_via_alias tls_peer -- \
  "missing-dep-facts://selftest/scratch_tp/red:r_alias" "undeclared-symbol:tls_peer_start"
# 3. through a test target that links the peer
tool policy "$out/p_r3.toml" "red/r_via_test" "red/r_test;peer=1"
gate_case via_test $SYM 1 "$out/p_r3.toml" r_via_test r_test tls_peer -- "test-only-dep:$PEERLIB"
# 4. a product that defines names the peer owns (the renamed library's srv_ names, the API's tls_peer_ names)
tool policy "$out/p_r4.toml" "red/r_collide"
gate_case collide_srv $SYM 1 "$out/p_r4.toml" r_collide tls_peer -- \
  "symbol-collision:srv_start" "symbol-collision:srv_mbedtls_ssl_read" "symbol-collision:tls_peer_step"
gate_case collide_srv_without_the_peer_facts $SYM 1 "$out/p_r4.toml" r_collide -- \
  "symbol-collision:srv_start" "symbol-collision:srv_mbedtls_ssl_read" "symbol-collision:tls_peer_step"
# 5. a product that calls the peer through its own declaration and hopes a test links the peer
tool policy "$out/p_r5.toml" "red/r_undeclared"
gate_case undeclared $SYM 1 "$out/p_r5.toml" r_undeclared tls_peer -- "undeclared-symbol:tls_peer_start"
# 6. a header-only include: the peer's header is not visible to a library that cannot name the peer, and
#    it stays invisible through a test it depends on
if run "$out/hdr.log" build //selftest/scratch_tp/red:r_header_facts; then fail "$CUR: a library included tls_peer.h" "$out/hdr.log"; fi
grep -q "'tls_peer.h' file not found" "$out/hdr.log" || fail "$CUR: r_header failed for another reason" "$out/hdr.log"
echo "  r_header: tls_peer.h file not found"
# 7. buckfiles refuses the product build file of the red package, route by route
"${RIGOR[@]}" buckfiles --root "$scratch/red" --out "$out/red_bf.json" > "$out/red_bf.txt" 2>&1 && fail "$CUR: buckfiles accepted the red package" "$out/red_bf.txt"
tool bfrules "$out/red_bf.json" bad-argument:test-only-dep bad-call bad-argument:test-target || fail "$CUR: red package findings" "$out/red_bf.json"
echo "  buckfiles on the red package: test-only-dep, alias (bad-call), dep on a test"

# --------------------------------------------------------------------------------------
T_LIST=(tls13_ecdsa tls13_rsa tls12_peer_only tls12_client_only chain_with_intermediate expired not_yet_valid
        wrong_host unknown_ca other_ca_trusted_instead wrong_name_asked_for time_windows clock_not_injected
        client_close_notify peer_close_notify_is_eof truncation_is_detected truncation_inside_a_record
        peer_fatal_alert peer_alert_during_the_handshake bulk_data_both_ways peer_state_machine
        peer_garbage_ends_the_session entropy_is_live pinned_version)

begin "TLS 1.3 / 1.2 sessions against the in-memory peer, release"
must_pass build //selftest/scratch_tp/p:tls_client_test_results --show-output
res="$(awk '/tls_client_test_results/ && /buck-out/ {print $2}' "$out/$step.log" | tail -1)"
tool results "$res" "${T_LIST[@]}" || fail "$CUR: results" "$res"
took

begin "TLS 1.3 / 1.2 sessions against the in-memory peer, san (ASan + UBSan on the client library; the peer copy is not instrumented)"
must_pass build --target-platforms toolchains//:linux_san //selftest/scratch_tp/p:tls_client_test_results --show-output
res="$(awk '/tls_client_test_results/ && /buck-out/ {print $2}' "$out/$step.log" | tail -1)"
tool results "$res" "${T_LIST[@]}" || fail "$CUR: results" "$res"
took

# --------------------------------------------------------------------------------------
# T107: LVGL 9.6.0. Built in release and in san; exports and imports computed by the build and reviewed.
LV_PERM="third-party-not-permitted:gate//third_party/lvgl:lvgl"
begin "build (release): LVGL, its computed exports, and the facts of the LVGL throwaway modules"
must_pass build //third_party/lvgl:lvgl //third_party/lvgl:lvgl_symbols \
  //selftest/scratch_tp/lv:lvt_ok_facts //selftest/scratch_tp/lv:lvt_noperm_facts //selftest/scratch_tp/lv:lvt_collide_facts \
  //selftest/scratch_tp/lv:lvt_prefix_facts //selftest/scratch_tp/lv:lvgl_ui_test_facts \
  //selftest/scratch_tp/lv:box_facts //selftest/scratch_tp/lv:lvt_undef_facts //selftest/scratch_tp/lv:lvt_redef_facts //ctest:ctest_facts --show-output
tool collect "$out/$step.log" "$out/facts" || fail "$CUR: collect"
lvlib="$(awk '/third_party\/lvgl:lvgl / && /buck-out/ {print $2}' "$out/$step.log" | tail -1)"
echo "  library: $lvlib ($(stat -c %s "$lvlib") bytes)"
took
tool lvexports "$out/facts/lvgl.json" || fail "$CUR: LVGL exports"

begin "red (LVGL): using the library without the policy's permission fails symbols"
tool policy "$out/lv_noperm.toml" "lv/lvt_noperm"
gate_case lv_noperm $SYM 1 "$out/lv_noperm.toml" lvt_noperm lvgl -- "$LV_PERM" "undeclared-symbol:lv_init"
begin "red (LVGL): defining a symbol the library exports, or any lv_ name, is a collision"
tool policy "$out/lv_collide.toml" "lv/lvt_collide;lvgl=1"
gate_case lv_collide $SYM 1 "$out/lv_collide.toml" lvt_collide lvgl -- "symbol-collision:lv_malloc"
tool policy "$out/lv_prefix.toml" "lv/lvt_prefix"
gate_case lv_prefix $SYM 1 "$out/lv_prefix.toml" lvt_prefix -- "symbol-collision:lv_fake_helper"
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(1 if any("lv_fake_helper" in u["defined"] for u in d["units"]) else 0)' "$out/facts/lvgl.json" \
  || fail "$CUR: lv_fake_helper is exported by the library after all"
begin "red (LVGL): the library's facts missing from the facts directory is a finding, not a pass"
tool policy "$out/lv_ok.toml" "lv/lvt_ok;lvgl=1"
gate_case lv_nolib $SYM 1 "$out/lv_ok.toml" lvt_ok -- "missing-dep-facts:gate//third_party/lvgl:lvgl" "undeclared-symbol:lv_init"
begin "green (LVGL): a permitted module and the throwaway test pass the symbols gate"
gate_case lv_ok $SYM 0 "$out/lv_ok.toml" lvt_ok lvgl --
tool policy "$out/lv_test.toml" "lv/lvgl_ui_test;lvgl=1" "lv/box"
gate_case lv_test $SYM 0 "$out/lv_test.toml" lvgl_ui_test lvgl box --
# T108: the headers of a gate-owned third-party library are not the product's text, like the toolchain's: the
# macros and include guards lvgl.h defines (_LV_CONCAT, _PARA, _LV_EVENT_LAST, __LV_UEFI_*_H__, ...) are no findings.
begin "green (LVGL): a product unit including lvgl.h, and the throwaway test, pass semantic-suppressions"
gate_case lv_ok $SEM 0 "$out/lv_ok.toml" lvt_ok lvgl --
gate_case lv_test $SEM 0 "$out/lv_test.toml" lvgl_ui_test lvgl box --
# ... but a product cannot undefine or redefine what the library defines, or a reserved name, behind its back.
begin "red (LVGL): a product #undef LV_COLOR_DEPTH, or #undef + #define _LV_CONCAT, after lvgl.h is reserved-macro"
tool policy "$out/lv_undef.toml" "lv/lvt_undef;lvgl=1"
gate_case lv_undef $SEM 1 "$out/lv_undef.toml" lvt_undef lvgl -- reserved-macro
tool policy "$out/lv_redef.toml" "lv/lvt_redef;lvgl=1"
gate_case lv_redef $SEM 1 "$out/lv_redef.toml" lvt_redef lvgl -- reserved-macro reserved-macro

LV_TESTS=(draws_a_label_and_a_button the_render_is_deterministic a_click_reaches_the_event_callback
          everything_deleted_gives_the_memory_back allocation_past_the_pool_fails_cleanly
          tiny_ttf_refuses_garbage_without_leaking tiny_ttf_glyphs_and_label_from_memory)
begin "LVGL: a pool handed in, a memory display, a click, no leak, clean failure past the pool (release)"
must_pass build //selftest/scratch_tp/lv:lvgl_ui_test_results --show-output
res="$(awk '/lvgl_ui_test_results/ && /buck-out/ {print $2}' "$out/$step.log" | tail -1)"
tool lvresults "$res" "${LV_TESTS[@]}" || fail "$CUR: results" "$res"
took

begin "LVGL: the same tests in san (ASan + UBSan on the library)"
must_pass build --target-platforms toolchains//:linux_san //selftest/scratch_tp/lv:lvgl_ui_test_results --show-output
res="$(awk '/lvgl_ui_test_results/ && /buck-out/ {print $2}' "$out/$step.log" | tail -1)"
tool lvresults "$res" "${LV_TESTS[@]}" || fail "$CUR: results" "$res"
took

# T114: LVGL is built with -fno-sanitize=function (its callbacks are cast to void*-typed pointers); product code is
# not. A product that calls through a pointer of the wrong function type is still caught in san.
begin "LVGL canary: product code calling through a mismatched function pointer type runs in release (valid test)"
must_pass build //selftest/scratch_tp/lv:fn_canary_results --show-output
res="$(awk '/fn_canary_results/ && /buck-out/ {print $2}' "$out/$step.log" | tail -1)"
tool fncanary "$res" pass || fail "$CUR: results" "$res"
begin "LVGL canary: ... and is still caught by -fsanitize=function in san (product code is not exempt)"
must_pass build --target-platforms toolchains//:linux_san //selftest/scratch_tp/lv:fn_canary_results --show-output
res="$(awk '/fn_canary_results/ && /buck-out/ {print $2}' "$out/$step.log" | tail -1)"
tool fncanary "$res" caught || fail "$CUR: results" "$res"

# Actions executed (not cached) by this run. A warm second run executes 0 in every build that succeeds; the
# builds that must fail (wrong sha256, manifest mismatch, a header that is not visible) are never cached.
awk '$1 == 0 {ok += $3} $1 != 0 {bad += $3; n++} END {printf "actions executed by successful builds: %d; by the %d builds that must fail: %d\n", ok, n, bad}' "$out/actions.txt"
echo "elapsed ${SECONDS}s"
echo "selftest/third_party.sh: all steps passed"
