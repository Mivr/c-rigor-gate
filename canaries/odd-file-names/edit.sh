set -eu
# Two product files whose names Starlark and Buck2 cannot hold as written: a character outside the BMP and a
# backslash. The path rules allow both, so both engines grade them; the graph engine never puts a product file name
# in a BUCK file or a path Buck2 handles (#419).
printf 'notes\n' > 'core/notes-ü-😀.txt'
printf 'notes\n' > 'core/back\slash.txt'
[ -f 'core/back\slash.txt' ]
