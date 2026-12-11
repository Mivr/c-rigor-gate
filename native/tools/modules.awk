# native/tools/modules.awk: the questions of native/tools/modules about native/modules (the first file). The second file has the
# arguments, one per line; `query` and `direct` come from -v. With query=check, the second file has instead a line "file PATH" per
# file under native/ that git knows, each C file's followed by "include NAME" for each of its #include "NAME" lines, a line
# "case PATH" per recorded-case file, and "buck PATH LABEL" for each label of a deps list.
function fail_file(message) {
  print "native/modules: " message > "/dev/stderr"
  failed_file = 1
  exit 2
}
function covers(prefix, path) {
  return path == prefix || (prefix ~ /\/$/ && index(path, prefix) == 1)
}
function owner(path,   index_of, best, name) {
  for (index_of = 1; index_of <= owns; index_of++) {
    if (covers(own_path[index_of], path)) {
      return own_module[index_of]
    }
  }
  best = "-"
  for (name in kind) {
    if (index(path, name "/") == 1 && length(name) > length(best)) {
      best = name
    }
  }
  if (best != "-") {
    return best
  }
  if (index(path, "native/") == 1) {
    return "all"
  }
  for (index_of = 1; index_of <= inerts; index_of++) {
    if (path ~ inert[index_of]) {
      return "-"
    }
  }
  return "all"
}
function is_whole(path,   index_of) {
  for (index_of = 1; index_of <= wholes; index_of++) {
    if (covers(whole[index_of], path)) {
      return 1
    }
  }
  return 0
}
function reach(edges,   queue, head, tail, name, count, parts, step) {
  head = 0
  tail = 0
  for (name in start) {
    queue[tail++] = name
    seen[name] = 1
  }
  while (head < tail) {
    name = queue[head++]
    if (direct && !(name in start)) {
      continue
    }
    count = split(edges[name], parts, " ")
    for (step = 1; step <= count; step++) {
      if (!(parts[step] in seen)) {
        seen[parts[step]] = 1
        queue[tail++] = parts[step]
      }
    }
  }
}
function print_seen(   step) {
  for (step = 1; step <= modules; step++) {
    if (order[step] in seen) {
      print order[step]
    }
  }
}
function read_line() {
  if ($1 == "module") {
    if ($2 in kind) {
      fail_file("module " $2 " twice")
    }
    current = $2
    kind[current] = "-"
    order[++modules] = current
  } else if ($1 == "whole") {
    whole[++wholes] = $2
  } else if ($1 == "fixture") {
    fixture[++fixtures] = $2
  } else if ($1 == "inert") {
    inert[++inerts] = $2
  } else if (current == "") {
    fail_file($1 " before the first module")
  } else if ($1 == "kind") {
    kind[current] = $2
  } else if ($1 == "dep") {
    needs[current] = needs[current] " " $2
    needed[$2] = needed[$2] " " current
    edge[current, $2] = 1
  } else if ($1 == "uses") {
    uses[current] = uses[current] " " $2
    used_by[$2] = used_by[$2] " " current
  } else if ($1 == "test") {
    tests[current] = tests[current] " " $2
  } else if ($1 == "own") {
    own_path[++owns] = $2
    own_module[owns] = current
  } else {
    fail_file("unknown key " $1)
  }
}
function start_with_modules(   step) {
  for (step = 1; step <= argument_count; step++) {
    if (!(argument[step] in kind)) {
      print "modules: no module " argument[step] > "/dev/stderr"
      exit 2
    }
    start[argument[step]] = 1
  }
}
function add_users_of_programs(   step, count, parts, part) {
  for (step = 1; step <= modules; step++) {
    if (order[step] in seen) {
      count = split(used_by[order[step]], parts, " ")
      for (part = 1; part <= count; part++) {
        running[parts[part]] = 1
      }
    }
  }
  for (part in running) {
    seen[part] = 1
  }
}
function answer_affected(   step, found) {
  for (step = 1; step <= argument_count; step++) {
    found = owner(argument[step])
    if (found == "all" || kind[found] == "tests") {
      print "all"
      return
    }
    if (found != "-") {
      start[found] = 1
    }
  }
  reach(needed)
  add_users_of_programs()
  print_seen()
}
function answer_scope(   step, found, bad) {
  if (argument[1] == "all") {
    return 0
  }
  if (!(argument[1] in kind)) {
    print "modules: no module " argument[1] > "/dev/stderr"
    return 2
  }
  bad = 0
  for (step = 2; step <= argument_count; step++) {
    found = owner(argument[step])
    if (found != argument[1] && found != "-") {
      print argument[step] "\t" found
      bad = 1
    }
  }
  return bad
}
function answer_tests(   step, name, count, parts, part) {
  if (argument_count == 1 && argument[1] == "all") {
    for (step = 1; step <= modules; step++) {
      start[order[step]] = 1
    }
  } else {
    start_with_modules()
  }
  for (step = 1; step <= modules; step++) {
    name = order[step]
    if (!(name in start)) {
      continue
    }
    count = split(tests[name], parts, " ")
    for (part = 1; part <= count; part++) {
      if (!(parts[part] in printed)) {
        printed[parts[part]] = 1
        print parts[part]
      }
    }
  }
}
FNR == NR {
  if ($0 !~ /^[ \t]*(#|$)/) {
    read_line()
  }
  next
}
query == "check" {
  check_line()
  next
}
{
  argument[++argument_count] = $0
}
END {
  if (failed_file) {
    exit 2
  }
  if (query == "check") {
    exit check_all()
  }
  if (query == "owner") {
    for (step = 1; step <= argument_count; step++) {
      print argument[step] "\t" owner(argument[step])
    }
  } else if (query == "affected") {
    answer_affected()
  } else if (query == "scope") {
    exit answer_scope()
  } else if (query == "tests") {
    answer_tests()
  } else if (query == "deps" || query == "users") {
    start_with_modules()
    if (query == "deps") {
      reach(needs)
    } else {
      reach(needed)
    }
    print_seen()
  }
}
function check_line() {
  if ($1 == "file") {
    file_path[++files] = $2
    current_file = $2
  } else if ($1 == "include") {
    included[current_file] = included[current_file] " " $2
  } else if ($1 == "case") {
    case_file[++case_files] = $2
  } else if ($1 == "buck") {
    buck_label[++labels] = $2 " " $3
  }
}
function problem(text) {
  print "modules check: " text
  problems++
}
function check_graph(   step, name, count, parts, part, left, changed) {
  for (step = 1; step <= modules; step++) {
    name = order[step]
    if (kind[name] !~ /^(library|judge|program|tests)$/) {
      problem(name ": kind is " kind[name] ", not library, judge, program or tests")
    }
    count = split(needs[name], parts, " ")
    for (part = 1; part <= count; part++) {
      if (!(parts[part] in kind) || parts[part] == name) {
        problem(name ": dep " parts[part] " is no other module")
      }
    }
    count = split(uses[name], parts, " ")
    for (part = 1; part <= count; part++) {
      if (!(parts[part] in kind) || parts[part] == name) {
        problem(name ": uses " parts[part] ", which is no other module")
      }
    }
  }
  left = modules
  do {
    changed = 0
    for (step = 1; step <= modules; step++) {
      name = order[step]
      if (name in done) {
        continue
      }
      count = split(needs[name], parts, " ")
      for (part = 1; part <= count && (parts[part] in done || !(parts[part] in kind)); part++) {
      }
      if (part > count) {
        done[name] = 1
        changed = 1
        left--
      }
    }
  } while (changed)
  for (step = 1; step <= modules && left > 0; step++) {
    if (!(order[step] in done)) {
      problem(order[step] ": in a cycle of deps, or behind one")
    }
  }
}
function is_fixture(path,   step) {
  for (step = 1; step <= fixtures; step++) {
    if (covers(fixture[step], path)) {
      return 1
    }
  }
  return 0
}
function check_files(   step, path, found, base) {
  for (step = 1; step <= files; step++) {
    path = file_path[step]
    if (is_fixture(path)) {
      continue
    }
    found = owner(path)
    if (!(found in kind)) {
      if (!is_whole(path)) {
        problem(path ": belongs to no module and is no whole path")
      }
      continue
    }
    module_of[path] = found
    if (path ~ /\.h$/) {
      base = path
      sub(/.*\//, "", base)
      if (base in header) {
        problem(path ": a second header named " base " (" header[base] ")")
      }
      header[base] = path
    }
  }
}
function check_includes(path,   queue, head, tail, name, count, parts, part, target, owner_module) {
  owner_module = module_of[path]
  delete visited
  head = 0
  tail = 0
  count = split(included[path], parts, " ")
  for (part = 1; part <= count; part++) {
    queue[tail++] = parts[part]
  }
  while (head < tail) {
    name = queue[head++]
    if (name in visited || !(name in header)) {
      continue
    }
    visited[name] = 1
    target = module_of[header[name]]
    if (target != owner_module && !((owner_module, target) in edge)) {
      problem(path ": includes " header[name] " of " target ", which is no dep of " owner_module)
    }
    count = split(included[header[name]], parts, " ")
    for (part = 1; part <= count; part++) {
      queue[tail++] = parts[part]
    }
  }
}
function check_buck(   step, parts, target, name, count, deps, part) {
  for (step = 1; step <= labels; step++) {
    split(buck_label[step], parts, " ")
    if (kind[parts[1]] == "tests") {
      continue
    }
    target = owner(parts[2] "/BUCK")
    if (target in kind && target != parts[1]) {
      in_buck[parts[1], target] = 1
      if (!((parts[1], target) in edge)) {
        problem(parts[1] "/BUCK: depends on " target ", which is no dep in native/modules")
      }
    }
  }
  for (step = 1; step <= modules; step++) {
    name = order[step]
    if (kind[name] == "tests") {
      continue
    }
    count = split(needs[name], deps, " ")
    for (part = 1; part <= count; part++) {
      if (!((name, deps[part]) in in_buck)) {
        problem(name ": dep " deps[part] " is not in the deps of " name "/BUCK")
      }
    }
  }
}
function check_cases(   step, path, name, found) {
  for (step = 1; step <= case_files; step++) {
    path = case_file[step]
    found = owner(path)
    name = substr(path, length("native/tests/cases/") + 1)
    sub(/\.cases$/, "", name)
    if (!(found in kind) || (index(tests[found] " ", " cases:" name " ") == 0 && index(tests[found] " ", " cases:" substr(name, 1, index(name, "/")) "* ") == 0)) {
      problem(path ": no test of its owner " found " runs it")
    }
  }
}
function check_all(   step) {
  check_graph()
  check_files()
  check_cases()
  for (step = 1; step <= files; step++) {
    if (file_path[step] in module_of && index(file_path[step], module_of[file_path[step]] "/") == 1) {
      check_includes(file_path[step])
    }
  }
  check_buck()
  return problems > 0
}
