#pragma once

#include "AR9287INIBulkPlan.hpp"
#include "AR9287ChannelPlan.hpp"

// Ordered, non-executable AR9287 2G/HT20 bring-up state machine.
// Names follow ath9k hw.c / ar5008_phy.c / ar9002_phy.c. The stages after
// the RTC/PLL/INI preflights require real implementation before activation.
namespace Ath9k { namespace AR9287BringupPlan {

enum class Stage : uint8_t {
    EEPROM, RTC, WarmReset, PLL, Channel, PHYSelect, ADDAC,
    Mode, RXGain, TXGain, Common, CCK, ChannelRegisters,
    ChainMasks, RFMode, TXPower, RFRegisters, SpurMitigation,
    IQNoiseFloor, PHYActivate,
};
enum class Implementation : uint8_t {
    VerifiedPreflight, ModeSampleOnly, ReadOnlyPlan, Missing,
};
struct Step {
    Stage stage;
    const char *name;
    uint16_t iniRows;
    Implementation implementation;
};

constexpr Step kSteps[] = {
    {Stage::EEPROM, "eeprom-and-calibration", 0, Implementation::VerifiedPreflight},
    {Stage::RTC, "rtc-power-on", 0, Implementation::VerifiedPreflight},
    {Stage::WarmReset, "warm-mac-reset", 0, Implementation::VerifiedPreflight},
    {Stage::PLL, "pll-2g-ht20", 0, Implementation::VerifiedPreflight},
    {Stage::Channel, "channel-2g-ht20", 0, Implementation::ReadOnlyPlan},
    {Stage::PHYSelect, "phy-analog-shift-select", 0, Implementation::VerifiedPreflight},
    {Stage::ADDAC, "addac-internal-select", 0, Implementation::VerifiedPreflight},
    {Stage::Mode, "ini-mode", static_cast<uint16_t>(AR9287INIBulkPlan::kModeCount), Implementation::ModeSampleOnly},
    {Stage::RXGain, "ini-rx-gain", static_cast<uint16_t>(AR9287INIBulkPlan::kRXGainCount), Implementation::ReadOnlyPlan},
    {Stage::TXGain, "ini-tx-gain", static_cast<uint16_t>(AR9287INIBulkPlan::kTXGainCount), Implementation::ReadOnlyPlan},
    {Stage::Common, "ini-common", static_cast<uint16_t>(AR9287INIBulkPlan::kCommonCount), Implementation::ReadOnlyPlan},
    {Stage::CCK, "channel-cck-fir", static_cast<uint16_t>(AR9287INIBulkPlan::kCCKCount), Implementation::ReadOnlyPlan},
    {Stage::ChannelRegisters, "channel-synthesizer", 0, Implementation::Missing},
    {Stage::ChainMasks, "tx-rx-cal-chainmasks", 0, Implementation::Missing},
    {Stage::RFMode, "rf-mode-ht20", 0, Implementation::Missing},
    {Stage::TXPower, "eeprom-tx-power-ctl", 0, Implementation::Missing},
    {Stage::RFRegisters, "rf-analog-programming", 0, Implementation::Missing},
    {Stage::SpurMitigation, "spur-mitigation", 0, Implementation::Missing},
    {Stage::IQNoiseFloor, "iq-agc-noise-floor-calibration", 0, Implementation::Missing},
    {Stage::PHYActivate, "phy-activate", 0, Implementation::Missing},
};

constexpr size_t kStepCount = sizeof(kSteps) / sizeof(kSteps[0]);
constexpr size_t sumINIRows()
{
    size_t total = 0;
    for (const Step &step : kSteps) total += step.iniRows;
    return total;
}
static_assert(sumINIRows() == AR9287INIBulkPlan::kTotalCount,
              "AR9287 bringup stage table omits INI rows");

enum class Result : uint8_t {
    PlannedNoWrites, InvalidChannelPlan, InvalidBulkPlan,
    MissingPrerequisites, BadBAR, VisitorFailed,
};

struct Report {
    Result result = Result::MissingPrerequisites;
    uint16_t stageCount = 0;
    uint16_t preflightStages = 0;
    uint16_t pendingPreflightStages = 0;
    uint16_t plannedStages = 0;
    uint16_t missingStages = 0;
    uint16_t processINIRows = 0;
    uint16_t cckRows = 0;
    uint16_t walked = 0;
    uint16_t sensitiveRows = 0;
    uint16_t analogRows = 0;
    uint32_t fingerprint = 0;
    bool writesEnabled = false;
    bool phyActivated = false;
    bool regulatoryTxAllowed = false;
};

struct Visitor {
    void *owner;
    // Inspection only. Intentionally no read/write MMIO function pointer.
    bool (*inspect)(void *, const AR9287INIBulkPlan::Row &, size_t index);
};

inline Result preview(const AR9287ChannelPlan::Report &channel,
                      const AR9287INIBulkPlan::Report &bulk,
                      uint64_t barLength, bool previousPreflights,
                      bool phySelectRestored, bool addacRestored,
                      const Visitor &visitor, Report &out)
{
    out = {};
    if (channel.result != AR9287ChannelPlan::Result::PreparedReadOnly ||
        channel.widthMHz != 20)
        return out.result = Result::InvalidChannelPlan;
    if (bulk.result != AR9287INIBulkPlan::Result::PreparedSimulationOnly ||
        bulk.rowCount != AR9287INIBulkPlan::kTotalCount ||
        bulk.hardwareWritesAllowed)
        return out.result = Result::InvalidBulkPlan;
    if (!previousPreflights)
        return out.result = Result::MissingPrerequisites;
    if (barLength < AR9287INIBulkPlan::kMinimumBARBytes)
        return out.result = Result::BadBAR;
    out.stageCount = static_cast<uint16_t>(kStepCount);
    for (const Step &step : kSteps) {
        switch (step.implementation) {
        case Implementation::VerifiedPreflight:
            // The PHY-select and ADDAC stages are opt-in experiments. Do not
            // report them as verified if the user did not enable them or a
            // readback/rollback check failed.
            if ((step.stage == Stage::PHYSelect && !phySelectRestored) ||
                (step.stage == Stage::ADDAC && !addacRestored))
                ++out.pendingPreflightStages;
            else
                ++out.preflightStages;
            break;
        case Implementation::ModeSampleOnly:
        case Implementation::ReadOnlyPlan: ++out.plannedStages; break;
        case Implementation::Missing: ++out.missingStages; break;
        }
    }

    // A streaming traversal is intentionally used: no 714-row buffer or
    // journal is placed on the small macOS kernel stack. The real kernel
    // cannot use this API to write hardware registers.
    for (size_t i = 0; i < AR9287INIBulkPlan::kTotalCount; ++i) {
        const auto row = AR9287INIBulkPlan::at(i);
        if (!ReadOnlyMMIO::valid32(barLength, row.offset))
            return out.result = Result::BadBAR;
        if (visitor.inspect && !visitor.inspect(visitor.owner, row, i))
            return out.result = Result::VisitorFailed;
        ++out.walked;
        if (row.segment == AR9287INIBulkPlan::Segment::CCKNormal)
            ++out.cckRows;
        else
            ++out.processINIRows;
        switch (AR9287INIBulkPlan::classify(row.offset)) {
        case AR9287INIBulkPlan::AddressClass::AnalogShift:
            ++out.analogRows;
            ++out.sensitiveRows;
            break;
        case AR9287INIBulkPlan::AddressClass::MACOrControl:
            ++out.sensitiveRows;
            break;
        case AR9287INIBulkPlan::AddressClass::PHYOrGain:
            break;
        }
    }
    out.fingerprint = bulk.fingerprint;
    return out.result = Result::PlannedNoWrites;
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::PlannedNoWrites: return "phy-ini-pipeline-planned-no-writes";
    case Result::InvalidChannelPlan: return "channel-preflight-incomplete";
    case Result::InvalidBulkPlan: return "ini-table-plan-incomplete";
    case Result::MissingPrerequisites: return "hardware-preflight-incomplete";
    case Result::BadBAR: return "invalid-bar0";
    case Result::VisitorFailed: return "ini-plan-visitor-stopped";
    }
    return "unknown-bringup-status";
}

} } // namespace Ath9k::AR9287BringupPlan
