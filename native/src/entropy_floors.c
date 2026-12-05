#include "entropy.h"

static const double hex_floors[] = {
    0x1.0ac6883781925p+1,
    0x1.14632eaa6fb13p+1,
    0x1.1bf41fc5172dfp+1,
    0x1.2394579577fb3p+1,
    0x1.2a96aae2a97dep+1,
    0x1.30fbc34124a72p+1,
    0x1.3719373d481c7p+1,
    0x1.3cbfda17d94cdp+1,
    0x1.42975cb5ae931p+1,
    0x1.482cc5ad9a42fp+1,
    0x1.4cbf13e6500a3p+1,
    0x1.515da5dc11d4ep+1,
    0x1.55fc6c33736aep+1,
    0x1.5a2a4ceb5cd5ep+1,
    0x1.5e1db38fdce6dp+1,
    0x1.61da6ef6156a0p+1,
    0x1.659dcb8493c30p+1,
    0x1.6943091177875p+1,
    0x1.6caa4b9951243p+1,
    0x1.6fe3ed007add1p+1,
    0x1.730576f516b94p+1,
    0x1.760b6adc406fap+1,
    0x1.78d20fce6a308p+1,
    0x1.7b9d87620250dp+1,
    0x1.7e39f8dd96c9bp+1,
};

static const double base62_floors[] = {
    0x1.7ba47d4d41baep+1,
    0x1.8553fcf40c628p+1,
    0x1.8f1d2fcd9dbb3p+1,
    0x1.97dbb940336eap+1,
    0x1.a03562702d7f2p+1,
    0x1.a8a0c0ebab42cp+1,
    0x1.b04564b684dbep+1,
    0x1.b68e095e7f3f6p+1,
    0x1.bda7159af6450p+1,
};

double entropy_floor(size_t length, bool hex)
{
    size_t first = 20;
    size_t fixed = hex ? 45 : 29;
    if (length >= fixed || length < first) {
        return hex ? 0x1.8000000000000p+1 : 0x1.c000000000000p+1;
    }
    return hex ? hex_floors[length - first] : base62_floors[length - first];
}
