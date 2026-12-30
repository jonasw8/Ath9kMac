#include "../Ath9kMac/Hardware/Families/AR9002/AR9287BoardValues.hpp"
#include <assert.h>
#include <stdint.h>

namespace BV = Ath9k::AR9287BoardValues;
int main() {
    Ath9k::AR9287Calibration::Decoded b;
    BV::Plan p;
    assert(BV::prepare(b, p) == BV::Result::InvalidInput);
    assert(p.count == 0 && !p.mmioAuthorized);
    b.pierCount=3; b.ctlCount=12; b.cckCount=3; b.ofdmCount=3; b.ht20Count=3;
    b.antennaControlCommon = 0x12345678;
    b.antennaControl[0] = 0x11112222;
    b.antennaControl[1] = 0x33334444;
    b.iqCalI[0] = -1; b.iqCalQ[0] = -2;
    b.bswMargin[0] = 17; b.bswAtten[0] = 21;
    b.txRxAtten[0] = 11; b.rxTxMargin[0] = 12;
    b.switchSettling = 30; b.adcDesiredSize = -9;
    b.txEndToXpaOff = 13; b.txFrameToXpaOn = 15;
    b.txEndToRxOn = 16; b.thresh62 = 17;
    b.txFrameToDataStart = 18; b.txFrameToPaOn = 19;
    assert(BV::prepare(b, p) == BV::Result::OK);
    assert(p.count == 16);
    assert(!p.mmioAuthorized && p.analogRF2G3Pending && p.analogTOP2Pending);
    assert(p.entries[0].offset == 0x9964 && p.entries[0].field == 0x12345678);
    assert(p.entries[1].offset == 0x9960 && p.entries[1].field == 0x11112222);
    assert(p.entries[2].offset == 0x9920 && p.entries[2].field == (0x7e0U | 0x1eU));
    assert(p.entries[3].offset == 0xa20c);
    assert(p.entries[3].field == ((17U << 12) | 21U));
    assert(p.entries[4].offset == 0x9848);
    assert(p.entries[4].field == ((12U << 14) | (11U << 7)));
    assert(p.entries[5].offset == 0xa960);
    assert(p.entries[14].offset == 0x99b8 && p.entries[14].field == 17U);
    assert(p.entries[15].offset == 0x9824 && p.entries[15].field == ((19U<<8)|18U));
    assert(BV::apply(0xdeadbeefU, p.entries[3]) ==
           ((0xdeadbeefU & ~p.entries[3].mask) | p.entries[3].field));
    b.switchSettling = 255;
    assert(BV::prepare(b, p) == BV::Result::InvalidModalField && p.count == 0);
    return 0;
}
