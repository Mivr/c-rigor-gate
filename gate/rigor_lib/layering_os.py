"""Gate `layering`, rule `os-header-outside-adapter`: only adapter modules may include OS headers.

An adapter is a module that a `port` edge of `architecture.toml` names as its provider (`to` is the module's
label, or the layer that lists it). Every other governed module sees the operating system only through port
interfaces, so a per-OS conformance suite has to pin the adapters alone.

The facts (`system_includes`) are the toolchain headers that product text includes, read from the line markers of
the preprocessed text (a user `#line` is never believed). A header is an OS header when it is not part of the C17
library and sits in the POSIX/Linux/Android/X11 families below, or in a directory of one of them.
"""

from rigor_lib import layering
from rigor_lib.findings import finding

RULE = "os-header-outside-adapter"

OS_HEADERS = frozenset((
    "unistd.h", "fcntl.h", "poll.h", "pthread.h", "sched.h", "semaphore.h", "dirent.h", "dlfcn.h", "netdb.h",
    "termios.h", "ftw.h", "glob.h", "grp.h", "pwd.h", "regex.h", "spawn.h", "syslog.h", "utime.h", "wordexp.h",
    "aio.h", "mqueue.h", "libgen.h", "fnmatch.h", "ifaddrs.h", "ucontext.h", "langinfo.h", "nl_types.h",
    "strings.h", "stropts.h", "tar.h", "cpio.h", "monetary.h", "sysexits.h", "poll.h", "windows.h", "winsock2.h",
    "io.h", "malloc.h", "alloca.h", "endian.h", "byteswap.h", "execinfo.h", "err.h", "error.h", "fts.h",
    "mntent.h", "paths.h", "pty.h", "utmp.h", "utmpx.h", "wait.h", "iconv.h",
))
OS_DIRECTORIES = ("sys/", "X11/", "linux/", "asm/", "asm-generic/", "netinet/", "arpa/", "net/", "android/",
                  "bsd/", "mach/", "libkern/", "os/", "windows/")


def is_os_header(name):
    """Is the toolchain header `name` (relative to its include root, `sys/mman.h`) an OS header?"""
    return name in OS_HEADERS or name.startswith(OS_DIRECTORIES)


def adapters(arch):
    """The endpoints (layer names or module labels) that a port edge names as its provider."""
    return frozenset(edge.target for edge in arch.edges if edge.kind == "port")


def is_adapter(arch, label, layer):
    return any((endpoint == layer) if endpoint in arch.layers else (endpoint == label)
               for endpoint in adapters(arch))


def module_findings(arch, facts, layer):
    """One finding per OS header include of a governed module that is not an adapter."""
    if is_adapter(arch, facts.label, layer):
        return []
    return [finding(RULE, target=facts.label, unit=unit.name, header=header, file=file, line=line, layer=layer)
            for unit in facts.units for header, file, line in sorted(unit.system_includes) if is_os_header(header)]
