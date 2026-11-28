/* What the rule allows: one side effect per full expression, outside conditions and arguments. No finding. */

static int next_value(const int *p)
{
    return *p;
}

int sum_ok(const int *p, int count)
{
    int total = 0;
    int n = next_value(p);
    if (n > 0) {
        n++;
    }
    for (int i = 0; i < count; i++) {
        total += p[i];
    }
    int a = n, b = total;
    a += b;
    return a;
}
