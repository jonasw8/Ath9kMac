#include "../Ath9kMac/Hardware/Families/AR9002/AR9287LinuxParity.hpp"
#include <cassert>
#include <cstring>
namespace L = Ath9k::AR9287LinuxParity;
int main() {
    assert(L::kStepCount == 17 && L::implementedStages() == 5);
    assert(L::kSequence[4].step == L::Step::BBRFGain);
    assert(L::kSequence[5].step == L::Step::OverrideINI);
    assert(L::kSequence[6].step == L::Step::ChannelRegisters);
    assert(L::kSequence[9].step == L::Step::TXPowerAndRegulatory);
    assert(L::kSequence[14].step == L::Step::BasebandActivate);
    L::Plan p;
    assert(L::preparationGate(p) == L::Gate::BadProfile);
    p.ar9287 = true; p.frequencyMHz = 2412; p.widthMHz = 20;
    p.rxMask = p.txMask = 3;
    assert(L::preparationGate(p) == L::Gate::MissingINI);
    p.iniValidated = true;
    assert(L::preparationGate(p) == L::Gate::MissingEEPROM);
    p.eepromValidated = p.ctlParsed = true;
    assert(L::preparationGate(p) == L::Gate::PowerNotAuthorized);
    p.regulatoryLimitsApplied = true;
    assert(L::preparationGate(p) == L::Gate::MissingRFCalibration);
    p.calibrationProgrammed = p.rfConfigured = true;
    assert(L::preparationGate(p) == L::Gate::PHYNotActive);
    p.phyActivated = true;
    assert(L::preparationGate(p) == L::Gate::RXNotReady);
    p.dmaRXReady = true;
    assert(L::preparationGate(p) == L::Gate::Ready);
    assert(std::strcmp(L::gateName(L::Gate::Ready), "all-gates-satisfied") == 0);
}
