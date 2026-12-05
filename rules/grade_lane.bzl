"""`rigor lane-mutants`: the layout of the product, and the mutants of the modules the driver chose, built as a grade builds them. Nothing is
judged here, so no grade can come from it."""

load("@gate//rules:grade_evidence.bzl", "build_evidence", "is_built")
load("@gate//rules:grade_first.bzl", "RELEASE")
load("@gate//rules:grade_later.bzl", "mutated")
load("@gate//rules:grade_product.bzl", "load_product", "read_layout")

def lane_layout(ctx, plan):
    product = load_product(ctx, plan["cell"], plan["packages"])
    layout = None if product.broken else read_layout(ctx, product, [], True)
    ctx.output.print_json({"broken": product.broken, "layout": layout, "plan": plan["id"]})

def lane_mutants(ctx, plan):
    modules = mutated(load_product(ctx, plan["cell"], plan["packages"]))
    found = build_evidence(ctx, [(RELEASE, label, sub) for _, label, perf in modules for sub in [""] + (["perf"] if perf else [])])

    def output(label, sub):
        return ctx.output.ensure(found[(RELEASE, label, sub)]) if is_built(found, RELEASE, label, sub) else None
    made = {module: {"perf": output(label, "perf") if perf else None, "report": output(label, "")} for module, label, perf in modules}
    errors = [text for text in found.values() if type(text) == "string"]
    ctx.output.print_json({"errors": errors, "modules": made, "plan": plan["id"]})
