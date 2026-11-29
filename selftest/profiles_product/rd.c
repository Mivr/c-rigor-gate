#include <unistd.h>
#include "rd.h"
int32_t rd_byte(int32_t fd) {
    unsigned char b = 0;
    return read(fd, &b, 1) == 1 ? (int)b : -1;
}
