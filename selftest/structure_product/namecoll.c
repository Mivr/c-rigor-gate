/* Two external functions that differ only in case: two identifier-collision findings. */

int pick_tag(int v);
int Pick_tag(int v);

int pick_tag(int v)
{
    return v + 1;
}

int Pick_tag(int v)
{
    return v + 2;
}
