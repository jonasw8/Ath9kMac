#pragma once

#include <stddef.h>
#include <stdint.h>

// Portable, non-MMIO Linux parity plan for the AR9287 PCI 2.4 GHz HT20 path.
// Mirrors the ordering in Linux ath9k ar5008_hw_process_ini() and hw.c.
// This is executable validation/state policy, NOT an RF programming routine.
namespace Ath9k { namespace AR9287LinuxParity {

enum class Step : uint8_t {
    IniMode, IniRXGain, IniTXGain, IniCommon,
    BBRFGain, OverrideINI, ChannelRegisters, Chainmasks,
    OpenLoopCalibration, TXPowerAndRegulatory, RFRegisters,
    RFMode, SetFrequency, BoardValues, BasebandActivate,
    IQAndNoiseCalibration, PassiveRX,
};

enum class Applicability : uint8_t { Required, NotApplicableAR9287 };
struct Descriptor {
    Step step;
    const char *linuxRoutine;
    // Means an existing partial plan/survey, not a fully operational driver.
    bool implementedInCurrentHAL;
    Applicability applicability = Applicability::Required;
};

constexpr Descriptor kSequence[] = {
    {Step::IniMode, "ar5008_hw_process_ini:modes", true},
    {Step::IniRXGain, "ar5008_hw_process_ini:rxgain", true},
    {Step::IniTXGain, "ar5008_hw_process_ini:txgain", true},
    {Step::IniCommon, "ar5008_hw_process_ini:common", true},
    {Step::BBRFGain, "N/A AR9287: iniBB_RfGain not attached", false,
     Applicability::NotApplicableAR9287},
    {Step::OverrideINI, "ar5008_hw_override_ini", false},
    {Step::ChannelRegisters, "ar5008_hw_set_channel_regs", false},
    {Step::Chainmasks, "ar5008_hw_init_chain_masks", true},
    {Step::OpenLoopCalibration, "ath9k_olc_init", false},
    {Step::TXPowerAndRegulatory, "ath9k_hw_apply_txpower", false},
    {Step::RFRegisters, "N/A AR9002: set_rf_regs=NULL", false,
     Applicability::NotApplicableAR9287},
    {Step::RFMode, "ar5008_hw_set_rfmode", false},
    {Step::SetFrequency, "ath9k_hw_rf_set_freq", false},
    {Step::BoardValues, "set_board_values", false},
    {Step::BasebandActivate, "ar5008_hw_init_bb", false},
    {Step::IQAndNoiseCalibration, "ar9002_hw_calibrate", false},
    {Step::PassiveRX, "ath9k_hw_rxprocdesc / ath_rx_tasklet", false},
};

constexpr size_t kStepCount = sizeof(kSequence) / sizeof(kSequence[0]);

// The Linux override for AR9287 enforces RX disable and special PCU fields;
// the plan is data-only until the corresponding MMIO masks are verified.
struct Plan {
    bool ar9287 = false;
    uint16_t frequencyMHz = 0;
    uint8_t widthMHz = 0;
    uint8_t rxMask = 0;
    uint8_t txMask = 0;
    bool iniValidated = false;
    bool eepromValidated = false;
    bool ctlParsed = false;
    bool regulatoryLimitsApplied = false;
    bool calibrationProgrammed = false;
    bool rfConfigured = false;
    bool phyActivated = false;
    bool dmaRXReady = false;
};

enum class Gate : uint8_t {
    BadProfile, MissingINI, MissingEEPROM, PowerNotAuthorized,
    MissingRFCalibration, PHYNotActive, RXNotReady, Ready
};

constexpr Gate preparationGate(const Plan &p) {
    if (!p.ar9287 || p.frequencyMHz != 2412 || p.widthMHz != 20 ||
        p.rxMask != 3 || p.txMask != 3) return Gate::BadProfile;
    if (!p.iniValidated) return Gate::MissingINI;
    if (!p.eepromValidated || !p.ctlParsed) return Gate::MissingEEPROM;
    if (!p.regulatoryLimitsApplied) return Gate::PowerNotAuthorized;
    if (!p.calibrationProgrammed || !p.rfConfigured)
        return Gate::MissingRFCalibration;
    if (!p.phyActivated) return Gate::PHYNotActive;
    if (!p.dmaRXReady) return Gate::RXNotReady;
    return Gate::Ready;
}

inline const char *gateName(Gate g) {
    switch (g) {
    case Gate::BadProfile: return "unsupported-channel-or-silicon";
    case Gate::MissingINI: return "ini-not-operationally-validated";
    case Gate::MissingEEPROM: return "eeprom-or-ctl-not-ready";
    case Gate::PowerNotAuthorized: return "regulatory-tx-power-not-applied";
    case Gate::MissingRFCalibration: return "rf-calibration-not-programmed";
    case Gate::PHYNotActive: return "phy-not-calibrated-and-active";
    case Gate::RXNotReady: return "rx-dma-not-configured";
    case Gate::Ready: return "all-gates-satisfied";
    }
    return "invalid";
}

constexpr size_t applicableStages() {
    size_t count = 0;
    for (size_t i = 0; i < kStepCount; ++i)
        if (kSequence[i].applicability == Applicability::Required) ++count;
    return count;
}

constexpr size_t implementedStages() {
    size_t count = 0;
    for (size_t i = 0; i < kStepCount; ++i)
        if (kSequence[i].implementedInCurrentHAL) ++count;
    return count;
}

static_assert(kStepCount == 17 && applicableStages() == 15,
              "AR9287 Linux parity applicability must be reviewed");
static_assert(implementedStages() == 5, "Actual implementation flags need review");

} } // namespace Ath9k::AR9287LinuxParity
