#include "../Ath9kMac/Hardware/Families/AR9002/AR9287LinuxRegisters.hpp"
#include <cassert>
namespace R = Ath9k::AR9287LinuxRegisters;
static_assert(Ath9k::AR9287LinuxRegisters::kPHYMode == 0xa200U,
              "AR9287 RF mode register");
static_assert(Ath9k::AR9287LinuxRegisters::ar9287RFMode2GHz() == 0x4U,
              "Do not select external RF2GHz mode on AR9287");
int main() {
    assert(R::plan(0,0,0,false,true).count == 0);
    assert(R::plan(0,0,0,true,false).count == 0);
    auto p = R::plan(0x10U,0x03100040U,R::kDACFIFO,true,true);
    assert(p.count == 6 && !p.readyForMMIO);
    assert(p.entries[0].offset == 0x8048U && p.entries[0].value == 0x02000030U);
    assert(p.entries[1].offset == 0x8344U && p.entries[1].value == 0x01000080U);
    assert(p.entries[2].offset == 0x9804U && p.entries[2].value == 0x00000bc0U);
    assert(p.entries[3].offset == R::k2040Mode && p.entries[3].value == 0);
    assert(p.entries[4].value == (25U << 16));
    assert(p.entries[5].value == (15U << 16));
    assert(!p.rfPowerCalibrated && !p.mac2040Applied);
}
