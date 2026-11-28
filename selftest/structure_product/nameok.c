/* Names that are not reserved: underscore-lowercase locals and members, a static helper, external names that
   differ in more than case. No finding. */

struct name_pair {
    int _first;
    int second;
};

enum name_kind { NAME_KIND_A, NAME_KIND_B };

static int name_twice(int _v)
{
    int _w = _v * 2;
    return _w;
}

int name_count_tags(const struct name_pair *p);
int name_sum_tags(const struct name_pair *p);

int name_count_tags(const struct name_pair *p)
{
    return name_twice(p->_first) + (int)NAME_KIND_A;
}

int name_sum_tags(const struct name_pair *p)
{
    return name_twice(p->second) + (int)NAME_KIND_B;
}
