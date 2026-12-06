#!/usr/bin/env bash
# tools/debt_targets.sh TREE OUT PACKAGE...: for tools/debt.sh, in TREE, the targets of the BUCK files below each PACKAGE, one line each:
# LABEL<TAB>KIND<TAB>SOURCES<TAB>DEPS (comma lists, paths from the product root). It writes the header of each c_embed into OUT/gen with the
# gate's bin2c, as rules/embed.bzl does, and so for each c_embed of a package that the targets depend on, transitively, which is not
# measured. In a measured package, a macro other than c_library, c_binary, c_test, c_fuzz and c_embed, a glob with `**` or a source that is
# not there stops it (exit 2).
# shellcheck disable=SC2154 # work, tree, out, cell, programs, resources and sysroot come from tools/debt.sh
set -euo pipefail
export LC_ALL=C
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
tree=$1 out=$2
shift 2
cd "$tree"
stop() { echo "debt_targets.sh: $1" >&2; exit 2; }
field() { local line=$1 key=$2 part; IFS=$'\t' read -ra parts <<< "$line"; for part in "${parts[@]:2}"; do [ "${part%%=*}" != "$key" ] || { echo "${part#*=}"; return; }; done; }
files_of() { # files_of PACKAGE LIST: the files of a comma list, each glob expanded in the package, as paths from the root
  local package=$1 item found
  local -a items
  IFS=, read -ra items <<< "$2"
  for item in "${items[@]}"; do
    case $item in
      glob:*'**'*) stop "$package: a glob with ** is not read: ${item#glob:}" ;;
      glob:*) while IFS= read -r found; do echo "$found"; done < <(compgen -G "$package/${item#glob:}" | sort || true) ;;
      *) [ -f "$package/$item" ] || stop "$package: no file $item"; echo "$package/$item" ;;
    esac
  done
}
label_of() { # label_of PACKAGE DEP: the dep as a full label
  case $2 in
    :*) echo "//$1$2" ;;
    //*:*) echo "$2" ;;
    //*) echo "$2:${2##*/}" ;;
    *) echo "$2" ;;
  esac
}
embed() { # embed PACKAGE LINE: the header and source of one c_embed
  local package=$1 line=$2 name symbol size nul
  name=$(field "$line" name) symbol=$(field "$line" symbol) size=$(field "$line" max_bytes) nul=$(field "$line" nul)
  mkdir -p "$out/gen/$package"
  local -a words=(--symbol "$symbol" --max-bytes "${size:-1048576}" --header "$package/$name.h" --src "$package/$(field "$line" src)"
    --out-h "$out/gen/$package/$name.h" --out-c "$out/gen/$package/$name.c")
  if [ "$nul" = True ]; then words+=(--nul); fi
  "$programs/bin2c" "${words[@]}" || stop "$package: bin2c refused $name"
}
pending=()
declare -A read_packages=()
deps_of() { # deps_of PACKAGE LINE: the deps and exported deps of a target, as full labels, each once
  local dep
  for dep in $(tr , ' ' <<< "$(field "$2" deps),$(field "$2" exported_deps)"); do label_of "$1" "$dep"; done | awk '!seen[$0]++' | paste -sd, -
}
target() { # target PACKAGE LINE: the line of one measured target; its deps wait in `pending` for their c_embed headers
  local package=$1 line=$2 kind name sources deps
  local -a more
  kind=${line%%$'\t'*} name=$(field "$line" name)
  case $kind in
    c_embed) embed "$package" "$line"; return ;;
    c_library | c_binary | c_test | c_fuzz) ;;
    *) stop "$package: the macro $kind is not read" ;;
  esac
  sources=$(files_of "$package" "$(field "$line" srcs)" | grep '\.c$' | paste -sd, -) || true
  deps=$(deps_of "$package" "$line")
  IFS=, read -ra more <<< "$deps"
  pending+=("${more[@]}")
  printf '//%s:%s\t%s\t%s\t%s\n' "$package" "$name" "$kind" "$sources" "$deps"
}
needed() { # needed PACKAGE LINE: a target of a package that is not measured: its c_embed header, and its deps wait in `pending`
  local kind=${2%%$'\t'*}
  local -a more
  case $kind in
    c_embed) embed "$1" "$2" ;;
    c_library | c_binary | c_test | c_fuzz) IFS=, read -ra more <<< "$(deps_of "$1" "$2")"; pending+=("${more[@]}") ;;
  esac
}
read_package() { # read_package DIRECTORY FUNCTION: FUNCTION for each target of DIRECTORY/BUCK
  local lines line
  read_packages[$1]=1
  lines=$(awk -v package="$1" -f "$here/debt_buck.awk" "$1/BUCK") || exit 2
  while IFS= read -r line; do [ -z "$line" ] || "$2" "$1" "$line"; done <<< "$lines"
}
for package in "$@"; do
  [ -d "$package" ] || stop "no package $package"
  while IFS= read -r build; do read_package "${build%/BUCK}" target; done < <(find -L "$package" -name BUCK -type f -not -path '*/buck-out/*' | sort)
done
while [ ${#pending[@]} -gt 0 ]; do
  label=${pending[-1]}
  unset 'pending[-1]'
  directory=${label#//} directory=${directory%%:*}
  if [[ $label = //* ]] && [ -z "${read_packages[$directory]:-}" ] && [ -f "$directory/BUCK" ]; then read_package "$directory" needed > /dev/null; fi
done
