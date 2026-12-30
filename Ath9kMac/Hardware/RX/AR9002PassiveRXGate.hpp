#pragma once
#include <stdint.h>

// Explicit separation between a host-only descriptor/parser implementation
// and a physically DMA-connected, calibrated receiver on the AR9287.
namespace Ath9k { namespace AR9002PassiveRXGate {
enum class Blocker : uint8_t {
    MissingEEPROM, MissingBoard, MissingOLC, MissingChannel,
    MissingRegulatoryPower, MissingCalibration, MissingPHY,
    MissingMappedRing, MissingIRQ, MissingSafeDMAStop, Ready
};
struct Conditions {
    bool eepromValidated = false;
    bool boardValuesApplied = false;
    bool olcApplied = false;
    bool channelProgrammed = false;
    bool regulatoryPowerEnforced = false;
    bool powerCalibrationApplied = false;
    bool txPermanentlyInhibited = false;
    bool calibrationComplete = false;
    bool initialAGCAndNFComplete = false;
    bool iqDeferredUntilRX = false;
    bool rxCalibrationSessionOwned = false; // resume of the same RX-only session
    bool phyActive = false;
    bool ringDMA32Mapped = false;
    bool interruptHandlerReady = false;
    bool dmaStopCanBeVerified = false;
};
constexpr Blocker evaluate(const Conditions &c) {
    return !c.eepromValidated ? Blocker::MissingEEPROM :
           !c.boardValuesApplied ? Blocker::MissingBoard :
           !c.olcApplied ? Blocker::MissingOLC :
           !c.channelProgrammed ? Blocker::MissingChannel :
           (!c.powerCalibrationApplied ||
            (!c.regulatoryPowerEnforced && !c.txPermanentlyInhibited)) ? Blocker::MissingRegulatoryPower :
           !(c.calibrationComplete || (c.initialAGCAndNFComplete &&
             (c.iqDeferredUntilRX || c.rxCalibrationSessionOwned) &&
             c.txPermanentlyInhibited)) ? Blocker::MissingCalibration :
           !c.phyActive ? Blocker::MissingPHY :
           !c.ringDMA32Mapped ? Blocker::MissingMappedRing :
           !c.interruptHandlerReady ? Blocker::MissingIRQ :
           !c.dmaStopCanBeVerified ? Blocker::MissingSafeDMAStop :
           Blocker::Ready;
}
inline const char *name(Blocker b) {
    switch (b) {
    case Blocker::MissingEEPROM: return "eeprom-not-validated";
    case Blocker::MissingBoard: return "board-values-not-applied";
    case Blocker::MissingOLC: return "olc-not-applied";
    case Blocker::MissingChannel: return "channel-not-programmed";
    case Blocker::MissingRegulatoryPower: return "regulatory-power-not-enforced";
    case Blocker::MissingCalibration: return "calibration-not-complete";
    case Blocker::MissingPHY: return "phy-not-operational";
    case Blocker::MissingMappedRing: return "rx-dma-ring-not-mapped";
    case Blocker::MissingIRQ: return "rx-irq-not-configured";
    case Blocker::MissingSafeDMAStop: return "rx-dma-stop-not-verified";
    case Blocker::Ready: return "ready";
    }
    return "invalid";
}
} } // namespace Ath9k::AR9002PassiveRXGate
