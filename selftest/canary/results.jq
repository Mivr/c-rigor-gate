# The result files and the verdict of one grade, with only what differs between any two runs of the same code made equal, and only where
# it lives. Under `metadata`: the clock, the action counts and Buck2's stderr, of which the type stays, the name of the scratch directory, and
# the gate's own files in the manifest of `assemble`. In a verdict: core_sha256. Everywhere: the commit ids of the generated repository and of the gate, by their
# name. A grade that holds two ids for one name is refused.
def named($names): if type == "string" then reduce $names[] as $name (.; split($name.value) | join("<\($name.key)>"))
  elif type == "array" then map(named($names)) elif type == "object" then map_values(named($names)) else . end;
def settled: if type == "object" then with_entries(if .key | IN("seconds", "executed_actions", "cached_actions", "stderr_tail") then .value |= type else .value |= settled end)
  elif type == "array" then map(settled) elif type == "string" and contains("rigor-canaries.") then gsub("rigor-canaries\\.[A-Za-z0-9_]+"; "rigor-canaries.<scratch>") else . end;
def of_the_product: if type == "array" then map(select((type == "array" and (.[0] | tostring | startswith("gate/"))) | not)) else . end;
# $accepted: null, or the fields that may differ between two gates and what each must be here, computed from this side's gate: {commit, buckconfig,
# toolchain_buck, manifests, toolchain_findings, places}. A field in `places` that has another value is refused. A grade that assembled no tree has no such field, and says so.
def taken($want; $place): if . == $want then "<computed from the gate>" else error("\($place) is \(.), and the gate's own files give \($want)") end;
def row($want; $place): if type == "array" and (map(select(type == "array" and .[0] == ".buckconfig")) | length) == 1
  then map(if type == "array" and .[0] == ".buckconfig" then .[1] |= taken($want; $place) else . end) else error("\($place): not one row") end;
def field($places; $place; change): if $places | index([$place]) then change else . end;
def only(test; $place; change): if (map(select(test)) | length) == 1 then map(if test then change else . end) else error("\($place): not one row") end;
def is_verified: .rule == "toolchain-verified";
def manifests($a): reduce ($a.manifests | to_entries[]) as $one (.; "results/toolchain.json.findings[toolchain-verified].manifests[\($one.key)]" as $place
  | field($a.places; $place; only(.path == $one.key; $place; .sha256 |= taken($one.value; $place))));
def digest($a): "verdict.core.gates[toolchain].findings_sha256" as $place
  | field($a.places; $place; .core.gates |= only(.id == "toolchain"; $place; .findings_sha256 |= taken($a.toolchain_findings; $place)));
# The manifests of the toolchain, and the digest of the finding that lists them, are there only in an uncached grade.
def accept_toolchain($a): if any(.[]; .file == "results/toolchain.json" and any(.document.findings[]; is_verified)) then map(
    if .file == "verdict" then .document |= digest($a)
    elif .file == "results/toolchain.json" then .document.findings |= map(if is_verified then .manifests |= manifests($a) else . end) else . end) else . end;
def accept($a): .file as $file | .document |= if $file == "verdict" then
      field($a.places; "verdict.core.inputs.buckconfig_sha256"; .core.inputs.buckconfig_sha256 |= taken($a.buckconfig; "verdict.core.inputs.buckconfig_sha256"))
      | field($a.places; "verdict.core.inputs.toolchain_buck_sha256"; .core.inputs.toolchain_buck_sha256 |= taken($a.toolchain_buck; "verdict.core.inputs.toolchain_buck_sha256"))
      | field($a.places; "verdict.metadata.gate_metadata.assemble.manifest[.buckconfig]";
          .metadata.gate_metadata.assemble.manifest |= row($a.buckconfig; "verdict.metadata.gate_metadata.assemble.manifest[.buckconfig]"))
    elif $file == "results/assemble.json" then
      field($a.places; "results/assemble.json.metadata.manifest[.buckconfig]"; .metadata.manifest |= row($a.buckconfig; "results/assemble.json.metadata.manifest[.buckconfig]"))
    else . end;
def has_no_tree: ([.[] | select(.file == "verdict").document] | length == 1 and (.[0]
    | [.core.gates[] | select(.id == "assemble") | .status] == ["NOT_RUN"] and .core.inputs.buckconfig_sha256 == null and .core.inputs.toolchain_buck_sha256 == null
      and (.metadata.gate_metadata.assemble.manifest? == null))) and all(.[]; .file != "results/assemble.json");
def checked($a): if $a == null then . elif [.[] | select(.file == "verdict").document.core.inputs.gate_sha] != [$a.commit] then error("the verdict of another gate than \($a.commit)")
  elif has_no_tree then . elif all(.[]; .file != "results/assemble.json") then error("no results/assemble.json, and assemble is not NOT_RUN") else map(accept($a)) | accept_toolchain($a) end;
[inputs | {file: (input_filename | split("/") | if .[-2] == "results" then "results/\(.[-1])" else "verdict" end), document: .}] as $read | ($read | checked($accepted)) as $all
| [$all[] | if .file | IN("results/clone.json", "results/assemble.json") then .document.metadata // {} elif .file == "verdict" then .document.core.inputs else empty end
   | to_entries[] | select((.key | IN("base", "head", "merge_base", "gate_sha")) and (.value | type) == "string" and (.value | test("^[0-9a-f]{40}$"))) | {key, value}] | unique as $names
| if ($names | map(.key) | unique | length) != ($names | length) then error("two commit ids for one name: \($names)") else . end
| if ($all | map(.file) | unique | length) != $files or ($all | length) != $files then error("\($files) files hold \($all | length) documents") else . end
| (if $accepted == null then empty else {file: "tree", document: (if $read | has_no_tree then "none was assembled" else "assembled" end)} end), ($all[] | .document |= (
    if .gate == "assemble" and .metadata.manifest then .metadata.manifest |= of_the_product else . end
    | if .metadata.gate_metadata.assemble.manifest then .metadata.gate_metadata.assemble.manifest |= of_the_product else . end
    | if .metadata then .metadata |= settled else . end | named($names))
| if .file == "verdict" then del(.document.core_sha256) else . end)
