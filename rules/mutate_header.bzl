"""Header mutants (docs/mutate.md, "Header constants"): a constant of a product header, `n+1` and `n-1`, compiled into
every object of the test links that uses it (`mutate_tool compile-header`), decided like the module's mutants and run
with the other objects of the link as they are.

The objects are those of `mutant_header_merge`, in its order: each is a struct with `src`, `argsfile`, `needed`, `kind`
(`module`, `test` or `dep`), `rel` (a module source) and `real` (the object Buck2 linked into the test)."""

# Objects compiled by one `mutant_compile_header` action.
HEADER_PACK = 64

def header_mutants(header):
    """The mutants of the merged constants: [struct(id, users, spec)], in the order of the constants."""
    found = []
    for constant in header["constants"]:
        users = [user["object"] for user in constant["objects"]]
        if not users:
            fail("header constant {} of {} has no object that uses it".format(constant["name"], constant["file"]))
        paths = []
        for user in constant["objects"]:
            paths += [p for p in user["paths"] if p not in paths]
        for mutant in constant["mutants"]:
            spec = {"begin": constant["begin"], "end": constant["end"], "id": mutant["id"], "original": constant["literal"], "paths": paths, "replacement": mutant["replacement"]}
            found.append(struct(id = mutant["id"], users = users, spec = spec))
    return found

def _compile_pack(cfg, actions, pack, specs, ident, extra):
    """One action compiles every (id, object) of PACK; id `-` is the object's baseline. Returns {(id, object): (obj, info)}."""
    spec = actions.write_json("header/spec/{}.json".format(ident), {"mutants": [specs[i] for i in sorted(set([i for i, _ in pack])) if i != "-"]})
    outputs = {}
    items = []
    hidden = []
    for mid, index in pack:
        entry = cfg.header_objects[index]
        obj = actions.declare_output("header/obj/{}/{}/{}.o".format(ident, mid, index))
        info = actions.declare_output("header/obj/{}/{}/{}.json".format(ident, mid, index))
        outputs[(mid, index)] = (obj, info)
        items.append(cmd_args("--item", mid, entry.src, entry.argsfile, obj.as_output(), info.as_output()))
        hidden += entry.needed
    actions.run(
        cmd_args(cfg.tool, "compile-header", "--specs", spec, items, "--", cfg.compiler, extra, hidden = hidden),
        category = "mutant_compile_header_o0" if extra else "mutant_compile_header",
        identifier = ident,
    )
    return outputs

def header_compile(cfg, actions, mutants, extra, ident):
    """Every object of every mutant, and the baseline of every object they use, packed by HEADER_PACK."""
    work = [(m.id, index) for m in mutants for index in m.users]
    work += [("-", index) for index in sorted(set([index for m in mutants for index in m.users]))]
    specs = {m.id: m.spec for m in mutants}
    outputs = {}
    for start in range(0, len(work), HEADER_PACK):
        pack = work[start:start + HEADER_PACK]
        outputs.update(_compile_pack(cfg, actions, pack, specs, "{}/{}".format(ident, start // HEADER_PACK), extra))
    return outputs

def header_infos(compiled):
    return [info for _, info in compiled.values()]

def header_decide(artifacts, mutants, compiled):
    """From the records of COMPILED: ({id: 'unviable'|'same'|'live'}, {id: [record...]})."""
    states = {}
    records = {}
    for m in mutants:
        own = [artifacts[compiled[(m.id, index)][1]].read_json() for index in m.users]
        base = [artifacts[compiled[("-", index)][1]].read_json() for index in m.users]
        records[m.id] = own
        if any([r["status"] != "ok" for r in own]):
            states[m.id] = "unviable"
        elif all([own[i]["hash"] == base[i]["hash"] for i in range(len(own))]):
            states[m.id] = "same"
        else:
            states[m.id] = "live"
    return states, records

def header_entry(cfg, m, objects):
    """The link of mutant M: the module's objects (its own where it recompiled one), the recompiled objects of the
    libraries before the archives, and a swap for each recompiled test object."""
    own = {}
    deps = []
    swaps = []
    for index in m.users:
        entry = cfg.header_objects[index]
        if entry.kind == "module":
            own[entry.rel] = objects[index]
        elif entry.kind == "dep":
            deps.append(objects[index])
        else:
            swaps.append((entry.real, objects[index]))
    return [own.get(r, cfg.base_obj[r]) for r in cfg.rels] + deps, swaps

def header_manifest(m, compiled, low, runs):
    """The manifest entry of mutant M: the records of its objects and their baselines, at -O2 and (when compiled) -O0."""
    objects = []
    for index in m.users:
        entry = {"base": compiled[("-", index)][1], "info": compiled[(m.id, index)][1]}
        if (m.id, index) in low:
            entry["o0"] = low[(m.id, index)][1]
            entry["base_o0"] = low[("-", index)][1]
        objects.append(entry)
    return {"objects": objects, "runs": runs}
