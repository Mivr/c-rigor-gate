#ifndef RIGOR_VERDICT_COPY_H
#define RIGOR_VERDICT_COPY_H

#include "pyaccess.h"

struct copied_file {
    const char *source;
    const char *destination;
};

bool verdict_copy_file(struct pyaccess access, struct copied_file file, struct json_value **digest);
bool verdict_copy_approvals(struct pyaccess access, struct copied_file directory, struct json_value **digest);
bool verdict_copy_salt(struct pyaccess access, const char *hidden, struct copied_file file, struct json_value **digest);

#endif
