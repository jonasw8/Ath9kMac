#include <cassert>
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287OperationalStages.hpp"
namespace S = Ath9k::AR9287OperationalStages;
int main() {
    S::Evidence e;
    assert(S::next(e) == S::Step::PCIAndEEPROM);
    e.ar9287 = e.eepromValidated = e.pciMemoryEnabled =
        e.busMasterDisabled = e.txMuted = true;
    assert(S::next(e) == S::Step::RTC);
    e.rtcVerified = true;
    assert(S::next(e) == S::Step::MACReset);
    e.macResetVerified = true;
    assert(S::next(e) == S::Step::PLL);
    e.pllVerified = true;
    assert(S::stage1Complete(e));
    assert(!S::stage2Complete(e));
    assert(S::next(e) == S::Step::INI);
    e.iniProgrammed = true;
    e.channelConfigured = true;
    e.boardDigitalApplied = true;
    assert(S::next(e) == S::Step::BoardAnalog);
    e.boardAnalogApplied = true; e.olcApplied = true;
    assert(S::next(e) == S::Step::TXPowerSafety);
    e.txPowerSafetyApplied = true;
    assert(S::stage2Complete(e));
    assert(S::next(e) == S::Step::PHY);
    e.phyActive = true; e.agcComplete = true;
    assert(S::next(e) == S::Step::PA);
    e.paComplete = e.noiseFloorComplete = e.iqComplete = true;
    assert(S::stage3Complete(e) && S::next(e) == S::Step::Complete);
    e.recoveryUncertain = true;
    assert(!S::stage1Complete(e) && S::next(e) == S::Step::PCIAndEEPROM);
    return 0;
}
