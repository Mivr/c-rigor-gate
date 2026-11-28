/* A file-scope name the C library reserves (underscore and a capital): one reserved-identifier finding. */

static const int _Count = 3;

int name_bump(int v);

int name_bump(int v)
{
    return v + _Count;
}
