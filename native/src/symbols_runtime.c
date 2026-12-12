#include "symbols_runtime.h"

static const char *const runtime_helpers[] = {
    "__absvdi2", "__absvsi2", "__absvti2", "__adddf3", "__addsf3", "__addtf3", "__addvdi3", "__addvsi3", "__addvti3",
    "__ashldi3", "__ashlti3", "__ashrdi3", "__ashrti3", "__bswapdi2", "__bswapsi2", "__clzdi2", "__clzsi2", "__clzti2",
    "__cmpdf2", "__cmpdi2", "__cmpsf2", "__cmptf2", "__cmpti2", "__ctzdi2", "__ctzsi2", "__ctzti2", "__divdc3",
    "__divdf3", "__divdi3", "__divmoddi4", "__divmodsi4", "__divmodti4", "__divsc3", "__divsf3", "__divsi3", "__divtc3",
    "__divtf3", "__divti3", "__divxc3", "__eqdf2", "__eqsf2", "__eqtf2", "__extendbfsf2", "__extenddftf2",
    "__extendhfsf2", "__extendhftf2", "__extendsfdf2", "__extendsftf2", "__extendxftf2", "__ffsdi2", "__ffssi2",
    "__ffsti2", "__fixdfdi", "__fixdfsi", "__fixdfti", "__fixsfdi", "__fixsfsi", "__fixsfti", "__fixtfdi", "__fixtfsi",
    "__fixtfti", "__fixunsdfdi", "__fixunsdfsi", "__fixunsdfti", "__fixunssfdi", "__fixunssfsi", "__fixunssfti",
    "__fixunstfdi", "__fixunstfsi", "__fixunstfti", "__fixunsxfdi", "__fixunsxfsi", "__fixunsxfti", "__fixxfdi",
    "__fixxfti", "__floatdidf", "__floatdisf", "__floatditf", "__floatdixf", "__floatsidf", "__floatsisf",
    "__floatsitf", "__floattidf", "__floattisf", "__floattitf", "__floattixf", "__floatundidf", "__floatundisf",
    "__floatunditf", "__floatundixf", "__floatunsidf", "__floatunsisf", "__floatunsitf", "__floatuntidf",
    "__floatuntisf", "__floatuntitf", "__floatuntixf", "__gedf2", "__gesf2", "__getf2", "__gnu_f2h_ieee",
    "__gnu_h2f_ieee", "__gtdf2", "__gtsf2", "__gttf2", "__ledf2", "__lesf2", "__letf2", "__lshrdi3", "__lshrti3",
    "__ltdf2", "__ltsf2", "__lttf2", "__moddi3", "__modsi3", "__modti3", "__muldc3", "__muldf3", "__muldi3",
    "__mulodi4", "__mulosi4", "__muloti4", "__mulsc3", "__mulsf3", "__multc3", "__multf3", "__multi3", "__mulvdi3",
    "__mulvsi3", "__mulvti3", "__mulxc3", "__nedf2", "__negdf2", "__negdi2", "__negsf2", "__negti2", "__negvdi2",
    "__negvsi2", "__negvti2", "__nesf2", "__netf2", "__paritydi2", "__paritysi2", "__parityti2", "__popcountdi2",
    "__popcountsi2", "__popcountti2", "__powidf2", "__powisf2", "__powitf2", "__powixf2", "__subdf3", "__subsf3",
    "__subtf3", "__subvdi3", "__subvsi3", "__subvti3", "__truncdfbf2", "__truncdfhf2", "__truncdfsf2", "__truncsfbf2",
    "__truncsfhf2", "__trunctfdf2", "__trunctfhf2", "__trunctfsf2", "__trunctfxf2", "__ucmpdi2", "__ucmpti2",
    "__udivdi3", "__udivmoddi4", "__udivmodsi4", "__udivmodti4", "__udivsi3", "__udivti3", "__umoddi3", "__umodsi3",
    "__umodti3", "__unorddf2", "__unordsf2", "__unordtf2",
};

bool symbols_runtime_helper(struct text symbol)
{
    bool found = false;
    for (size_t index = 0; index < sizeof runtime_helpers / sizeof runtime_helpers[0]; index++) {
        found = found || text_is(symbol, runtime_helpers[index]);
    }
    return found;
}
