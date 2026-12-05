"""One grading inside a BXL command: the plan and the files the driver put beside the product, and the judges as actions."""

load("@gate//rules:grade_product.bzl", "load_product", "no_product", "shown_label")

INPUTS = "project//grade/inputs"
LISTS = ["ALLOWED_LABELS", "ALLOWED_TEST_LABELS", "LIFETIME_EXPORTS", "LIFETIME_TYPES", "REGISTRATION_CALLS", "RESERVED_PREFIXES"]
POLICY = ["policy.toml", "ram-budget.toml"]   # a judge reads the budget beside the policy: without it there it finds none and passes
ARCHIVE = ".tar"

def _name(node):
    return str(node).rpartition("/")[2]

def _third_party(ctx, actions):
    root, lists = "gate//third_party", {}
    for folder in [""] + [_name(node) + "/" for node in ctx.fs.list(root, dirs_only = True)]:
        for name in LISTS:
            if ctx.fs.exists("{}/{}{}".format(root, folder, name)):
                lists[folder + name] = ctx.fs.source("{}/{}{}".format(root, folder, name))
    return actions.copied_dir("third_party", lists)

def _written(grade, name):
    """NAME=SHA256=SIZE of the archive NAME.tar as the driver wrote it, for the judge to check before it unpacks it."""
    about = grade.plan["archives"][name + ARCHIVE]
    return "{}={}={}".format(name, about["sha256"], about["size"])

def _judge(grade, gate, roles, table = None):
    """The judge of `gate` over `roles`: an artifact, a text (a path) or None for each. An input NAME.tar is given as `unpacked(NAME)`."""
    archives = {}
    values = {}
    for role, value in roles.items():
        if type(value) == "record" or type(value) == "struct":
            archives[value.unpacked] = grade.inputs[value.unpacked + ARCHIVE]
            values[role] = "@UNPACKED@/" + value.unpacked
        else:
            values[role] = value
    actions = grade.actions
    manifest = actions.write_json("manifests/{}.json".format(gate), {"gate": gate, "inputs": values, "schema": 1}, with_inputs = True)
    out = actions.declare_output("judgements/" + gate, dir = True)
    actions.run(
        cmd_args(
            "/bin/sh",
            grade.wrapper,
            out.as_output(),
            grade.inputs["rigor"],
            gate,
            manifest,
            table or "",
            [cmd_args(archive, format = _written(grade, name) + "={}") for name, archive in sorted(archives.items())],
            hidden = grade.policies if values.get("policy") else [],
        ),
        category = "judge",
        identifier = gate,
    )
    grade.judged[gate] = out
    return out

def unpacked(grade, name):
    """The directory the driver packed as NAME.tar, or None without one."""
    return struct(unpacked = name) if name + ARCHIVE in grade.inputs else None

def directory(grade, name, files):
    return grade.actions.copied_dir("evidence/" + name, files)

def document(grade, name, value):
    return grade.actions.write_json("plans/{}.json".format(name), _shown(grade.product, value))

def _shown(product, value):
    if type(value) == "string":
        return shown_label(product, value)
    if type(value) == "list":
        return [_shown(product, item) for item in value]
    if type(value) == "dict":
        return {_shown(product, key): _shown(product, item) for key, item in value.items()}
    return value

def given(grade, name):
    """The input file NAME, or None when the driver gave none."""
    return grade.inputs.get(name)

def required(grade, name):
    """The input file NAME, or a path where there is none: the judge that needs it says so."""
    return grade.inputs.get(name, "missing/" + name)

def open_grade(ctx, plan):
    actions = ctx.bxl_actions(target_platform = "toolchains//:linux_release").actions
    inputs = {_name(node): ctx.fs.source(node) for node in ctx.fs.list(INPUTS)}
    if sorted(inputs.keys()) != sorted(plan["inputs"]):   # most files are optional for their judge, which passes without them
        fail("the inputs are {}, the plan names {}".format(sorted(inputs.keys()), sorted(plan["inputs"])))
    policies = actions.copied_dir("policy", {name: inputs[name] for name in POLICY if name in inputs})
    inputs["policy.toml"] = policies.project("policy.toml")
    return struct(
        ctx = ctx,
        plan = plan,
        actions = actions,
        inputs = inputs,
        policies = policies,
        third_party = _third_party(ctx, actions),
        wrapper = ctx.fs.source("gate//rules/grade_judge.sh"),
        product = load_product(ctx, plan["cell"], plan["packages"]) if plan.get("build", True) else no_product(plan["cell"]),
        judge = _judge,
        judged = {},
        driver = {},
    )

def close_grade(grade, **more):
    """Print what the driver reads: where each judgement is, and what only this command knows about the builds."""
    output = grade.ctx.output
    judged = {gate: output.ensure(artifact) for gate, artifact in grade.judged.items()}
    answer = {"broken": grade.product.broken, "driver": _shown(grade.product, grade.driver), "judged": judged, "plan": grade.plan["id"]}
    output.print_json(answer | {name: _shown(grade.product, value) for name, value in more.items()})
