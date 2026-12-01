"""Stage E1 of the graph engine (#364, docs/design/grade-graph.md 2.3): the evidence of every gate up to `tests-stub` in
`buck2 build --keep-going` commands, and, from their build reports, what each of the in-process engine's builds would
have reported.

E1 is two builds (`Builds`), split where the in-process grade writes its first generated package: the evidence of
`facts` and `build`, then, once `gate-structure` is written, that of `structure`, `mode-divergence` and the sanitizer
modes. So the product is built, as in process, while no `gate-structure` exists: a product target that names one fails
on the missing package, with Buck2's words for it (canary `scaffold-cell-dep`). Each build is a `Stage`.

A planner of the in-process engine builds a list of labels in one mode (`--target-platforms toolchains//:<platform>`),
reads the build report, Buck2's exit code and stderr, and counts the actions with `log what-ran`. Here each such build is
a `Request` (its platform and labels, `[calls]` sub-targets included). E1 builds the union: a release label by name, as
before (E1 runs with `--target-platforms toolchains//:linux_release`); a label of another mode through a `rigor_evidence`
target of the generated package `gate-evidence` (rules/grade_graph.bzl), which configures it as `--target-platforms`
would, so its actions, keys and outputs are those of the in-process build. `answer` then gives each request what its
own build would have given:

  * the report's entries of its labels, keyed as the in-process report keys them;
  * the exit code: 0 when every one of its targets built, else E1's (Buck2 exits 3 for a failed build in both);
  * Buck2's text: E1's stderr where the planner keeps a tail (metadata only), and the messages of the request's own
    failed targets (the build report holds each with the failed action's stdout and stderr), which is what a planner
    searches (the sanitizer start-up check of `tests-msan` and `tests-tsan`);
  * the actions it executed and found in the cache: those of E1 (`log what-ran`) whose owner is one of its targets in
    its mode. An action of a shared dependency (a compile of a library, a toolchain unpack) belongs to no request.
"""

import hashlib
import os
import re
from dataclasses import dataclass

from rigor_lib import cells, grade_build, grade_context, grade_packages, graph_events, jsonio
from rigor_lib.errors import InternalError

RELEASE = "linux_release"
PLATFORMS = (RELEASE, "linux_san", "linux_msan", "linux_tsan", "android_release", "linux_fuzz")
LOAD_LINE = 'load("@gate//rules:grade_graph.bzl", "rigor_evidence")\n'
BUILD_FAILED = 3   # Buck2's exit code for a build with a failed target (`buck2 build` in both engines)
_TOOLCHAINS = "toolchains//:"
_SUB_TARGET = re.compile(r"\[[A-Za-z0-9_.-]+\]$")
_IDENTITY = re.compile(r"(?P<owner>\S+) \((?P<platform>[^()#\s]+)#[0-9a-f]+\) \(")


@dataclass(frozen=True)
class Request:
    """One build of the in-process engine: its labels (as results write them; `[calls]` sub-targets as given) in
    `toolchains//:<platform>`."""
    platform: str
    labels: tuple

    def targets(self):
        """The targets of its labels, sub-targets dropped, in order, each once."""
        return tuple(dict.fromkeys(base(label) for label in self.labels))


@dataclass(frozen=True)
class Answer:
    """What a Request's own build would have given (module docstring)."""
    results: dict      # the build report's entries of its targets, keyed as the request names them
    exit_code: int
    stderr: str        # Buck2's stderr of E1 (the planners keep a tail of it as metadata)
    failures: str      # the messages of its own failed targets
    executed: int
    cached: int


def base(label):
    """A label without its sub-target (`//a:b[calls]` -> `//a:b`)."""
    return _SUB_TARGET.sub("", label)


def platform_of(target_platform):
    """`toolchains//:linux_san` -> `linux_san`; anything else is an internal error."""
    name = target_platform[len(_TOOLCHAINS):] if target_platform.startswith(_TOOLCHAINS) else None
    if name not in PLATFORMS:
        raise InternalError("no E1 platform: %r" % (target_platform,))
    return name


def wrapper_name(platform, label):
    """The `rigor_evidence` target of `label` in `platform`: from both alone, so its key never moves with the others."""
    digest = hashlib.sha256(("%s %s" % (platform, label)).encode("utf-8")).hexdigest()[:10]
    return "e_%s_%s_%s" % (platform, re.sub(r"[^A-Za-z0-9_]", "_", label.partition("//")[2]), digest)


def package_text(wrapped, cell):
    """The BUCK file of `gate-evidence`: one `rigor_evidence` per (platform, target) of `wrapped`, sorted."""
    calls = ["rigor_evidence(name = %s, platform = %s, actual = %s)\n" % (
        _quoted(wrapper_name(platform, label)), _quoted(platform), _quoted(cells.buck_label(label, cell)))
        for platform, label in sorted(wrapped)]
    return LOAD_LINE + "\n" + "".join(calls)


def _quoted(text):
    return grade_packages.starlark_string(text)


class Stage:
    """One `buck2 build --keep-going` of a set of Requests (and of `extra` labels beside them, the judges of a stage):
    `build` once, then `answer` each."""

    def __init__(self, tree, work, uncached, name="e1", flags=()):
        self.tree, self.work, self.uncached, self.name, self.flags = tree, work, uncached, name, list(flags)
        self.code, self.stderr, self.report, self.strings, self.counts = None, "", {}, {}, {}
        self.lines = []

    def requested(self, request, label):
        """What the build names on the command line for `label` of `request`."""
        if request.platform == RELEASE:
            return label
        sub = label[len(base(label)):]
        return grade_packages.label("//%s:%s" % (grade_packages.EVIDENCE, wrapper_name(request.platform, base(label))),
                                    self.tree) + sub

    def events(self):
        return os.path.join(self.work, self.name + graph_events.SUFFIX)

    def build(self, requests, extra=()):
        """Build `requests` and `extra`; no build when there is nothing to build. `gate-evidence` must already name the
        targets of the requests in another mode (`Builds`)."""
        evidence = [self.requested(r, label) for r in requests for label in r.labels]
        labels = list(dict.fromkeys(evidence + list(extra)))
        if not labels:
            return
        path = os.path.join(self.work, "build-report-%s.json" % self.name)
        flags = ["--no-remote-cache"] if self.uncached else []
        self.code, _, self.stderr = grade_build.run_buck(self.tree, ["build", "--target-platforms", _TOOLCHAINS + RELEASE,
                                                                     "--keep-going", "--build-report", path,
                                                                     "--event-log", self.events()]
                                                         + self.flags + flags + labels, compiles=bool(evidence))
        self.lines = graph_events.what_ran(self.events(), grade_context.tree_cell(self.tree))
        self.counts = owner_counts(self.lines)
        self.report, self.strings = read_report(path, self.tree)

    def answer(self, request):
        """The Answer of `request` (module docstring)."""
        results, failed, executed, cached = {}, [], 0, 0
        for target in request.targets():
            entry = self.report.get(base(self.requested(request, target)))
            if entry is not None:
                results[target] = entry
            if entry is None or entry.get("success") != "SUCCESS":
                failed.append(entry)
            done, hit = self.counts.get((target, request.platform), (0, 0))
            executed, cached = executed + done, cached + hit
        code = 0 if not failed else (self.code or BUILD_FAILED)
        return Answer(results, code, self.stderr, messages(failed, self.strings), executed, cached)


def wrapped(requests):
    """{(platform, target)} of the requests' targets in another mode than release: the targets of `gate-evidence`."""
    return {(r.platform, target) for r in requests if r.platform != RELEASE for target in r.targets()}


class Builds:
    """The builds of the graph engine over one tree, in turn and in its one daemon (module docstring): each request is
    answered by the build that built it. `gate-evidence` names every target in another mode of every request known so
    far; it is written before the first build, and written again, with what it held, before a build that needs more (a
    target's `rigor_evidence` is named after its platform and label alone, so its key never moves)."""

    def __init__(self, tree, work, uncached, every=(), flags=(), prefix="e1-"):
        self.tree, self.work, self.uncached, self.flags, self.prefix = tree, work, uncached, list(flags), prefix
        self.every = list(every)
        self.written = None
        self.done = []    # [(requests, Stage)]

    def _evidence(self, requests):
        wanted = wrapped(self.every + list(requests))
        if not wanted or (self.written is not None and wanted <= self.written):
            return
        wanted |= self.written or set()
        text = package_text(wanted, grade_context.tree_cell(self.tree)).encode("utf-8")
        if self.written is not None:
            grade_packages.remove(self.tree, grade_packages.EVIDENCE)
        grade_packages.write(self.tree, grade_packages.EVIDENCE, [(grade_packages.BUILD_FILE, text)])
        self.written = wanted

    def build(self, requests, extra=(), more=()):
        """One build of `requests` and `extra`; `more` are requests a later build will make (written now with these)."""
        self.every.extend(more)
        self._evidence(requests)
        stage = Stage(self.tree, self.work, self.uncached, "%s%d" % (self.prefix, len(self.done) + 1), self.flags)
        stage.build([r for r in requests if r.labels], extra)
        self.done.append((list(requests), stage))
        return stage

    def answer(self, request):
        for requests, stage in self.done:
            if any(r is request for r in requests):
                return stage.answer(request)
        raise InternalError("no build of the graph engine built %r" % (request,))

    def lines(self):
        """The `what_ran` lines of every build so far, in order."""
        return [line for _, stage in self.done for line in stage.lines]


def read_report(path, tree):
    """(results keyed as `grade_build.read_report` keys them, the report's `strings`): ({}, {}) without a report."""
    results = grade_build.read_report(path, tree)
    if results is None:
        return {}, {}
    strings = jsonio.strict_loads(jsonio.read_bytes(path)).get("strings", {})
    if not isinstance(strings, dict):
        raise InternalError("odd build report: strings")
    return results, strings


def messages(entries, strings):
    """The messages of the errors of failed report entries, in order (`message_content` keys into `strings`)."""
    texts = []
    for entry in entries:
        for configured in sorted((entry or {}).get("configured", {}).items()):
            for error in configured[1].get("errors", []):
                texts.append(strings.get(str(error.get("message_content")), ""))
    return "\n".join(texts)


def owner_counts(lines):
    """{(owner label, platform): (executed, cached)} of `grade_build.what_ran` lines; an action whose owner is not a
    configured target of a toolchains platform belongs to none."""
    counts = {}
    for identity, executor in lines:
        match = _IDENTITY.match(identity)
        if match is None or not match.group("platform").startswith(_TOOLCHAINS):
            continue
        key = (match.group("owner"), match.group("platform")[len(_TOOLCHAINS):])
        done, hit = counts.get(key, (0, 0))
        counts[key] = (done, hit + 1) if executor == "cache" else (done + 1, hit)
    return counts
