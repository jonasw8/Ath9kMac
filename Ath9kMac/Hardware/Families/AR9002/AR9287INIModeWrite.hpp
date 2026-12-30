#pragma once

#include "AR9287ADDAC.hpp"

// An explicitly opted-in, reversible sampling of Linux
// ar9287Modes_9287_1_1 in 2.4 GHz / HT20 mode. This is NOT the complete
// ar5008_hw_process_ini() process: no common/RX/TX gain, RF, or calibrated
// power data is written, and the interface must remain disabled.
namespace Ath9k { namespace AR9287INIModeWrite {

constexpr size_t kBasicSampleCount = 3;
constexpr size_t kExtendedSampleCount = 6;
constexpr size_t kIncrementalSampleCount = 9;
constexpr size_t kSampleCount = kIncrementalSampleCount;
constexpr AR9287PHYPlan::ModeRow kSamples[kSampleCount] = {
    AR9287PHYPlan::kModeRows[9],  // 0x9804
    AR9287PHYPlan::kModeRows[10], // 0x9820
    AR9287PHYPlan::kModeRows[11], // 0x9824
    AR9287PHYPlan::kModeRows[12], // 0x9828
    AR9287PHYPlan::kModeRows[13], // 0x9834
    AR9287PHYPlan::kModeRows[14], // 0x9838
    AR9287PHYPlan::kModeRows[15], // 0x9840
    AR9287PHYPlan::kModeRows[16], // 0x9844
    AR9287PHYPlan::kModeRows[17], // 0x9850
};

static_assert(kSamples[0].registerOffset == 0x9804 &&
              kSamples[0].ht20Value == 0x00000300, "AR9287 sample #0");
static_assert(kSamples[1].registerOffset == 0x9820 &&
              kSamples[1].ht20Value == 0x02020200, "AR9287 sample #1");
static_assert(kSamples[2].registerOffset == 0x9824 &&
              kSamples[2].ht20Value == 0x01000e0e, "AR9287 sample #2");
static_assert(kSamples[3].registerOffset == 0x9828 &&
              kSamples[3].ht20Value == 0x3a020001, "AR9287 sample #3");
static_assert(kSamples[4].registerOffset == 0x9834 &&
              kSamples[4].ht20Value == 0x00000e0e, "AR9287 sample #4");
static_assert(kSamples[5].registerOffset == 0x9838 &&
              kSamples[5].ht20Value == 0x00000007, "AR9287 sample #5");
static_assert(kSamples[6].registerOffset == 0x9840 &&
              kSamples[6].ht20Value == 0x206a012e, "AR9287 sample #6");
static_assert(kSamples[7].registerOffset == 0x9844 &&
              kSamples[7].ht20Value == 0x037216a0, "AR9287 sample #7");
static_assert(kSamples[8].registerOffset == 0x9850 &&
              kSamples[8].ht20Value == 0x6c4000e2, "AR9287 sample #8");

struct Bus {
    void *owner;
    bool (*read32)(void *, uint32_t, uint32_t *);
    bool (*write32)(void *, uint32_t, uint32_t);
    bool (*armRestore)(void *, const uint32_t *, size_t);
    bool (*restore32)(void *, uint32_t, uint32_t);
};

constexpr bool sampleOffset(uint32_t offset)
{
    for (size_t i = 0; i < kSampleCount; ++i) {
        if (kSamples[i].registerOffset == offset)
            return true;
    }
    return false;
}

constexpr bool allowedRead(uint32_t offset)
{
    return sampleOffset(offset) || AR9287ADDAC::allowedRead(offset);
}

constexpr bool allowedWrite(uint32_t offset, uint32_t value)
{
    for (size_t i = 0; i < kSampleCount; ++i) {
        if (kSamples[i].registerOffset == offset &&
            kSamples[i].ht20Value == value)
            return true;
    }
    return false;
}

enum class Stage : uint8_t {
    None, Preflight, RTCCheck, ResetCheck, ClockCheck, Snapshot,
    ArmRestore, WriteSample, VerifySample, Restore, VerifyRestore, Complete,
};

enum class Result : uint8_t {
    CompleteRestored, InvalidBus, InvalidSampleCount,
    UnsupportedSilicon, InvalidChains,
    PrerequisitesMissing, WindowTooSmall, ReadFailure, RTCNotAwake,
    ResetActive, HostResetActive, SyncTimeoutFault, PLLNotReady,
    ArmRestoreFailure, WriteFailure, ReadbackMismatch, RestoreFailure,
};

struct Report {
    Stage stage = Stage::None;
    Result result = Result::InvalidBus;
    uint32_t initialRTC = 0;
    size_t sampleCount = 0;
    uint32_t initial[kSampleCount] = {};
    uint32_t programmed[kSampleCount] = {};
    uint32_t restoredReadback[kSampleCount] = {};
    size_t snapshotCount = 0;
    size_t writtenCount = 0;
    size_t verifiedCount = 0;
    bool snapshotValid = false;
    bool touched = false;
    bool restoreAttempted = false;
    bool restored = false;
};

inline bool read(const Bus &bus, uint32_t offset, uint32_t &value)
{
    return allowedRead(offset) && bus.read32(bus.owner, offset, &value) &&
           value != 0xffffffffU;
}

inline bool restore(const Bus &bus, Report &report)
{
    if (!report.snapshotValid || !report.touched)
        return false;
    report.restoreAttempted = true;
    report.stage = Stage::Restore;
    bool wroteAll = true;
    // Try EVERY original value, even if an earlier restore fails.
    for (size_t i = report.sampleCount; i > 0; --i) {
        const size_t index = i - 1;
        const bool wrote = bus.restore32(bus.owner,
                                          kSamples[index].registerOffset,
                                          report.initial[index]);
        wroteAll = wrote && wroteAll;
    }
    report.stage = Stage::VerifyRestore;
    bool readAll = true;
    for (size_t i = 0; i < report.sampleCount; ++i) {
        const bool readable = read(bus, kSamples[i].registerOffset,
                                   report.restoredReadback[i]);
        readAll = readable && readAll &&
                  report.restoredReadback[i] == report.initial[i];
    }
    report.restored = wroteAll && readAll;
    return report.restored;
}

inline Result run(const Bus &bus, const SiliconRevision &silicon,
                  uint8_t txMask, uint8_t rxMask, uint64_t barLength,
                  bool prerequisitesVerified, Report &report,
                  size_t requestedSamples = kBasicSampleCount)
{
    report = {};
    if (requestedSamples != kBasicSampleCount &&
        requestedSamples != kExtendedSampleCount &&
        requestedSamples != kIncrementalSampleCount)
        return report.result = Result::InvalidSampleCount;
    report.sampleCount = requestedSamples;
    if (!bus.owner || !bus.read32 || !bus.write32 || !bus.armRestore ||
        !bus.restore32)
        return report.result = Result::InvalidBus;
    report.stage = Stage::Preflight;
    if (!AR9287PHYPlan::isSupportedRevision(silicon))
        return report.result = Result::UnsupportedSilicon;
    if (!AR9287PHYPlan::hasValidChains(txMask, rxMask))
        return report.result = Result::InvalidChains;
    if (!prerequisitesVerified)
        return report.result = Result::PrerequisitesMissing;
    if (barLength < AR9287PHYPlan::kBARBytesMin)
        return report.result = Result::WindowTooSmall;

    report.stage = Stage::RTCCheck;
    if (!read(bus, AR9002Reset::kRTCStatus, report.initialRTC))
        return report.result = Result::ReadFailure;
    if (AR9002Reset::stateBits(report.initialRTC) != AR9002Reset::kRTCStatusOn)
        return report.result = Result::RTCNotAwake;

    report.stage = Stage::ResetCheck;
    uint32_t reset = 0, host = 0, sync = 0;
    if (!read(bus, AR9002Reset::kRTCResetControl, reset) ||
        !read(bus, AR9002Reset::kHostReset, host) ||
        !read(bus, AR9002WarmReset::kSyncCause, sync))
        return report.result = Result::ReadFailure;
    if (reset & AR9002Reset::kRTCResetMask)
        return report.result = Result::ResetActive;
    if (host != 0)
        return report.result = Result::HostResetActive;
    if (sync & AR9002WarmReset::kSyncFaults)
        return report.result = Result::SyncTimeoutFault;

    report.stage = Stage::ClockCheck;
    uint32_t pll = 0, clock = 0;
    if (!read(bus, AR9002Reset::kRTCPLLControl, pll) ||
        !read(bus, AR9002PLL::kRTCSleepClock, clock))
        return report.result = Result::ReadFailure;
    if (pll != AR9002Reset::kPll2G20 ||
        clock != AR9002PLL::kForceDerivedClock)
        return report.result = Result::PLLNotReady;

    report.stage = Stage::Snapshot;
    for (size_t i = 0; i < report.sampleCount; ++i) {
        if (!read(bus, kSamples[i].registerOffset, report.initial[i]))
            return report.result = Result::ReadFailure;
        ++report.snapshotCount;
    }
    report.snapshotValid = true;
    report.stage = Stage::ArmRestore;
    if (!bus.armRestore(bus.owner, report.initial, report.sampleCount))
        return report.result = Result::ArmRestoreFailure;

    for (size_t i = 0; i < report.sampleCount; ++i) {
        report.stage = Stage::WriteSample;
        // The callback may have touched MMIO even if it returns false.
        report.touched = true;
        if (!allowedWrite(kSamples[i].registerOffset, kSamples[i].ht20Value) ||
            !bus.write32(bus.owner, kSamples[i].registerOffset,
                         kSamples[i].ht20Value)) {
            report.result = Result::WriteFailure;
            restore(bus, report);
            return report.result;
        }
        ++report.writtenCount;
        report.stage = Stage::VerifySample;
        if (!read(bus, kSamples[i].registerOffset, report.programmed[i])) {
            report.result = Result::ReadFailure;
            restore(bus, report);
            return report.result;
        }
        if (report.programmed[i] != kSamples[i].ht20Value) {
            report.result = Result::ReadbackMismatch;
            restore(bus, report);
            return report.result;
        }
        ++report.verifiedCount;
    }

    if (!restore(bus, report))
        return report.result = Result::RestoreFailure;
    report.stage = Stage::Complete;
    return report.result = Result::CompleteRestored;
}

inline const char *stageName(Stage stage)
{
    switch (stage) {
    case Stage::None: return "not-started";
    case Stage::Preflight: return "preflight";
    case Stage::RTCCheck: return "rtc-check";
    case Stage::ResetCheck: return "reset-check";
    case Stage::ClockCheck: return "clock-check";
    case Stage::Snapshot: return "snapshot";
    case Stage::ArmRestore: return "arm-restore";
    case Stage::WriteSample: return "write-sample";
    case Stage::VerifySample: return "verify-sample";
    case Stage::Restore: return "restore";
    case Stage::VerifyRestore: return "verify-restore";
    case Stage::Complete: return "complete";
    }
    return "unknown-stage";
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::CompleteRestored: return "ini-ht20-samples-restored";
    case Result::InvalidBus: return "bus-unavailable";
    case Result::InvalidSampleCount: return "unsupported-ini-sample-count";
    case Result::UnsupportedSilicon: return "unsupported-silicon";
    case Result::InvalidChains: return "invalid-eeprom-chain-masks";
    case Result::PrerequisitesMissing: return "prerequisites-not-verified";
    case Result::WindowTooSmall: return "bar0-too-small";
    case Result::ReadFailure: return "register-read-failed";
    case Result::RTCNotAwake: return "rtc-not-awake";
    case Result::ResetActive: return "reset-active";
    case Result::HostResetActive: return "host-reset-active";
    case Result::SyncTimeoutFault: return "sync-timeout-fault";
    case Result::PLLNotReady: return "pll-clock-not-ready";
    case Result::ArmRestoreFailure: return "restore-arming-failed";
    case Result::WriteFailure: return "register-write-failed";
    case Result::ReadbackMismatch: return "write-readback-mismatch";
    case Result::RestoreFailure: return "register-restore-failed";
    }
    return "unknown-result";
}

} } // namespace Ath9k::AR9287INIModeWrite
