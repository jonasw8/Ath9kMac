#include "../Ath9kMac/Hardware/Families/AR9002/AR9287OLCPlan.hpp"
#include <assert.h>
namespace O = Ath9k::AR9287OLCPlan;
int main() {
    O::Plan p;
    assert(!O::prepare(false,true,p));
    assert(!O::prepare(true,false,p));
    assert(!p.digitalDCRemovalRequired && !p.mmioAuthorized);
    assert(O::prepare(true,true,p));
    assert(p.digitalDCRemovalRequired && p.analogShiftRequired);
    assert(p.digitalOffset == 0xa27c && p.digitalSetBits == 0x80000000U);
    assert(p.analogOffset == 0x7898 && p.analogMask == 0xc000U);
    assert(p.analogValue == 0x8000 && p.delayUs == 100);
    assert(!p.calibrationFinished && !p.mmioAuthorized);
    return 0;
}
