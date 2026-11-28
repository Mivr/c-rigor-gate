/* An assignment inside an if condition. One side-effect-in-condition finding. */

static int next_value(const int *p)
{
    return *p;
}

int first_positive(const int *p)
{
    int n = 0;
    if ((n = next_value(p)) > 0) {
        return n;
    }
    return 0;
}
