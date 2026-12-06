# tools/debt_batches.awk -v limit=N -v prefix=P LABELS: for tools/debt_judge.sh, the sorted labels in files P.0000, P.0001, ...: a new file at
# each directory of the second level (lib/fmt) and before a package that would take a file past N labels; a package is never split.
function package_of(label) { sub(/^\/\//, "", label); sub(/:.*/, "", label); return label }
function area_of(package, parts) { split(package, parts, "/"); return parts[1] "/" parts[2] }
{ labels[NR] = $0; size[package_of($0)]++ }
END {
  number = -1
  for (i = 1; i <= NR; i++) {
    package = package_of(labels[i]); area = area_of(package)
    if (package != last_package) {
      if (area != last_area || count + size[package] > limit) { number++; count = 0 }
      last_package = package; last_area = area
    }
    count++
    printf "%s\n", labels[i] > sprintf("%s.%04d", prefix, number)
  }
}
