#include "symbols_fuzz.h"

static const char fuzz_kind[] = "c_fuzz";
static const char entry_point[] = "LLVMFuzzerTestOneInput";
static const char *const hook_prefixes[] = {"LLVMFuzzer", "__", "_ZN6fuzzer"};
static const char *const denied_prefixes[] = {"__sanitizer_", "__asan_", "__ubsan_", "__msan_", "__lsan_", "__tsan_", "_ZN6fuzzer"};

static const char *const fixed_denied[] = {
    "LLVMFuzzerRunDriver", "exit", "_exit", "_Exit", "quick_exit", "pthread_exit", "thrd_exit", "syscall", "execl", "execle", "execlp", "execv",
    "execve", "execvp", "execvpe", "fexecve", "system", "popen", "posix_spawn", "posix_spawnp", "fork", "vfork", "clone",
    "kill", "killpg", "raise", "tgkill", "tkill", "sigqueue", "pthread_kill", "setjmp", "_setjmp", "sigsetjmp", "longjmp",
    "_longjmp", "siglongjmp", "__longjmp_chk", "error", "error_at_line", "err", "errx", "verr", "verrx",
    "atexit", "at_quick_exit", "on_exit", "__cxa_atexit", "__cxa_thread_atexit_impl", "signal", "sigaction", "sigset",
    "bsd_signal", "__sysv_signal", "sysv_signal", "pthread_atfork",
    "write", "writev", "pwrite", "pwrite64", "pwritev", "pwritev2", "fwrite", "fwrite_unlocked", "fputs", "fputs_unlocked",
    "puts", "fputc", "fputc_unlocked", "putc", "putc_unlocked", "putchar", "putchar_unlocked", "printf", "fprintf",
    "dprintf", "vprintf", "vfprintf", "vdprintf", "__printf_chk", "__fprintf_chk", "__vprintf_chk", "__vfprintf_chk",
    "__dprintf_chk", "__vdprintf_chk", "fputws", "fputws_unlocked", "fputwc", "fputwc_unlocked", "putwc", "putwc_unlocked",
    "putwchar", "putwchar_unlocked", "wprintf", "fwprintf", "vwprintf", "vfwprintf", "__fwprintf_chk", "__wprintf_chk",
    "__vfwprintf_chk", "__vwprintf_chk", "perror", "psignal", "psiginfo", "warn", "warnx", "vwarn", "vwarnx",
    "malloc_stats", "malloc_info", "syslog", "vsyslog", "__syslog_chk", "__vsyslog_chk", "sendfile", "sendfile64",
    "splice", "tee", "vmsplice", "copy_file_range", "send", "sendto", "sendmsg", "stdout", "stderr", "_IO_2_1_stdout_",
    "_IO_2_1_stderr_",
    "dup", "dup2", "dup3", "fcntl", "fcntl64", "ioctl", "fdopen", "fopen", "fopen64", "freopen", "freopen64", "fmemopen",
    "open", "open64", "openat", "openat64", "creat", "creat64", "__open_2", "__open64_2", "__openat_2", "__openat64_2",
    "name_to_handle_at", "open_by_handle_at", "opendir", "fdopendir", "tmpfile", "tmpfile64", "mkstemp", "mkstemp64",
    "mkostemp", "mkostemp64", "mkstemps", "mkostemps", "memfd_create", "pipe", "pipe2", "socket", "socketpair", "mmap",
    "mmap64",
    "dlsym", "dlvsym", "dlopen", "dlmopen", "dl_iterate_phdr", "getauxval", "dladdr", "dladdr1", "dlinfo",
    "link", "linkat", "symlink", "symlinkat", "rename", "renameat", "renameat2", "truncate", "truncate64", "ftruncate",
    "ftruncate64", "mkdir", "mkdirat", "mkdtemp", "mkfifo", "mkfifoat", "mknod", "mknodat",
    "mprotect", "pkey_mprotect", "mremap", "madvise", "posix_madvise", "ptrace", "prctl", "process_vm_writev",
    "process_vm_readv", "pidfd_open", "pidfd_send_signal", "pidfd_getfd", "getcontext", "setcontext", "swapcontext",
    "makecontext",
    "unlink", "unlinkat", "remove", "getppid", "environ", "__environ", "getenv", "secure_getenv", "setenv", "putenv", "unsetenv",
    "clearenv",
};

bool symbols_fuzz_target(struct text kind)
{
    return text_is(kind, fuzz_kind);
}

bool symbols_fuzz_entry(struct text symbol)
{
    return text_is(symbol, entry_point);
}

bool symbols_fuzz_denied(struct text symbol)
{
    bool denied = false;
    for (size_t index = 0; index < sizeof fixed_denied / sizeof fixed_denied[0]; index++) {
        denied = denied || text_is(symbol, fixed_denied[index]);
    }
    for (size_t index = 0; index < sizeof denied_prefixes / sizeof denied_prefixes[0]; index++) {
        denied = denied || text_starts_with(symbol, text_of(denied_prefixes[index]));
    }
    return denied;
}

bool symbols_fuzz_hook(struct text symbol)
{
    bool hook = false;
    for (size_t index = 0; index < sizeof hook_prefixes / sizeof hook_prefixes[0]; index++) {
        hook = hook || text_starts_with(symbol, text_of(hook_prefixes[index]));
    }
    return hook && !symbols_fuzz_entry(symbol);
}
