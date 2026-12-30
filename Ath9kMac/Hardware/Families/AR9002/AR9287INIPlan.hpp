#pragma once

#include "AR9287INITables.hpp"
#include <stddef.h>
#include <stdint.h>

// The complete AR9287 INI value sets are assembled here but never applied.
// This stage uses a few digital register reads as a baseline before a later
// separately gated, rollback-aware hardware programming experiment.
namespace Ath9k { namespace AR9287INIPlan {

enum class Table : uint8_t { Common, RXGain, TXGain, CCKNormal };

struct Probe {
    Table table;
    uint32_t offset;
};

// Digital baseband-only probe locations present in the selected Linux INI
// tables. Do not read analog shift-register interfaces in this preflight.
constexpr Probe kProbes[] = {
    {Table::Common, 0x9810},
    {Table::Common, 0x991c},
    {Table::RXGain, 0x9a00},
    {Table::RXGain, 0x9848},
    {Table::TXGain, 0xa304},
    {Table::TXGain, 0xa330},
    {Table::CCKNormal, 0xa1f4},
};
constexpr size_t kProbeCount = sizeof(kProbes) / sizeof(kProbes[0]);

constexpr bool lookup(const Probe &probe, uint32_t &value)
{
    switch (probe.table) {
    case Table::Common:
        return INI::findValue(AR9287INI::kCommon, probe.offset, value);
    case Table::RXGain:
        return INI::findValue(AR9287INI::kRXGain, probe.offset, value);
    case Table::TXGain:
        return INI::findValue(AR9287INI::kTXGain, probe.offset, value);
    case Table::CCKNormal:
        for (size_t i = 0; i < sizeof(AR9287PHYPlan::kNormalCCKFIR) /
                                   sizeof(AR9287PHYPlan::kNormalCCKFIR[0]); ++i) {
            if (AR9287PHYPlan::kNormalCCKFIR[i].registerOffset == probe.offset) {
                value = AR9287PHYPlan::kNormalCCKFIR[i].ht20Value;
                return true;
            }
        }
        return false;
    }
    return false;
}

constexpr bool validProbes()
{
    for (size_t i = 0; i < kProbeCount; ++i) {
        uint32_t expected = 0;
        if (!ReadOnlyMMIO::valid32(65536, kProbes[i].offset) ||
            !lookup(kProbes[i], expected))
            return false;
    }
    return true;
}
static_assert(validProbes(), "A selected AR9287 INI probe is not in its table");

enum class Result : uint8_t {
    Inspected, UnsupportedSilicon, InvalidChains, UnverifiedPLL,
    WindowTooSmall, Unreadable, Unresponsive,
};

struct Report {
    Result result = Result::Unreadable;
    uint8_t txMask = 0;
    uint8_t rxMask = 0;
    uint32_t probeValues[kProbeCount] = {};
    uint32_t probeExpected[kProbeCount] = {};
    uint32_t readCount = 0;
    uint32_t matching = 0;
};

inline Result inspect(const ReadOnlyMMIO &mmio, const SiliconRevision &silicon,
                      bool pllVerified, uint8_t txMask, uint8_t rxMask,
                      uint64_t barLength, Report &out)
{
    out = {};
    out.txMask = txMask;
    out.rxMask = rxMask;
    if (!AR9287PHYPlan::isSupportedRevision(silicon))
        return out.result = Result::UnsupportedSilicon;
    if (!AR9287PHYPlan::hasValidChains(txMask, rxMask))
        return out.result = Result::InvalidChains;
    if (!pllVerified)
        return out.result = Result::UnverifiedPLL;
    if (barLength < 65536)
        return out.result = Result::WindowTooSmall;

    for (size_t i = 0; i < kProbeCount; ++i) {
        if (!lookup(kProbes[i], out.probeExpected[i]) ||
            !mmio.read32(kProbes[i].offset, out.probeValues[i]))
            return out.result = Result::Unreadable;
        if (out.probeValues[i] == 0xffffffffU)
            return out.result = Result::Unresponsive;
        ++out.readCount;
        if (out.probeValues[i] == out.probeExpected[i])
            ++out.matching;
    }
    return out.result = Result::Inspected;
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::Inspected: return "ini-tables-validated-read-only";
    case Result::UnsupportedSilicon: return "unsupported-silicon";
    case Result::InvalidChains: return "invalid-eeprom-chain-masks";
    case Result::UnverifiedPLL: return "pll-not-verified";
    case Result::WindowTooSmall: return "bar0-too-small";
    case Result::Unreadable: return "ini-register-read-failed";
    case Result::Unresponsive: return "ini-register-unresponsive";
    }
    return "unknown-ini-status";
}

} } // namespace Ath9k::AR9287INIPlan
