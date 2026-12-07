set -eu
printf '\n/* #if __has_include("../core/core.h") */\n#if __has_include("core.h")\n#endif\n' >> core/core.c
