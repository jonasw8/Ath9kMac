#pragma once

#include "AR9287INITables.hpp"
#include "AR9287PHYPlan.hpp"
#include <stddef.h>
#include <stdint.h>

// AR9287 1.1+ 2G/HT20 INI register plan, modeled after the table order in
// Linux ath9k ar5008_hw_process_ini(): mode, RX gain, TX gain, common.
// The normal CCK FIR profile is recorded as an INDEPENDENT, optional stage;
// it is not an unconditional part of Linux process_ini().
//
// IMPORTANT: This is NOT an executable radio-init sequence. Linux also
// performs ADDAC, RF/analog, channel, chainmask, TX power, and other steps.
// No macOS code through v0.0.20 is allowed to submit this full plan to MMIO.
namespace Ath9k { namespace AR9287INIBulkPlan {

enum class Segment : uint8_t { Mode, RXGain, TXGain, Common, CCKNormal };
// Address-based audit only, NOT a statement that any class is safe to write.
enum class AddressClass : uint8_t { AnalogShift, MACOrControl, PHYOrGain };

struct Row {
    uint32_t offset;
    uint32_t value;
    Segment segment;
};

constexpr size_t kModeCount = AR9287PHYPlan::kModeRowCount;
constexpr size_t kRXGainCount = AR9287INI::kRXGainRowCount;
constexpr size_t kTXGainCount = AR9287INI::kTXGainRowCount;
constexpr size_t kCommonCount = AR9287INI::kCommonRowCount;
constexpr size_t kCCKCount = sizeof(AR9287PHYPlan::kNormalCCKFIR) /
                             sizeof(AR9287PHYPlan::kNormalCCKFIR[0]);
constexpr size_t kProcessINIEntryCount = kModeCount + kRXGainCount +
                                         kTXGainCount + kCommonCount;
constexpr size_t kTotalCount = kProcessINIEntryCount + kCCKCount;
constexpr uint64_t kMinimumBARBytes = AR9287PHYPlan::kBARBytesMin;

static_assert(kModeCount == 43 && kRXGainCount == 258 &&
              kTXGainCount == 45 && kCommonCount == 365 &&
              kCCKCount == 3 && kTotalCount == 714,
              "AR9287 2G/HT20 INI table sizes changed");

constexpr Row at(size_t index,bool wide=false)
{
    if (index < kModeCount) {
        const auto &row = AR9287PHYPlan::kModeRows[index];
        return {row.registerOffset, wide?row.ht40Value:row.ht20Value, Segment::Mode};
    }
    index -= kModeCount;
    if (index < kRXGainCount) {
        const auto &row = AR9287INI::kRXGain[index];
        return {row.offset, row.value, Segment::RXGain};
    }
    index -= kRXGainCount;
    if (index < kTXGainCount) {
        const auto &row = AR9287INI::kTXGain[index];
        return {row.offset, row.value, Segment::TXGain};
    }
    index -= kTXGainCount;
    if (index < kCommonCount) {
        const auto &row = AR9287INI::kCommon[index];
        return {row.offset, row.value, Segment::Common};
    }
    index -= kCommonCount;
    if (index < kCCKCount) {
        const auto &row = AR9287PHYPlan::kNormalCCKFIR[index];
        return {row.registerOffset, row.ht20Value, Segment::CCKNormal};
    }
    return {0xffffffffU, 0, Segment::CCKNormal};
}

constexpr AddressClass classify(uint32_t offset)
{
    if (offset >= 0x7800U && offset < 0x7900U)
        return AddressClass::AnalogShift;
    if (offset < 0x9000U)
        return AddressClass::MACOrControl;
    return AddressClass::PHYOrGain;
}

// These three 2G/HT20 mode rows are the only newly proposed incremental
// experiment. Everything else in the 714-row plan remains read-only.
constexpr bool isIncrementalModeCandidate(const Row &row)
{
    if (row.segment != Segment::Mode ||
        classify(row.offset) != AddressClass::PHYOrGain)
        return false;
    for (size_t i = 15; i <= 17; ++i) {
        if (row.offset == AR9287PHYPlan::kModeRows[i].registerOffset &&
            row.value == AR9287PHYPlan::kModeRows[i].ht20Value)
            return true;
    }
    return false;
}

constexpr bool validAllOffsets()
{
    for (size_t i = 0; i < kTotalCount; ++i) {
        if (!ReadOnlyMMIO::valid32(kMinimumBARBytes, at(i).offset))
            return false;
    }
    return true;
}
static_assert(validAllOffsets(), "AR9287 bulk INI plan has invalid BAR offsets");

enum class Result : uint8_t {
    PreparedSimulationOnly, UnsupportedSilicon, InvalidChains,
    PrerequisitesMissing, InvalidBAR, InvalidTable,
};

struct Report {
    Result result = Result::InvalidTable;
    size_t rowCount = 0;
    size_t processINIRows = 0;
    size_t cckProfileRows = 0;
    size_t sensitiveRows = 0;
    size_t analogRows = 0;
    size_t macOrControlRows = 0;
    size_t phyOrGainRows = 0;
    size_t incrementalModeCandidates = 0;
    uint32_t firstOffset = 0;
    uint32_t lastOffset = 0;
    uint32_t fingerprint = 0;
    // The current project does not implement every required RF/channel
    // operation. Even a validated plan is never safe to apply to hardware.
    bool hardwareWritesAllowed = false;
};

inline Result prepare(const SiliconRevision &silicon, uint8_t txMask,
                      uint8_t rxMask, uint64_t barLength,
                      bool prerequisitesVerified, Report &out)
{
    out = {};
    if (!AR9287PHYPlan::isSupportedRevision(silicon))
        return out.result = Result::UnsupportedSilicon;
    if (!AR9287PHYPlan::hasValidChains(txMask, rxMask))
        return out.result = Result::InvalidChains;
    if (!prerequisitesVerified)
        return out.result = Result::PrerequisitesMissing;
    if (barLength < kMinimumBARBytes)
        return out.result = Result::InvalidBAR;

    uint32_t hash = 2166136261U;
    for (size_t i = 0; i < kTotalCount; ++i) {
        const Row row = at(i);
        if (!ReadOnlyMMIO::valid32(barLength, row.offset))
            return out.result = Result::InvalidTable;
        if (i == 0) out.firstOffset = row.offset;
        out.lastOffset = row.offset;
        hash = (hash ^ static_cast<uint32_t>(row.segment)) * 16777619U;
        hash = (hash ^ row.offset) * 16777619U;
        hash = (hash ^ row.value) * 16777619U;
        ++out.rowCount;
        if (row.segment == Segment::CCKNormal)
            ++out.cckProfileRows;
        else
            ++out.processINIRows;
        switch (classify(row.offset)) {
        case AddressClass::AnalogShift:
            ++out.analogRows;
            ++out.sensitiveRows;
            break;
        case AddressClass::MACOrControl:
            ++out.macOrControlRows;
            ++out.sensitiveRows;
            break;
        case AddressClass::PHYOrGain:
            ++out.phyOrGainRows;
            break;
        }
        if (isIncrementalModeCandidate(row))
            ++out.incrementalModeCandidates;
    }
    out.fingerprint = hash;
    return out.result = Result::PreparedSimulationOnly;
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::PreparedSimulationOnly: return "ini-full-table-plan-validated-no-writes";
    case Result::UnsupportedSilicon: return "unsupported-silicon";
    case Result::InvalidChains: return "invalid-eeprom-chain-masks";
    case Result::PrerequisitesMissing: return "read-only-preflight-not-complete";
    case Result::InvalidBAR: return "bar0-too-small";
    case Result::InvalidTable: return "ini-plan-invalid-address";
    }
    return "unknown-ini-plan-status";
}

// Only the separate host-test executable defines this macro. The real kext
// has NO callable bulk-write/rollback routine in its compiled code.
#ifdef ATH9K_HOST_TEST_INI_TRANSACTIONS
namespace HostSimulation {

struct JournalEntry { uint32_t offset = 0; uint32_t previous = 0; };
struct Bus {
    void *owner;
    bool (*read32)(void *, uint32_t, uint32_t *);
    bool (*write32)(void *, uint32_t, uint32_t);
};

enum class TransactionResult : uint8_t {
    CompleteRolledBack, InvalidBus, PlanNotPrepared, ShortJournal,
    ReadFailure, WriteFailure, ReadbackMismatch, RollbackFailure,
};

struct TransactionReport {
    TransactionResult result = TransactionResult::InvalidBus;
    TransactionResult cause = TransactionResult::InvalidBus;
    size_t journalCount = 0;
    size_t written = 0;
    size_t verified = 0;
    size_t restored = 0;
    bool rollbackAttempted = false;
    bool rollbackVerified = false;
};

inline bool rollback(const Bus &bus, const JournalEntry *journal,
                     TransactionReport &out)
{
    out.rollbackAttempted = true;
    bool ok = true;
    // Snapshot is taken before EACH write. Repeated addresses are therefore
    // restored correctly by replaying snapshots in reverse write order.
    for (size_t i = out.journalCount; i > 0; --i) {
        const JournalEntry &entry = journal[i - 1];
        uint32_t actual = 0;
        const bool wrote = bus.write32(bus.owner, entry.offset, entry.previous);
        const bool verified = bus.read32(bus.owner, entry.offset, &actual) &&
                              actual == entry.previous;
        if (wrote && verified)
            ++out.restored;
        else
            ok = false;
    }
    out.rollbackVerified = ok;
    return ok;
}

// Simulates the selected table operations using a FAKE Bus, with no kernel
// integration. Snapshot/readback/rollback sequencing is unit-tested before
// a future, separately reviewed hardware implementation is considered.
inline TransactionResult exercise(const Bus &bus, const Report &plan,
                                  JournalEntry *journal, size_t capacity,
                                  TransactionReport &out)
{
    out = {};
    if (!bus.owner || !bus.read32 || !bus.write32)
        return out.result = TransactionResult::InvalidBus;
    if (plan.result != Result::PreparedSimulationOnly ||
        plan.rowCount != kTotalCount || plan.hardwareWritesAllowed)
        return out.result = TransactionResult::PlanNotPrepared;
    if (!journal || capacity < kTotalCount)
        return out.result = TransactionResult::ShortJournal;

    for (size_t i = 0; i < kTotalCount; ++i) {
        const Row row = at(i);
        uint32_t previous = 0;
        if (!bus.read32(bus.owner, row.offset, &previous)) {
            out.cause = TransactionResult::ReadFailure;
            break;
        }
        journal[i] = {row.offset, previous};
        // The write callback can have changed state even if it returns
        // false. The journal entry is armed BEFORE invoking it.
        ++out.journalCount;
        if (!bus.write32(bus.owner, row.offset, row.value)) {
            out.cause = TransactionResult::WriteFailure;
            break;
        }
        ++out.written;
        uint32_t current = 0;
        if (!bus.read32(bus.owner, row.offset, &current)) {
            out.cause = TransactionResult::ReadFailure;
            break;
        }
        if (current != row.value) {
            out.cause = TransactionResult::ReadbackMismatch;
            break;
        }
        ++out.verified;
    }
    if (out.journalCount != 0 && !rollback(bus, journal, out))
        return out.result = TransactionResult::RollbackFailure;
    if (out.cause != TransactionResult::InvalidBus)
        return out.result = out.cause;
    return out.result = TransactionResult::CompleteRolledBack;
}

} // namespace HostSimulation
#endif

} } // namespace Ath9k::AR9287INIBulkPlan
