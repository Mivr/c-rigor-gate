#include <stdint.h>
int32_t gotos(int32_t v)
{
    goto l1;
l1: goto l2;
l2: goto l3;
l3: goto l4;
l4: goto l5;
l5: goto l6;
l6: goto l7;
l7: goto l8;
l8: goto l9;
l9: goto l10;
l10: goto l11;
l11: goto l12;
l12: goto l13;
l13: goto l14;
l14: goto l15;
l15: goto l16;
l16: return v;
}
