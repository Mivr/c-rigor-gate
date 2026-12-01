"""Build evidence with failures as data: a target that does not configure, analyse or build is a text, never a stop."""

TAIL = 4000

def build_evidence(ctx, wanted):
    """{(mode, label, sub-target): artifact or error text} of every wanted triple."""
    pairs = {(mode, label): True for mode, label, _ in wanted}.keys()
    nodes = ctx.lazy.join_all([
        ctx.lazy.configured_target_node(label, target_platform = "toolchains//:" + mode).catch()
        for mode, label in pairs
    ]).resolve()
    configured = dict(zip(pairs, nodes))
    sound = [pair for pair in pairs if configured[pair].is_ok()]
    analysed = ctx.lazy.join_all([ctx.lazy.analysis(configured[pair].unwrap()).catch() for pair in sound]).resolve()
    configured.update(zip(sound, analysed))
    found, declared = {}, []
    for key in wanted:
        mode, label, sub = key
        result = configured[(mode, label)]
        if not result.is_ok():
            found[key] = result.unwrap_err().message
            continue
        info = result.unwrap().providers()[DefaultInfo]
        info = info.sub_targets[sub][DefaultInfo] if sub else info
        if len(info.default_outputs) == 1:
            declared.append((key, info.default_outputs[0]))
        else:
            found[key] = "no output"
    built = ctx.lazy.join_all([ctx.lazy.build_artifact(artifact).catch() for _, artifact in declared]).resolve()
    for (key, artifact), result in zip(declared, built):
        found[key] = artifact if result.is_ok() else result.unwrap_err().message
    return found

def is_built(found, mode, label, sub = ""):
    return type(found[(mode, label, sub)]) != "string"

def build_status(found, mode, labels):
    """What Buck2 would have said of a build of `labels` in `mode`, as the judges read it."""
    outcomes = []
    for label in labels:
        value = found[(mode, label, "")]
        outcomes.append([label, "built" if type(value) != "string" else "missing-output" if value == "no output" else "failed"])
    return {"exit_code": 3 if [o for _, o in outcomes if o == "failed"] else 0, "outcomes": outcomes}

def stderr_tail(found, keys):
    """{"stderr_tail": the first error of `keys`}, or nothing: what a result shows of a build that failed."""
    errors = [found[key] for key in keys if type(found[key]) == "string" and found[key] != "no output"]
    return {"stderr_tail": errors[0][-TAIL:]} if errors else {}

def is_clean(status):
    return all([outcome == "built" for _, outcome in status["outcomes"]])

def index_text(number):
    """At least three digits. Every number has its own text: a product can have more than 1,000 targets."""
    return "0" * (3 - len(str(number))) + str(number)

def safe_name(name):
    return "".join([c if c.isalnum() or c in "_.-" else "_" for c in name.elems()])

def results_files(found, mode, labels, shown):
    """The results file of every built test, named as the judges expect it."""
    return {
        "{}-{}.jsonl".format(index_text(number), safe_name(shown(label))): found[(mode, label, "")]
        for number, label in enumerate(labels)
        if is_built(found, mode, label)
    }
