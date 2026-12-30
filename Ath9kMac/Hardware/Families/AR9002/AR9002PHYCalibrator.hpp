#pragma once
#include "AR9002AGCExecutor.hpp"
#include "AR9002NoiseFloor.hpp"
#include "../../RX/AR9002RXPreflight.hpp"
#include <stdint.h>

// Conservative AR9002 (AR9287, 2 GHz HT20) PHY calibration execution.
// Source: linux ath9k/ar9002_calib.c, calib.c and ar9002_phy.h.
// Initial phase: AGC offset -> measured/filtered NF, with IQ deferred.
// Periodic IQ is a separate entry after a verified RX-only DMA path is active.
// The legacy run() remains a host-only synchronous model. A completed IQ
// sample does not establish filtered NF history, periodic scheduling or
// complete PA/regulatory setup.
// begin() requires TX/DMA muted. startIQOnRX() requires TX muted and live RX.
namespace Ath9k { namespace AR9002PHYCalibrator {
constexpr uint32_t kAGC = AR9002CalibrationPlan::kAGCControl; // 0x9860
constexpr uint32_t kNFStart = 0x00000002U;
constexpr uint32_t kNFEnable = 0x00008000U;
constexpr uint32_t kNFNoUpdate = 0x00020000U;
constexpr uint32_t kCalMode = 0x99f0U;
constexpr uint32_t kIQMode = 0U;
constexpr uint32_t kTiming4 = 0x9920U;
constexpr uint32_t kTiming4ChainStride = 0x1000U;
constexpr uint32_t kIQLogCountMask = 0x0000f000U;
constexpr uint32_t kIQLogCount = 10U;
constexpr uint32_t kDoCal = 0x00010000U;
constexpr uint32_t kIQEnable = 0x00000800U;
constexpr uint32_t kICoffMask = 0x000007e0U;
constexpr uint32_t kQCoffMask = 0x0000001fU;
constexpr uint32_t kMeas0 = 0x9c10U;
constexpr uint32_t kMeas1 = 0x9c14U;
constexpr uint32_t kMeas2 = 0x9c18U;
constexpr uint32_t kIQPollIntervalUs = 100U;
constexpr uint32_t kIQMaxPollUs = 500000U; // bounded boot-time test; Linux uses async 30 seconds
struct Bus {
    void *ctx = nullptr;
    bool (*read32)(void *, uint32_t, uint32_t *) = nullptr;
    bool (*write32)(void *, uint32_t, uint32_t) = nullptr;
    void (*delayUs)(void *, uint32_t) = nullptr;
    uint64_t (*monotonicMs)(void *) = nullptr;
};
struct Preconditions {
    bool ar9287HT20 = false;bool ht40=false;uint8_t rxMask=3;
    bool rfChannelBoardApplied = false;
    bool phyActiveConfirmed = false;
    bool txDisabled = false;
    bool pciBusMasterDisabled = false;
    bool explicitlyAuthorized = false;
    uint16_t frequencyMHz = 2412;
    uint32_t resetGeneration = 1;
    bool rxFramePathActive = false;
    bool rxOnlyDMAMappingVerified = false;
    bool operationalDMASerialized = false;
};
enum class Stage : uint8_t { Preconditions, AGC, NFStart, IQSetup, IQWait, IQMeasure, IQCorrect, NFWait, NFLoad, Complete };
enum class Result : uint8_t { Blocked, InvalidBus, ReadError, PoisonRead, WriteError, AGCTimeoutOrFailure, IQTimeout, InvalidIQData, IQAndNFStartedNotOperational, NFLoadTimeout, NFMeasurementTimeout, NFInvalid, ClockError, Cancelled, IQAndNFCompleteNotOperational, AGCNFCompleteIQDeferred, IQTimeoutRetryPending, Measuring };
// Best-effort, read-only evidence captured before IQ/PHY cleanup. These
// samples do not establish RF/NF readiness and do not authorize any write.
enum SnapshotIndex : uint8_t {
    SnapshotAGC, SnapshotPHYActive, SnapshotCalMode, SnapshotCCA0, SnapshotCCA1,
    SnapshotADCCTL, SnapshotPLL, SnapshotSleepClock, SnapshotSynth,
    SnapshotRXMask, SnapshotCALMask, SnapshotPHYMode, SnapshotDiagSW,
    SnapshotPHYTest, SnapshotADCSerial,
    SnapshotPowerI0, SnapshotPowerQ0, SnapshotIQCorr0,
    SnapshotPowerI1, SnapshotPowerQ1, SnapshotIQCorr1, kSnapshotCount
};
constexpr uint32_t kSnapshotOffsets[kSnapshotCount] = {
    kAGC, 0x981cU, kCalMode, AR9002NoiseFloor::kCCA0, AR9002NoiseFloor::kCCA1,
    0x982cU, 0x7014U, 0x7048U, 0x9874U, 0x99a4U, 0xa39cU, 0xa200U,
    0x8048U, 0x9800U, 0x9830U,
    kMeas0, kMeas1, kMeas2,
    kMeas0+kTiming4ChainStride, kMeas1+kTiming4ChainStride, kMeas2+kTiming4ChainStride
};
static_assert(kSnapshotCount<=32,"IQ snapshot validity bitmap");
struct Snapshot {
    uint32_t validMask = 0;
    uint32_t elapsedMs = 0;
    uint32_t values[kSnapshotCount] = {};
};
struct Report {
    Stage stage = Stage::Preconditions;
    Result result = Result::Blocked;
    bool failureValid = false;
    uint32_t failureOffset = 0;
    uint32_t lastOffset = 0;
    bool agcCompleted = false;
    uint32_t agcPolls = 0;
    bool nfStarted = false;  // Trigger issued; nfComplete validates measurements
    bool nfLoaded = false;
    bool nfMaxCCAProgrammed = false;
    bool nfComplete = false;
    int16_t nfMeasured[2] = {};
    int16_t nfFiltered[2] = {},nfExtensionFiltered[2]={};
    uint32_t nfRaw[2] = {};
    uint32_t nfSamples = 0;
    bool cleanupFailed = false;
    uint32_t iqElapsedMs = 0;
    uint32_t iqLastRaw = 0;
    bool iqCompleted = false;
    bool iqValid = false; // last successfully applied two-chain coefficients
    bool iqRetryPending = false;
    uint32_t iqCompletions = 0, iqTimeouts = 0;
    uint64_t iqLastCompleteMs = 0;
    bool iqDeferredUntilRX = false;
    bool iqTriggerAttempted = false;
    uint32_t iqPolls = 0;
    uint8_t correctedChains = 0;
    bool resetRequired = false;
    Snapshot snapshot;
};
inline const char *stageName(Stage s) {
    switch(s) {
    case Stage::Preconditions: return "preconditions";
    case Stage::AGC: return "agc";
    case Stage::NFStart: return "nf-start";
    case Stage::IQSetup: return "iq-setup";
    case Stage::IQWait: return "iq-wait";
    case Stage::IQMeasure: return "iq-measure";
    case Stage::IQCorrect: return "iq-correction";
    case Stage::NFWait: return "nf-wait";
    case Stage::NFLoad: return "nf-filtered-load";
    case Stage::Complete: return "complete";
    }
    return "unknown";
}
inline const char *resultName(Result r) {
    switch(r) {
    case Result::Blocked: return "blocked";
    case Result::Measuring: return "measurement-in-progress";
    case Result::InvalidBus: return "invalid-bus";
    case Result::ReadError: return "read-failure";
    case Result::PoisonRead: return "poison-read";
    case Result::WriteError: return "write-failure";
    case Result::AGCTimeoutOrFailure: return "agc-failure";
    case Result::IQTimeout: return "iq-timeout";
    case Result::IQTimeoutRetryPending: return "iq-timeout-retry-pending";
    case Result::InvalidIQData: return "invalid-iq-measurements";
    case Result::IQAndNFStartedNotOperational: return "agc-iq-done-nf-started-not-operational";
    case Result::IQAndNFCompleteNotOperational: return "agc-iq-nf-validated-not-operational";
    case Result::NFLoadTimeout: return "nf-load-timeout";
    case Result::NFMeasurementTimeout: return "nf-measurement-timeout";
    case Result::NFInvalid: return "nf-measurement-out-of-range";
    case Result::ClockError: return "monotonic-clock-failure";
    case Result::Cancelled: return "calibration-cancelled";
    case Result::AGCNFCompleteIQDeferred: return "agc-nf-ready-iq-deferred-until-rx";
    }
    return "unknown";
}
inline bool read(const Bus &bus, uint32_t off, uint32_t &v, Report &r) {
    r.lastOffset = off;
    if (!bus.read32(bus.ctx, off, &v)) {
        r.failureValid = true; r.failureOffset = off; r.result = Result::ReadError; return false;
    }
    if (AR9002RXPreflight::suspicious(v)) {
        r.failureValid = true; r.failureOffset = off; r.result = Result::PoisonRead; return false;
    }
    return true;
}
inline bool write(const Bus &bus, uint32_t off, uint32_t value, Report &r) {
    r.lastOffset = off;
    r.resetRequired = true;
    if (!bus.write32(bus.ctx, off, value)) {
        r.failureValid = true; r.failureOffset = off; r.result = Result::WriteError; return false;
    }
    return true;
}
inline bool update(const Bus &bus, uint32_t off, uint32_t mask, uint32_t bits, Report &r) {
    uint32_t previous = 0;
    return read(bus, off, previous, r) && write(bus, off, (previous & ~mask) | (bits & mask), r);
}
inline void captureSnapshot(const Bus &bus, Report &r) {
    r.snapshot = Snapshot();
    r.snapshot.elapsedMs = r.iqElapsedMs;
    if (!bus.ctx || !bus.read32) return;
    for (uint32_t i=0;i<kSnapshotCount;++i) {
        uint32_t value=0;
        if (bus.read32(bus.ctx,kSnapshotOffsets[i],&value) &&
            !AR9002RXPreflight::suspicious(value)) {
            r.snapshot.values[i]=value;
            r.snapshot.validMask |= 1U << i;
        }
    }
}

// Calculate Linux ath9k/ar9002_calib.c ar9002_hw_iqcalibrate coefficients.
struct IQCoefficients { uint32_t icoff = 0; uint32_t qcoff = 0; bool valid = false; };
inline IQCoefficients calculateIQ(uint32_t powerI, uint32_t powerQ, int32_t corr) {
    IQCoefficients c;
    const uint32_t iDen = (powerI / 2U + powerQ / 2U) / 128U;
    const uint32_t qDen = powerQ / 64U;
    if (!powerQ || !iDen || !qDen) return c;
    const uint32_t magnitude = corr < 0 ? static_cast<uint32_t>(-static_cast<int64_t>(corr)) : static_cast<uint32_t>(corr);
    uint32_t icoff = magnitude / iDen;
    const int64_t qRaw = static_cast<int64_t>(powerI / qDen) - 64;
    icoff &= 0x3fU;
    if (corr >= 0) icoff = (0x40U - icoff) & 0x3fU;
    const int64_t clampedQ = qRaw > 15 ? 15 : (qRaw < -16 ? -16 : qRaw);
    c.icoff = icoff;
    c.qcoff = static_cast<uint32_t>(clampedQ) & 0x1fU;
    c.valid = true;
    return c;
}
inline Result run(const Bus &bus, const Preconditions &pre, Report &r) {
    r = Report();
    if (!pre.ar9287HT20 || !pre.rfChannelBoardApplied || !pre.phyActiveConfirmed ||
        !pre.txDisabled || !pre.pciBusMasterDisabled || !pre.explicitlyAuthorized)
        return r.result;
    if (!bus.ctx || !bus.read32 || !bus.write32 || !bus.delayUs)
        return r.result = Result::InvalidBus;
    r.stage = Stage::AGC;
    AR9002AGCExecutor::Bus agcBus{bus.ctx, bus.read32, bus.write32, bus.delayUs};
    AR9002AGCExecutor::Preconditions agcPre;
    agcPre.fullRFAndBoard = agcPre.synthAndPHYConfigured =
        agcPre.txMuted = agcPre.busMasterDisabled = agcPre.userAuthorized = true;
    AR9002AGCExecutor::Report agc;
    const auto agcResult = AR9002AGCExecutor::run(agcBus, agcPre, agc);
    r.agcPolls = agc.polls;
    r.resetRequired = agc.wrote;
    if (agcResult != AR9002AGCExecutor::Result::AGCCompleteOnly) {
        r.failureValid = true; r.failureOffset = kAGC;
        return r.result = Result::AGCTimeoutOrFailure;
    }
    r.agcCompleted = true;

    // Linux ath9k_hw_start_nfcal(update=true).  NF is ASYNCHRONOUS,
    // and needs a separate history/limits and loadnf path to be validated.
    r.stage = Stage::NFStart;
    uint32_t old = 0;
    if (!read(bus, kAGC, old, r)) return r.result;
    const uint32_t nfValue = (old | kNFEnable | kNFStart) & ~kNFNoUpdate;
    if (!write(bus, kAGC, nfValue, r)) return r.result;
    r.nfStarted = true;

    // The AR9287 HT20 uses single-sample IQ mismatch calibration.
    // It does not require ADC gain/DC periodic calibration in HT20.
    r.stage = Stage::IQSetup;
    if (!write(bus, kCalMode, kIQMode, r)) return r.result;
    if (!update(bus, kTiming4, kIQLogCountMask, kIQLogCount << 12, r)) return r.result;
    if (!update(bus, kTiming4, kDoCal, kDoCal, r)) return r.result;
    r.stage = Stage::IQWait;
    bool complete = false;
    for (uint32_t elapsed = 0; elapsed < kIQMaxPollUs; elapsed += kIQPollIntervalUs) {
        uint32_t value = 0;
        if (!read(bus, kTiming4, value, r)) return r.result;
        ++r.iqPolls;
        if (!(value & kDoCal)) { complete = true; break; }
        bus.delayUs(bus.ctx, kIQPollIntervalUs);
    }
    if (!complete) {
        r.failureValid = true; r.failureOffset = kTiming4;
        // Attempt to stop the IQ trigger; a subsequent cold reset remains required.
        uint32_t t = 0;
        if (read(bus, kTiming4, t, r)) (void)write(bus, kTiming4, t & ~kDoCal, r);
        return r.result = Result::IQTimeout;
    }
    for (uint32_t chain = 0; chain < (pre.rxMask==1?1U:2U); ++chain) {
        const uint32_t delta = chain * kTiming4ChainStride;
        uint32_t pI = 0, pQ = 0, corr = 0;
        r.stage = Stage::IQMeasure;
        if (!read(bus, kMeas0 + delta, pI, r) ||
            !read(bus, kMeas1 + delta, pQ, r) ||
            !read(bus, kMeas2 + delta, corr, r)) return r.result;
        const IQCoefficients coefficients = calculateIQ(pI, pQ, static_cast<int32_t>(corr));
        if (!coefficients.valid) {
            r.failureValid = true; r.failureOffset = kMeas0 + delta;
            return r.result = Result::InvalidIQData;
        }
        r.stage = Stage::IQCorrect;
        const uint32_t fields = kICoffMask | kQCoffMask;
        const uint32_t newBits = (coefficients.icoff << 5) | coefficients.qcoff;
        if (!update(bus, kTiming4 + delta, fields, newBits, r)) return r.result;
        ++r.correctedChains;
    }
    if (!update(bus, kTiming4, kIQEnable, kIQEnable, r)) return r.result;
    r.iqCompleted = true;
    r.stage = Stage::Complete;
    return r.result = Result::IQAndNFStartedNotOperational;
}


// Periodic IQ engine, mirroring ar9002_hw_per_calibration(): the caller
// initiates calibration once, and calls poll() from a timed workloop callback.
// Unlike run() (legacy HOST test), this code never busy-waits on DO_CAL.
// The PHY must stay active while pending, and must be shut off by the OWNER
// on success, timeout, stop, or a failed timer scheduling operation.
constexpr uint32_t kAsyncIQMaxMs = 30000U;
constexpr uint32_t kAsyncIQTickMs = 20U;
enum class AsyncResult : uint8_t { Blocked, Pending, Complete, Timeout, Failed, RetryLater };
struct AsyncSession {
    bool ht40=false;uint8_t rxMask=3;
    Report report;
    AR9002NoiseFloor::History nfHistory;
    bool pending = false;
    uint32_t elapsedMs = 0;
    uint64_t startedMs = 0;
    uint64_t lastMs = 0;
    uint64_t deadlineMs = 0;
};
inline void stopIQ(const Bus &bus, Report &r) {
    if (!r.iqTriggerAttempted) return;
    // Keep the primary diagnosis even if best-effort cleanup fails.
    uint32_t raw = 0;
    if (!bus.read32(bus.ctx,kTiming4,&raw) || AR9002RXPreflight::suspicious(raw) ||
        !bus.write32(bus.ctx,kTiming4,raw & ~kDoCal) ||
        !bus.read32(bus.ctx,kTiming4,&raw) || AR9002RXPreflight::suspicious(raw) ||
        (raw&kDoCal)) {r.cleanupFailed=true;r.iqValid=false;}
}
inline AsyncResult failAsync(const Bus &bus, AsyncSession &s, Result result,
                             uint32_t offset, AsyncResult progress = AsyncResult::Failed) {
    s.report.result = result; s.report.failureValid = true; s.report.failureOffset = offset;
    s.report.iqValid=false;
    captureSnapshot(bus,s.report);
    stopIQ(bus,s.report);
    s.pending = false;
    return progress;
}
inline Result nfError(AR9002NoiseFloor::Result r) {
    if (r == AR9002NoiseFloor::Result::LoadTimeout) return Result::NFLoadTimeout;
    if (r == AR9002NoiseFloor::Result::ReadFailure) return Result::ReadError;
    if (r == AR9002NoiseFloor::Result::InvalidInput) return Result::NFInvalid;
    return Result::WriteError;
}
inline AsyncResult begin(const Bus &bus, const Preconditions &pre, AsyncSession &session) {
    session = AsyncSession();
    Report &r = session.report;
    if (!pre.ar9287HT20 || !pre.rfChannelBoardApplied || !pre.phyActiveConfirmed ||
        !pre.txDisabled || !pre.pciBusMasterDisabled || !pre.explicitlyAuthorized ||
        !bus.ctx || !bus.read32 || !bus.write32 || !bus.delayUs || !bus.monotonicMs ||
        !pre.resetGeneration || pre.frequencyMHz < 2412 || pre.frequencyMHz > 2472 ||
        (pre.frequencyMHz - 2412) % 5 != 0) return AsyncResult::Blocked;
    session.startedMs = session.lastMs = bus.monotonicMs(bus.ctx);
    if (session.startedMs > UINT64_MAX - kAsyncIQMaxMs) {r.result = Result::ClockError; return AsyncResult::Failed;}
    session.deadlineMs = session.startedMs + kAsyncIQMaxMs;
    if(pre.rxMask!=1&&pre.rxMask!=3)return AsyncResult::Blocked;
    session.rxMask=pre.rxMask;session.ht40=pre.ht40;session.nfHistory.reset(pre.frequencyMHz,pre.resetGeneration);
    r.stage = Stage::AGC;
    const AR9002AGCExecutor::Bus ab{bus.ctx,bus.read32,bus.write32,bus.delayUs};
    AR9002AGCExecutor::Preconditions ap;
    ap.fullRFAndBoard=ap.synthAndPHYConfigured=ap.txMuted=
       ap.busMasterDisabled=ap.userAuthorized=true;
    AR9002AGCExecutor::Report ar;
    const auto status = AR9002AGCExecutor::run(ab,ap,ar);
    r.agcPolls=ar.polls; r.resetRequired=ar.wrote;
    if (status!=AR9002AGCExecutor::Result::AGCCompleteOnly) {
        r.failureValid=true; r.failureOffset=kAGC; r.result=Result::AGCTimeoutOrFailure;
        return AsyncResult::Failed;
    }
    r.agcCompleted=true; r.stage=Stage::NFStart;
    const AR9002NoiseFloor::Bus nb{bus.ctx,bus.read32,bus.write32,bus.delayUs,pre.ht40,r.nfExtensionFiltered,pre.rxMask};
    AR9002NoiseFloor::Report nr;
    const auto nf=AR9002NoiseFloor::loadAndStart(nb,true,AR9002NoiseFloor::kFallbackNominalDbm,nr);
    r.nfLoaded=nr.loaded; r.nfMaxCCAProgrammed=nr.maxCCAProgrammed; r.nfStarted=nr.started;
    if (nf!=AR9002NoiseFloor::Result::OK) {
        r.failureValid=true; r.failureOffset=nr.failureOffset; r.result=nfError(nf);
        return AsyncResult::Failed;
    }
    // Linux does not wait for periodic IQ completion before starting RX.
    // This pre-RX owner deliberately keeps RX_ABORT/RX_DIS asserted.
    r.iqDeferredUntilRX=true;
    r.stage=Stage::NFWait; session.pending=true; r.result=Result::Measuring;
    captureSnapshot(bus,r);
    return AsyncResult::Pending;
}
inline AsyncResult poll(const Bus &bus, AsyncSession &s,bool retryIQTimeout=false) {
    Report &r=s.report;
    if (!s.pending || !bus.ctx || !bus.read32 || !bus.write32 || !bus.monotonicMs)
        return AsyncResult::Blocked;
    const uint64_t now=bus.monotonicMs(bus.ctx);
    if (now < s.lastMs) return failAsync(bus,s,Result::ClockError,kTiming4);
    s.lastMs=now;
    const uint64_t elapsed=now-s.startedMs;
    s.elapsedMs=r.iqElapsedMs=elapsed > UINT32_MAX ? UINT32_MAX : uint32_t(elapsed);
    if (!r.iqDeferredUntilRX && !r.iqCompleted) {
        r.stage=Stage::IQWait;
        uint32_t raw=0;
        if (!read(bus,kTiming4,raw,r)) return failAsync(bus,s,r.result,r.failureOffset);
        r.iqLastRaw=raw; ++r.iqPolls;
        if ((r.iqPolls%50U)==0U || !(raw&kDoCal)) captureSnapshot(bus,r);
        // Like Linux per_calibration(), observe completion before judging
        // the wall-clock deadline; a delayed timer must not lose a sample.
        if ((raw&kDoCal) && now>=s.deadlineMs) {
            ++r.iqTimeouts;
            if (retryIQTimeout && r.agcCompleted && r.nfComplete &&
                !r.failureValid && !r.cleanupFailed) {
                captureSnapshot(bus,r);stopIQ(bus,r);s.pending=false;
                if (r.cleanupFailed) return failAsync(bus,s,Result::WriteError,kTiming4);
                r.iqRetryPending=true;r.result=Result::IQTimeoutRetryPending;
                return AsyncResult::RetryLater;
            }
            return failAsync(bus,s,Result::IQTimeout,kTiming4,AsyncResult::Timeout);
        }
        if (!(raw&kDoCal)) {
            for (unsigned chain=0;chain<(s.rxMask==1?1U:2U);++chain) {
                const uint32_t delta=chain*kTiming4ChainStride;
                uint32_t pI=0,pQ=0,corr=0; r.stage=Stage::IQMeasure;
                if (!read(bus,kMeas0+delta,pI,r) || !read(bus,kMeas1+delta,pQ,r) ||
                    !read(bus,kMeas2+delta,corr,r)) return failAsync(bus,s,r.result,r.failureOffset);
                const auto coeff=calculateIQ(pI,pQ,static_cast<int32_t>(corr));
                if (!coeff.valid) return failAsync(bus,s,Result::InvalidIQData,kMeas0+delta);
                r.stage=Stage::IQCorrect;
                if (!update(bus,kTiming4+delta,kICoffMask|kQCoffMask,(coeff.icoff<<5)|coeff.qcoff,r))
                    return failAsync(bus,s,r.result,r.failureOffset);
                ++r.correctedChains;
            }
            if (!update(bus,kTiming4,kIQEnable,kIQEnable,r)) return failAsync(bus,s,r.result,r.failureOffset);
            r.iqCompleted=r.iqValid=true;r.iqRetryPending=false;
            ++r.iqCompletions;r.iqLastCompleteMs=now;
        }
    }
    if (!r.nfComplete) {
        if (now>=s.deadlineMs)
            return failAsync(bus,s,Result::NFMeasurementTimeout,kAGC,AsyncResult::Timeout);
        if (r.iqCompleted || r.iqDeferredUntilRX) r.stage=Stage::NFWait;
        const AR9002NoiseFloor::Bus nb{bus.ctx,bus.read32,bus.write32,bus.delayUs,s.ht40,r.nfExtensionFiltered,s.rxMask};
        uint32_t failed=0;
        const auto measured=AR9002NoiseFloor::collect(nb,s.nfHistory,r.nfMeasured,r.nfRaw,failed);
        if (measured==AR9002NoiseFloor::Measurement::ReadFailure) return failAsync(bus,s,Result::ReadError,failed);
        if (measured==AR9002NoiseFloor::Measurement::OutOfRange) return failAsync(bus,s,Result::NFInvalid,failed);
        if (measured==AR9002NoiseFloor::Measurement::Complete) {
            r.nfSamples=s.nfHistory.count;
            for (unsigned i=0;i<2;++i){r.nfFiltered[i]=s.nfHistory.median(i);if(s.ht40)r.nfExtensionFiltered[i]=s.nfHistory.median(i+2);}
            AR9002NoiseFloor::Report nr;
            r.stage=Stage::NFLoad;
            const auto loaded=AR9002NoiseFloor::loadAndStartFiltered(nb,true,r.nfFiltered,nr);
            if (loaded!=AR9002NoiseFloor::Result::OK) return failAsync(bus,s,nfError(loaded),nr.failureOffset);
            r.nfComplete=s.nfHistory.ready(s.nfHistory.frequencyMHz,s.nfHistory.resetGeneration);
        }
    }
    if ((!r.iqCompleted && !r.iqDeferredUntilRX) || !r.nfComplete) return AsyncResult::Pending;
    captureSnapshot(bus,r);
    r.result=r.iqDeferredUntilRX ? Result::AGCNFCompleteIQDeferred : Result::IQAndNFCompleteNotOperational;
    r.stage=Stage::Complete; s.pending=false;
    return AsyncResult::Complete;
}
// Live RX owner entry: requires live PHY/RX, a verified RX-only DMA lease
// and the initial AGC/NF history from this exact channel/reset generation.
// The macOS passive RX owner calls this after a verified DONE/FCS-valid frame.
inline AsyncResult startIQOnRX(const Bus &bus, const Preconditions &pre, AsyncSession &s) {
    Report &r=s.report;
    if (s.pending || !(r.iqDeferredUntilRX || r.iqValid || r.iqRetryPending) ||
        !r.agcCompleted || !r.nfComplete ||
        r.failureValid || r.cleanupFailed || !pre.ar9287HT20 || !pre.rfChannelBoardApplied ||
        !pre.phyActiveConfirmed || !(pre.txDisabled||pre.operationalDMASerialized) || !pre.explicitlyAuthorized ||
        !pre.rxFramePathActive || !pre.rxOnlyDMAMappingVerified ||
        !s.nfHistory.ready(pre.frequencyMHz,pre.resetGeneration) ||
        !bus.ctx || !bus.read32 || !bus.write32 || !bus.monotonicMs) return AsyncResult::Blocked;
    uint32_t diag=0,phy=0,agc=0;
    if (!read(bus,0x8048U,diag,r) || !read(bus,0x981cU,phy,r) ||
        !read(bus,kAGC,agc,r)) return AsyncResult::Failed;
    if ((diag&0x02000020U) || !(phy&1U) || (agc&kNFStart)) return AsyncResult::Blocked;
    const uint64_t now=bus.monotonicMs(bus.ctx);
    if (now<s.lastMs || now>UINT64_MAX-kAsyncIQMaxMs) {
        r.result=Result::ClockError;return AsyncResult::Failed;
    }
    s.startedMs=s.lastMs=now;s.deadlineMs=now+kAsyncIQMaxMs;
    s.elapsedMs=r.iqElapsedMs=0;r.iqPolls=0;r.stage=Stage::IQSetup;
    r.iqCompleted=false;r.correctedChains=0;r.iqTriggerAttempted=false;
    if (!update(bus,kTiming4,kIQLogCountMask,kIQLogCount<<12,r) ||
        !write(bus,kCalMode,kIQMode,r)) return AsyncResult::Failed;
    r.iqTriggerAttempted=true; // callback can change hardware even on failure
    if (!update(bus,kTiming4,kDoCal,kDoCal,r)) return failAsync(bus,s,r.result,r.failureOffset);
    r.iqDeferredUntilRX=false;r.iqRetryPending=false;r.result=Result::Measuring;r.stage=Stage::IQWait;
    s.pending=true;captureSnapshot(bus,r);return AsyncResult::Pending;
}
inline void abort(const Bus &bus, AsyncSession &s) {
    if (!s.pending) return;
    captureSnapshot(bus,s.report); stopIQ(bus,s.report);
    s.report.result=Result::Cancelled; s.pending=false;
}

} }
