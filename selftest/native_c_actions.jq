# The run actions of an aquery (--output-all-attributes) whose owner starts with $scope, sorted out for selftest/toolchain.sh step 24:
# a compile is c_compile_chunk running native/compile.sh, a link is cxx_link_program running native/link.sh, and wrong is every
# other action of the scope that runs the toolchain's programs or has a category of C, as {owner, category, program}.
def owner: capture("target: `(?<label>[^ `]*)").label;
def program: (.cmd // "") | capture("^\\[[^,]*, (?<path>[^,\\]]*)").path? // "";
def wrapper($name): program | test("^buck-out/v2/art/root/[0-9a-f]+/native/__" + $name + "\\.sh__/" + $name + "\\.sh$");
def c_like: (.category | test("(^|_)(c|cc|cxx|compile|link|archive|ar|ld)(_|$)")) or ((.cmd // "") | test("/__llvm__/tree/bin/"));
[to_entries[] | select(.value.kind == "run" and (.key | owner | startswith($scope))) | .value + {owner: (.key | owner)}] as $actions
| {
    compiles: [$actions[] | select(.category == "c_compile_chunk" and wrapper("compile"))] | length,
    links: [$actions[] | select(.category == "cxx_link_program" and wrapper("link"))] | length,
    wrong: [$actions[] | select(c_like and ((.category == "c_compile_chunk" and wrapper("compile")) or (.category == "cxx_link_program" and wrapper("link")) | not))
      | {owner, category, program: program}]
  }
