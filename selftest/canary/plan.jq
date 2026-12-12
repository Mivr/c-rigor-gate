# What canary/pack grades: the line `selection TEXT`, the line `uncached ID`, and `grade ID` for each canary in the order they start: the
# uncached one (the longest grade, which ended the pack's wall when it waited for the controls), the controls, and the others, the ones that
# run the most gates first. The inputs are the expect.json files of the whole pack, and `values` is how many values they hold. Refuses a pack
# or a selection that would leave something out (a control, except in a part of --part: docs/canaries.md), and an expect.json that
# expects nothing or that `one` and judge.jq would not look at in full.
def refuse: "pack: \(.)\n" | halt_error(2);
def keys_known: ["absent", "bypass", "contains", "control", "description", "exit", "fail", "not_run", "pending", "verify"];
def text: type == "string" and test("\\S") and (test("\n") | not);
def names: type == "array" and . != [] and all(.[]; type == "string" and test("^\\S+$")) and length == (unique | length);
def filled(check): type == "object" and . != {} and all(.[]; check);
def wrong: # what is wrong with an expect.json
  if type != "object" then "not an object"
  elif keys - keys_known != [] then "unknown keys \(keys - keys_known)"
  elif ([.fail, .verify, .control | select(. != null)] | length) != 1 then "a canary needs one of `fail`, `verify` and `control`"
  elif has("control") and .control != true then "`control` is true or not there"
  elif has("fail") and (.fail | filled(names) | not) then "`fail` wants the rules of at least one gate"
  elif has("verify") and (.verify | filled(text) and keys == ["refused", "require_tier"] and (.require_tier | IN("merge", "nightly")) | not) then "`verify` wants `require_tier` and `refused`"
  elif has("fail") == false and (has("not_run") or has("exit")) then "`not_run` and `exit` go with `fail`"
  elif has("not_run") and (.not_run | . == [] or names | not) or has("absent") and (.absent | names | not) then "`not_run` and `absent` want names"
  elif has("exit") and (.exit | IN(1, 2) | not) then "`exit` is 1 or 2"
  elif has("contains") and (.contains | filled(text) | not) then "`contains` wants a text for each gate"
  elif has("pending") and (.pending | text | not) then "`pending` wants a text"
  else empty end;
(reduce inputs as $expect ({}; .[input_filename | split("/")[-2]] += [$expect])) as $read
| ($read | keys) as $ids | ($read | map_values(.[0])) as $pack
| if $ids == [] then "the pack is empty" | refuse else . end
| ($names | split("\n") | map(select(. != ""))) as $directories
| if $ids != ($directories | sort) or any($read[]; length != 1) then "not every directory of the pack has one expect.json" | refuse else . end
| ($ids[] | select(test("^[A-Za-z0-9][A-Za-z0-9._-]*$") | not) | "a canary cannot have the name \(tojson)" | refuse),
  ($pack | to_entries[] | "\(.key)/expect.json: \(.value | wrong)" | refuse),
  (select([$read[][] | tostream | select(length == 2)] | length != $values) | "an expect.json has a key twice" | refuse),
  ( [$ids[] | select($pack[.].control == true)] as $controls
  | ($only | split("\n") | map(select(. != ""))) as $only
  | ($selection + $parted | split("\n") | map(gsub("^\\s+|\\s+$"; "") | select(. != ""))) as $listed
  | (if $select != "" then $listed else $only end) as $named
  | (if $named == [] and $select == "" then $ids else [$ids[] | select(IN($named[]))] end) as $chosen
  | (if $uncached != "" then $uncached elif $tripwires then ($ids | .[$day % length]) else "weak-test" end) as $uncached
  | if $only != [] and $select != "" then "--only and --select exclude each other" | refuse
    elif $named - $ids != [] then "unknown canaries: \($named - $ids)" | refuse
    elif $select != "" and $part == "" and $controls - $chosen != [] then "\($select) leaves out controls: \($controls - $chosen)" | refuse
    elif $ids | index($uncached) == null then "there is no canary \($uncached) to grade --uncached" | refuse
    else . end
  | (($order | split("\n") | map(select(. != ""))) - ["toolchain"] - [$pack[] | select(.pending == null and .control != true) | .fail // {} | keys[]]) as $blind
  | if ($tripwires or $only != [] | not) and $blind != [] then "no live canary expects these gates to fail: \($blind)\n" | halt_error(1) else . end
  | (if $part != "" then "--part \($part)" elif $select != "" then "--select \($select)" elif $only != [] then "--only" else "the whole pack" end) as $source
  | ($chosen | index($uncached) != null) as $cold
  | "selection grading \($chosen | length) of \($ids | length) canaries (\($source)), skipping \(($ids | length) - ($chosen | length)); uncached: \(if $cold then $uncached else "none (\($uncached) is not selected)" end)",
    "uncached \($uncached)",
    ($chosen | sort_by(. != $uncached, $pack[.].control != true, ($pack[.] | if .verify then 0 else .not_run // [] | length + 1 end), .)[] | "grade \(.)") )
