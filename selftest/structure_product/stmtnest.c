#include <stdint.h>
int32_t stmtnest(int32_t v)
{
    return ({
        int a = v;
        ({
            int b = a;
            ({
                int c = b;
                ({
                    int d = c;
                    ({
                        int e = d;
                        e;
                    });
                });
            });
        });
    });
}
