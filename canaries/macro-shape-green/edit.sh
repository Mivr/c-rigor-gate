set -eu
printf '\n#define BUF_LEN 64u\n#define MIN(a, b) ((a) < (b) ? (a) : (b))\n' >> util/util.c
