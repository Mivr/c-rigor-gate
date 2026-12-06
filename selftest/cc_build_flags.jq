# What reaches the compiler and the linker in the C actions of `buck2 aquery --output-all-attributes`, with every argsfile written out, against
# native/tools/cc_build.sh (#561): $compile and $link are its flags, $scope the start of the labels whose actions count. The arguments that
# the toolchain and Buck2 add themselves are left out by name; whatever else is left must be exactly those flags, in their order.
def norm: sub("^buck-out/v2/art-anon/anonaquery_placeholder/"; "anon/") | sub("^buck-out/v2/art/"; "")
  | gsub("/[0-9a-f]{16}(-[0-9a-f]{16})?/"; "/") | gsub("/aquery_placeholder/"; "/");
def label_key($id): capture("target: `(?<cell>[a-z_]+)//(?<pkg>[^:]*):(?<name>[^ `]+)") | "\(.cell)/\(.pkg)/__\(.name)__/\($id)" | gsub("/+"; "/");
def unquote: if test("^\".*\"$") then .[1:-1] else . end;
def argv: .[1:-1] | split(", ");
def expand($files; $from):
  if startswith("@") then (.[1:] | norm) as $key | ($files[$key] // error("an argsfile that no write action makes: " + $key))
    | .[] | expand($files; $key | sub(".*/"; ""))
  else {from: $from, arg: .} end;
def single: test("^(--target=x86_64-unknown-linux-gnu|-nostdinc|-fdebug-compilation-dir=\\.|-fcoverage-compilation-dir=\\.|-fuse-ld=lld|-rtlib=libgcc|-unwindlib=libgcc)$")
  or test("^(-resource-dir|--sysroot|--gcc-install-dir|--ld-path)=buck-out/v2/art/toolchains/");
def pair_value($key): {"-isystem": "^buck-out/v2/art/toolchains/", "-o": "^buck-out/", "-c": "^[a-z][^ ]*\\.c$"}[$key];
def toolchain_group: test("(^compiler_type_args|deps_cxx_args|file_prefix_cxx_args)$");
def group_ok($from; $args):
  if $from == "compiler_type_args" then $args == ["-Xclang", "-fdebug-compilation-dir", "-Xclang", ".", "-fcolor-diagnostics"]
  elif ($from | endswith("deps_cxx_args")) then ($args | length) % 2 == 0
    and ([range(0; $args | length; 2) as $i | $args[$i] == "-I" and ($args[$i + 1] | startswith("buck-out/"))] | all)
  else $args | map(startswith("-ffile-prefix-map=buck-out/")) | all end;
def own($token): ($token.from == "cmd" and ($token.arg | single))
  or ($token.from | endswith(".cxx_link_argsfile")) and ($token.arg | test("^buck-out/[^ ]+\\.(o|a)$"));
def pair_key($token): if ($token.from == "cmd" and pair_value($token.arg) != null) or (($token.from | endswith(".cxx_link_argsfile")) and $token.arg == "-o")
  then $token.arg else null end;
def left:
  .[1:] | reduce .[] as $token ({pending: null, kept: []};
    if .pending != null then
      (pair_value(.pending) // "^buck-out/") as $pattern
      | (if ($token.arg | test($pattern)) then . else .kept += [.pending, $token.arg] end) | .pending = null
    elif ($token.from | toolchain_group) or own($token) then .
    elif pair_key($token) != null then .pending = pair_key($token)
    else .kept += [$token.arg] end) | .kept + (if .pending then [.pending] else [] end);
([to_entries[] | select(.value.kind == "write") | {key: (.value.identifier as $id | .key | label_key($id)), value: (.value.contents | split("\n") | map(select(. != "") | unquote))}]
  | group_by(.key) | map(if (map(.value) | unique | length) > 1 then error("one argsfile, two contents: " + .[0].key) else .[0] end) | from_entries) as $files
| [to_entries[] | select(.value.kind == "run" and (.value.category == "c_compile" or .value.category == "cxx_link_executable"))
    | select(.key | test("target: `" + $scope))
    | (.value.cmd | argv) as $argv
    | [$argv[] | expand($files; "cmd")] as $tokens
    | {action: (.key | capture("target: `(?<l>[^ ]+)").l), category: .value.category, file: ($argv | last),
       clang: ($argv[0] | test("^buck-out/v2/art/toolchains/[^ ]+/bin/clang-[0-9]+$")),
       groups: ([$tokens | group_by(.from)[] | select(.[0].from | toolchain_group) | group_ok(.[0].from; map(.arg))] | all),
       left: ($tokens | left)}]
| {compiles: map(select(.category == "c_compile")) | length, links: map(select(.category == "cxx_link_executable")) | length,
   wrong: map(select(.clang and .groups and .left == (if .category == "c_compile" then $compile else $link end) | not))}
