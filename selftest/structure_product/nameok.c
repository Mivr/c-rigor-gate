#include <stdint.h>
/* Names that are not reserved: underscore-lowercase locals and members, a static helper, external names that
   differ in more than case. No finding. */
struct name_pair {
    int32_t _first;
    int32_t second;
};

enum name_kind { NAME_KIND_A, NAME_KIND_B };

static int name_twice(int _v)
{
    int _w = _v * 2;
    return _w;
}

int32_t name_count_tags(const struct name_pair *p);
int32_t name_sum_tags(const struct name_pair *p);

int32_t name_count_tags(const struct name_pair *p)
{
    return name_twice(p->_first) + (int)NAME_KIND_A;
}

int32_t name_sum_tags(const struct name_pair *p)
{
    return name_twice(p->second) + (int)NAME_KIND_B;
}
