#include <cassert>
#include "../Ath9kMac/Hardware/RX/AR9002PassiveRXGate.hpp"
using namespace Ath9k::AR9002PassiveRXGate;
int main() {
    Conditions c;
    assert(evaluate(c) == Blocker::MissingEEPROM);
    c.eepromValidated = true;
    assert(evaluate(c) == Blocker::MissingBoard);
    c.boardValuesApplied = true; c.olcApplied = true;
    c.channelProgrammed = true; c.regulatoryPowerEnforced = true;
    c.powerCalibrationApplied = true;
    assert(evaluate(c) == Blocker::MissingCalibration);
    c.calibrationComplete = true; c.phyActive = true;
    c.ringDMA32Mapped = true;
    assert(evaluate(c) == Blocker::MissingIRQ);
    c.interruptHandlerReady = true;
    assert(evaluate(c) == Blocker::MissingSafeDMAStop);
    c.dmaStopCanBeVerified = true;
    assert(evaluate(c) == Blocker::Ready);
    c.regulatoryPowerEnforced=false;
    assert(evaluate(c)==Blocker::MissingRegulatoryPower);
    c.txPermanentlyInhibited=true;
    assert(evaluate(c)==Blocker::Ready);
    c.powerCalibrationApplied=false;
    assert(evaluate(c)==Blocker::MissingRegulatoryPower);
    c.powerCalibrationApplied=true;
    c.calibrationComplete=false;
    assert(evaluate(c)==Blocker::MissingCalibration);
    c.initialAGCAndNFComplete=true;c.iqDeferredUntilRX=true;
    assert(evaluate(c)==Blocker::Ready); // all mapped-ring/IRQ/stop gates still required
    c.ringDMA32Mapped=false;
    assert(evaluate(c)==Blocker::MissingMappedRing);
    c.ringDMA32Mapped=true;c.phyActive=false;
    assert(evaluate(c)==Blocker::MissingPHY);
    c.phyActive=true;c.txPermanentlyInhibited=false;
    assert(evaluate(c)==Blocker::MissingRegulatoryPower);
}
