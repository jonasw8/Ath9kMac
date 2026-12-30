#pragma once
#include <stdint.h>

// Fail-closed evidence model for AR9287 PCIe 2.4-GHz HT20 startup.
// A PREPARED plan is not a successful MMIO operation.  In particular,
// powering RTC does not prove that the PHY or RF is calibrated.
namespace Ath9k { namespace AR9287OperationalStages {

enum class Step : uint8_t {
    PCIAndEEPROM, RTC, MACReset, PLL, INI, Channel,
    BoardDigital, BoardAnalog, OLC, TXPowerSafety, PHY,
    AGC, PA, NoiseFloor, IQ, Complete
};

struct Evidence {
    bool ar9287 = false;
    bool eepromValidated = false;
    bool pciMemoryEnabled = false;
    bool busMasterDisabled = false;
    bool txMuted = false;
    bool rtcVerified = false;
    bool macResetVerified = false;
    bool pllVerified = false;
    bool iniProgrammed = false;
    bool channelConfigured = false;
    bool boardDigitalApplied = false;
    bool boardAnalogApplied = false;
    bool olcApplied = false;
    bool txPowerSafetyApplied = false;
    bool phyActive = false;
    bool agcComplete = false;
    bool paComplete = false;
    bool noiseFloorComplete = false;
    bool iqComplete = false;
    bool recoveryUncertain = false;
};

constexpr Step next(const Evidence &e) {
    if (!e.ar9287 || !e.eepromValidated || !e.pciMemoryEnabled ||
        !e.busMasterDisabled || !e.txMuted || e.recoveryUncertain)
        return Step::PCIAndEEPROM;
    if (!e.rtcVerified) return Step::RTC;
    if (!e.macResetVerified) return Step::MACReset;
    if (!e.pllVerified) return Step::PLL;
    if (!e.iniProgrammed) return Step::INI;
    if (!e.channelConfigured) return Step::Channel;
    if (!e.boardDigitalApplied) return Step::BoardDigital;
    if (!e.boardAnalogApplied) return Step::BoardAnalog;
    if (!e.olcApplied) return Step::OLC;
    if (!e.txPowerSafetyApplied) return Step::TXPowerSafety;
    if (!e.phyActive) return Step::PHY;
    if (!e.agcComplete) return Step::AGC;
    if (!e.paComplete) return Step::PA;
    if (!e.noiseFloorComplete) return Step::NoiseFloor;
    if (!e.iqComplete) return Step::IQ;
    return Step::Complete;
}

constexpr bool stage1Complete(const Evidence &e) {
    return next(e) != Step::PCIAndEEPROM &&
           e.rtcVerified && e.macResetVerified && e.pllVerified;
}
constexpr bool stage2Complete(const Evidence &e) {
    return stage1Complete(e) && e.iniProgrammed &&
           e.channelConfigured && e.boardDigitalApplied &&
           e.boardAnalogApplied && e.olcApplied && e.txPowerSafetyApplied;
}
constexpr bool stage3Complete(const Evidence &e) {
    return stage2Complete(e) && e.phyActive && e.agcComplete &&
           e.paComplete && e.noiseFloorComplete && e.iqComplete;
}
inline const char *stepName(Step s) {
    switch (s) {
    case Step::PCIAndEEPROM: return "pci-eeprom-or-safety-incomplete";
    case Step::RTC: return "rtc-not-verified";
    case Step::MACReset: return "warm-reset-not-verified";
    case Step::PLL: return "pll-not-verified";
    case Step::INI: return "ini-not-applied";
    case Step::Channel: return "channel-not-configured";
    case Step::BoardDigital: return "board-digital-not-applied";
    case Step::BoardAnalog: return "board-analog-not-applied";
    case Step::OLC: return "olc-not-applied";
    case Step::TXPowerSafety: return "tx-power-and-regulatory-not-configured";
    case Step::PHY: return "phy-not-activated";
    case Step::AGC: return "agc-not-calibrated";
    case Step::PA: return "pa-not-calibrated";
    case Step::NoiseFloor: return "noise-floor-not-calibrated";
    case Step::IQ: return "iq-not-calibrated";
    case Step::Complete: return "calibrated";
    }
    return "invalid-state";
}
static_assert(next(Evidence()) == Step::PCIAndEEPROM, "start fail closed");
} }
