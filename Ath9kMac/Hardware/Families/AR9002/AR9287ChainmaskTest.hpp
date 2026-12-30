#pragma once

#include "AR9002PLL.hpp"
#include "AR9287ChannelPlan.hpp"

// AR9287 2x2 chain-mask preflight. Linux ar5008_hw_init_chain_masks()
// programs RX (0x99a4), CAL (0xa39c) and SELFGEN/TX (0x832c).
// This *experimental* operation snapshots, writes 3/3/3, checks and
// immediately restores all three registers. It is NOT PHY bring-up,
// calibration, channel tuning, or permission to transmit.
namespace Ath9k { namespace AR9287ChainmaskTest {

constexpr size_t kRegisterCount = 3;
constexpr uint32_t kRXMask = 0x99a4U;
constexpr uint32_t kCALMask = 0xa39cU;
constexpr uint32_t kTXSelfgenMask = 0x832cU;
constexpr uint32_t kPHYActive = AR9287ChannelPlan::kPHYActive;
constexpr uint32_t kMask2x2 = 3U;
constexpr uint32_t kOffsets[kRegisterCount] = {
    kRXMask, kCALMask, kTXSelfgenMask
};

struct Bus {
    void *owner;
    bool (*read32)(void *, uint32_t, uint32_t *);
    bool (*write32)(void *, uint32_t, uint32_t);
    bool (*armRestore)(void *, const uint32_t *, size_t);
    bool (*restore32)(void *, uint32_t, uint32_t);
};

constexpr bool maskOffset(uint32_t offset)
{
    for (size_t i = 0; i < kRegisterCount; ++i)
        if (kOffsets[i] == offset) return true;
    return false;
}

constexpr bool allowedRead(uint32_t offset)
{
    return maskOffset(offset) || offset == kPHYActive ||
           AR9002PLL::allowedRead(offset);
}

constexpr bool allowedWrite(uint32_t offset, uint32_t value)
{
    return maskOffset(offset) && value == kMask2x2;
}

enum class Stage : uint8_t {
    None, Preflight, RTCCheck, ResetCheck, ClockCheck, PHYInactiveCheck,
    Snapshot, ArmRestore, Write, Verify, Restore, VerifyRestore, Complete,
};

enum class Result : uint8_t {
    CompleteRestored, InvalidBus, UnsupportedSilicon, UnsupportedMask,
    PrerequisitesMissing, WindowTooSmall, ReadFailure, RTCNotAwake,
    ResetActive, HostResetActive, SyncTimeoutFault, PLLNotReady,
    PHYActive, ArmRestoreFailure, WriteFailure, ReadbackMismatch,
    RestoreFailure,
};

struct Report {
    Stage stage = Stage::None;
    Result result = Result::InvalidBus;
    uint32_t phyActive = 0;
    uint32_t initial[kRegisterCount] = {};
    uint32_t programmed[kRegisterCount] = {};
    uint32_t restoredReadback[kRegisterCount] = {};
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

inline bool restore(const Bus &bus, Report &out)
{
    if (!out.snapshotValid || !out.touched)
        return false;
    out.restoreAttempted = true;
    out.stage = Stage::Restore;
    bool allWrites = true;
    for (size_t i = kRegisterCount; i > 0; --i) {
        const size_t index = i - 1;
        const bool ok = bus.restore32(bus.owner, kOffsets[index],
                                      out.initial[index]);
        allWrites = ok && allWrites;
    }
    out.stage = Stage::VerifyRestore;
    bool allReads = true;
    for (size_t i = 0; i < kRegisterCount; ++i) {
        const bool ok = read(bus, kOffsets[i], out.restoredReadback[i]);
        allReads = ok && allReads &&
                   out.restoredReadback[i] == out.initial[i];
    }
    out.restored = allWrites && allReads;
    return out.restored;
}

inline Result run(const Bus &bus, const SiliconRevision &silicon,
                  uint8_t txMask, uint8_t rxMask, uint64_t barLength,
                  bool prerequisites, Report &out)
{
    out = {};
    if (!bus.owner || !bus.read32 || !bus.write32 || !bus.armRestore ||
        !bus.restore32)
        return out.result = Result::InvalidBus;
    out.stage = Stage::Preflight;
    if (!AR9287PHYPlan::isSupportedRevision(silicon))
        return out.result = Result::UnsupportedSilicon;
    // This first experiment is strictly for the tested AR9287 2x2 board.
    if (txMask != kMask2x2 || rxMask != kMask2x2)
        return out.result = Result::UnsupportedMask;
    if (!prerequisites)
        return out.result = Result::PrerequisitesMissing;
    if (barLength < AR9287PHYPlan::kBARBytesMin ||
        !ReadOnlyMMIO::valid32(barLength, kCALMask))
        return out.result = Result::WindowTooSmall;

    out.stage = Stage::RTCCheck;
    uint32_t rtc = 0;
    if (!read(bus, AR9002Reset::kRTCStatus, rtc))
        return out.result = Result::ReadFailure;
    if (AR9002Reset::stateBits(rtc) != AR9002Reset::kRTCStatusOn)
        return out.result = Result::RTCNotAwake;

    out.stage = Stage::ResetCheck;
    uint32_t reset = 0, host = 0, sync = 0;
    if (!read(bus, AR9002Reset::kRTCResetControl, reset) ||
        !read(bus, AR9002Reset::kHostReset, host) ||
        !read(bus, AR9002WarmReset::kSyncCause, sync))
        return out.result = Result::ReadFailure;
    if (reset & AR9002Reset::kRTCResetMask)
        return out.result = Result::ResetActive;
    if (host != 0)
        return out.result = Result::HostResetActive;
    if (sync & AR9002WarmReset::kSyncFaults)
        return out.result = Result::SyncTimeoutFault;

    out.stage = Stage::ClockCheck;
    uint32_t pll = 0, clock = 0;
    if (!read(bus, AR9002Reset::kRTCPLLControl, pll) ||
        !read(bus, AR9002PLL::kRTCSleepClock, clock))
        return out.result = Result::ReadFailure;
    if (pll != AR9002Reset::kPll2G20 ||
        clock != AR9002PLL::kForceDerivedClock)
        return out.result = Result::PLLNotReady;

    out.stage = Stage::PHYInactiveCheck;
    if (!read(bus, kPHYActive, out.phyActive))
        return out.result = Result::ReadFailure;
    if (out.phyActive != 0)
        return out.result = Result::PHYActive;

    out.stage = Stage::Snapshot;
    for (size_t i = 0; i < kRegisterCount; ++i) {
        if (!read(bus, kOffsets[i], out.initial[i]))
            return out.result = Result::ReadFailure;
        ++out.snapshotCount;
    }
    out.snapshotValid = true;
    out.stage = Stage::ArmRestore;
    if (!bus.armRestore(bus.owner, out.initial, kRegisterCount))
        return out.result = Result::ArmRestoreFailure;

    for (size_t i = 0; i < kRegisterCount; ++i) {
        out.stage = Stage::Write;
        // A failed callback could still have reached MMIO.
        out.touched = true;
        if (!bus.write32(bus.owner, kOffsets[i], kMask2x2)) {
            out.result = Result::WriteFailure;
            restore(bus, out);
            return out.result;
        }
        ++out.writtenCount;
        out.stage = Stage::Verify;
        if (!read(bus, kOffsets[i], out.programmed[i])) {
            out.result = Result::ReadFailure;
            restore(bus, out);
            return out.result;
        }
        if (out.programmed[i] != kMask2x2) {
            out.result = Result::ReadbackMismatch;
            restore(bus, out);
            return out.result;
        }
        ++out.verifiedCount;
    }
    if (!restore(bus, out))
        return out.result = Result::RestoreFailure;
    out.stage = Stage::Complete;
    return out.result = Result::CompleteRestored;
}

inline const char *stageName(Stage stage)
{
    switch (stage) {
    case Stage::None: return "not-started";
    case Stage::Preflight: return "preflight";
    case Stage::RTCCheck: return "rtc-check";
    case Stage::ResetCheck: return "reset-check";
    case Stage::ClockCheck: return "clock-check";
    case Stage::PHYInactiveCheck: return "phy-inactive-check";
    case Stage::Snapshot: return "snapshot";
    case Stage::ArmRestore: return "arm-restore";
    case Stage::Write: return "write-mask";
    case Stage::Verify: return "verify-mask";
    case Stage::Restore: return "restore";
    case Stage::VerifyRestore: return "verify-restore";
    case Stage::Complete: return "complete";
    }
    return "unknown-stage";
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::CompleteRestored: return "chainmasks-2x2-restored";
    case Result::InvalidBus: return "bus-unavailable";
    case Result::UnsupportedSilicon: return "unsupported-silicon";
    case Result::UnsupportedMask: return "requires-ar9287-eeprom-2x2";
    case Result::PrerequisitesMissing: return "prior-ini-tests-not-verified";
    case Result::WindowTooSmall: return "bar0-too-small";
    case Result::ReadFailure: return "register-read-failed";
    case Result::RTCNotAwake: return "rtc-not-awake";
    case Result::ResetActive: return "reset-active";
    case Result::HostResetActive: return "host-reset-active";
    case Result::SyncTimeoutFault: return "sync-timeout-fault";
    case Result::PLLNotReady: return "pll-clock-not-ready";
    case Result::PHYActive: return "phy-active-must-remain-disabled";
    case Result::ArmRestoreFailure: return "restore-arming-failed";
    case Result::WriteFailure: return "register-write-failed";
    case Result::ReadbackMismatch: return "write-readback-mismatch";
    case Result::RestoreFailure: return "register-restore-failed";
    }
    return "unknown-result";
}

} } // namespace Ath9k::AR9287ChainmaskTest
