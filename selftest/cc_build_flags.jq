# What reaches the compiler and the linker in the C actions of `buck2 aquery --output-all-attributes`, with every argsfile written out, against
# native/tools/cc_build.sh (#561): $compile and $link are its flags, $scope the start of the labels whose actions count. The arguments that the
# toolchain and Buck2 add themselves are left out by their POSITION, each matched in full (the paths without `.` or `..`): a command must
# start with exactly the sequence of the cc or ld wrapper of toolchains/tools.bzl, and the compile argsfile must name exactly Buck2's four or five
# argsfiles in their order. Whatever else is there, in the target's argsfile, the toolchain's c_toolchain_args, or between the argsfile and
# the closing `-c FILE`, must be exactly those flags, in their order; a command of another shape is wrong as a whole.
def norm: sub("^buck-out/v2/art-anon/anonaquery_placeholder/"; "anon/") | sub("^buck-out/v2/art/"; "")
  | gsub("/[0-9a-f]{16}(-[0-9a-f]{16})?/"; "/") | gsub("/aquery_placeholder/"; "/");
def label_key($id): capture("target: `(?<cell>[a-z_]+)//(?<pkg>[^:]*):(?<name>[^ `]+)") | "\(.cell)/\(.pkg)/__\(.name)__/\($id)" | gsub("/+"; "/");
def unquote: if test("^\".*\"$") then .[1:-1] else . end;
def argv: .[1:-1] | split(", ");
def hash: "[0-9a-f]{16}";
def llvm: "buck-out/v2/art/toolchains/" + hash + "/__llvm__/tree";
def sysroot: "buck-out/v2/art/toolchains/" + hash + "/__sysroot__/tree";
def name: "[A-Za-z0-9_+-]+";
def tree: "(" + name + "/)*";
def compile_head: ["^" + llvm + "/bin/clang-[0-9]+$", "^--target=x86_64-unknown-linux-gnu$", "^-nostdinc$", "^-fdebug-compilation-dir=\\.$",
  "^-fcoverage-compilation-dir=\\.$", "^-resource-dir=" + llvm + "/lib/clang/[0-9]+$", "^-isystem$", "^" + llvm + "/lib/clang/[0-9]+/include$",
  "^-isystem$", "^" + sysroot + "/usr/include/x86_64-linux-gnu$", "^-isystem$", "^" + sysroot + "/usr/include$", "^-o$",
  "^buck-out/v2/art/root/" + hash + "/" + tree + "__" + name + "__/__objects__/" + tree + name + "\\.c\\.o$",
  "^@buck-out/v2/art/root/" + tree + "__" + name + "__/aquery_placeholder/\\.c\\.cxx_compile_argsfile$"];
def link_head: ["^" + llvm + "/bin/clang-[0-9]+$", "^--target=x86_64-unknown-linux-gnu$", "^-resource-dir=" + llvm + "/lib/clang/[0-9]+$",
  "^--sysroot=" + sysroot + "$", "^--gcc-install-dir=" + sysroot + "/usr/lib/gcc/x86_64-linux-gnu/[0-9]+$", "^-fuse-ld=lld$",
  "^--ld-path=" + llvm + "/bin/ld\\.lld$", "^-rtlib=libgcc$", "^-unwindlib=libgcc$",
  "^@buck-out/v2/art/root/" + hash + "/" + tree + "__" + name + "__/" + name + "\\.cxx_link_argsfile$"];
def starts($patterns): length >= ($patterns | length) and ([range(0; $patterns | length) as $i | .[$i] | test($patterns[$i])] | all);
def file($files): (.[1:] | norm) as $key | $files[$key] // error("an argsfile that no write action makes: " + $key);
def buck_args: ["c_toolchain_args", "compiler_type_args", ".c.deps_cxx_args", ".c.target_cxx_args", ".c.file_prefix_cxx_args"];
def buck_own($group; $files):
  if $group == "compiler_type_args" then . == ["-Xclang", "-fdebug-compilation-dir", "-Xclang", ".", "-fcolor-diagnostics"]
  elif $group == ".c.deps_cxx_args" then length % 2 == 0
    and (. as $args | [range(0; length; 2) as $i | $args[$i] == "-I" and ($args[$i + 1] | test("^buck-out/v2/art/root/" + tree + "__" + name + "__/aquery_placeholder/buck-headers$"))] | all)
  else length >= 1 and (map(test("^-ffile-prefix-map=buck-out/v2/art/root/" + tree + "__" + name + "__/aquery_placeholder/buck-headers=" + tree + name + "$")) | all) end;
def compile_left($files):
  if (starts(compile_head) | not) or length < 17 or .[-2] != "-c" or (.[-1] | test("^" + tree + name + "\\.c$") | not) then null
  else (.[14] | file($files)) as $argsfile
    | ($argsfile | length) as $count
    | if ($count != 4 and $count != 5) or ([range(0; $count) as $i | $argsfile[$i] | startswith("@") and (.[1:] | norm | endswith("/" + buck_args[$i]))] | all | not) then null
      else [range(0; $count) as $i | {group: buck_args[$i], args: ($argsfile[$i] | file($files))}] as $groups
      | if ([$groups[] | select(.group == "compiler_type_args" or .group == ".c.deps_cxx_args" or .group == ".c.file_prefix_cxx_args")
            | .group as $group | .args | buck_own($group; $files)] | all | not) then null
        else ($groups[0].args + $groups[3].args) + .[15:-2] end end end;
def object: test("^buck-out/v2/art/root/" + hash + "/" + tree + "__" + name + "__/(__objects__/" + tree + name + "\\.c\\.o|lib" + name + "\\.a)$");
def link_left($files):
  if (starts(link_head) | not) or length != (link_head | length) then null
  else (.[-1] | file($files)) as $args
    | if ($args | length) < 3 or $args[0] != "-o" or ($args[1] | test("^buck-out/v2/art/root/" + hash + "/" + tree + "__" + name + "__/" + name + "$") | not) then null
      else ($args[2:] | (map(object) | index(true)) // length) as $first | $args[2:] | .[:$first] + (.[$first:] | map(select(object | not))) end end;
([to_entries[] | select(.value.kind == "write") | {key: (.value.identifier as $id | .key | label_key($id)), value: (.value.contents | split("\n") | map(select(. != "") | unquote))}]
  | group_by(.key) | map(if (map(.value) | unique | length) > 1 then error("one argsfile, two contents: " + .[0].key) else .[0] end) | from_entries) as $files
| [to_entries[] | select(.value.kind == "run" and (.value.category == "c_compile" or .value.category == "cxx_link_executable"))
    | select(.key | test("target: `" + $scope))
    | (.value.cmd | argv) as $argv
    | {action: (.key | capture("target: `(?<l>[^ ]+)").l), category: .value.category, file: ($argv | last),
       left: (if .value.category == "c_compile" then $argv | compile_left($files) else $argv | link_left($files) end)}]
| {compiles: map(select(.category == "c_compile")) | length, links: map(select(.category == "cxx_link_executable")) | length,
   wrong: map(select(.left != (if .category == "c_compile" then $compile else $link end)))}
