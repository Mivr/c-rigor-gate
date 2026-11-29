#include <stdint.h>
/* Ports and adapters (annas-c): two ops tables of different types. The member of one table calls through the
   other table's type; no function of one type can be reached by a call of the other, so there is no cycle. */
typedef int (*read_fn)(int);
typedef long (*write_fn)(long, long);
struct fs_ops {
    read_fn read;
};

int32_t fs_read(const struct fs_ops *ops, int32_t v)
{
    return ops->read(v);
}

int64_t sys_write(write_fn fn, int64_t a, int64_t b)
{
    return fn(a, b);
}

static long posix_write(long a, long b)
{
    return a + b;
}

static int lazy_read(int v)
{
    return sys_write(posix_write, v, 1) > 0 ? 1 : 0;
}

const struct fs_ops lazy_ops = { lazy_read };
