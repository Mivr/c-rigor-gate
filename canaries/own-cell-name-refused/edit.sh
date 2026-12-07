set -eu
# #418: the product's own .buckconfig gives its root cell the name of a cell of the grade
printf '[cells]\n  gate = .\n' > .buckconfig
