#pragma once
#include <stdint.h>

// Portable AR9002/AR9287 initial calibration policy from Linux ar9002_calib.c.
// Plan and state verification ONLY.  No writes, interrupts or timers are
// issued here. AGC completion alone does not imply IQ/NF/PA calibration.
namespace Ath9k { namespace AR9002CalibrationPlan {
constexpr uint32_t kAGCControl = 0x9860U;
constexpr uint32_t kAGCCal = 0x00000001U;
constexpr uint32_t kAGCNF = 0x00000002U;
constexpr uint32_t kAGCFilterCal = 0x00010000U;
constexpr uint32_t kTimingCtrl4 = 0x9920U;
constexpr uint32_t kTimingDoCal = 0x00010000U; // see Linux AR_PHY_TIMING_CTRL4_DO_CAL
constexpr uint32_t kAGCPollTimeoutUs = 100000; // Linux AH_WAIT_TIMEOUT
constexpr uint32_t kPeriodicCalMaxTimeMs = 30000;

enum class Phase : uint8_t {
    Idle, AwaitingRFAndBoard, AGCPending, AGCComplete,
    PAAndNFPending, IQPending, Complete, Timeout, InvalidSequence
};
inline const char *phaseName(Phase p) {
    switch (p) {
    case Phase::Idle: return "idle";
    case Phase::AwaitingRFAndBoard: return "awaiting-rf-and-board";
    case Phase::AGCPending: return "agc-pending";
    case Phase::AGCComplete: return "agc-complete";
    case Phase::PAAndNFPending: return "pa-and-nf-pending";
    case Phase::IQPending: return "iq-pending";
    case Phase::Complete: return "complete";
    case Phase::Timeout: return "timeout";
    case Phase::InvalidSequence: return "invalid-sequence";
    }
    return "invalid";
}
struct Requirements {
    bool ar9287 = false;
    bool ht20 = false;
    uint16_t frequencyMHz = 0;
    bool rfModeSet = false;
    bool channelSet = false;
    bool boardValuesApplied = false;
    bool olcApplied = false;
    bool transmitMuted = true;
};
inline bool readyForCalibration(const Requirements &r) {
    return r.ar9287 && r.ht20 && r.frequencyMHz == 2412 &&
           r.rfModeSet && r.channelSet && r.boardValuesApplied &&
           r.olcApplied && r.transmitMuted;
}
constexpr uint32_t agcStartValue(uint32_t previous) {
    return previous | kAGCFilterCal | kAGCCal;
}
constexpr bool agcComplete(uint32_t agcControl) {
    return (agcControl & kAGCCal) == 0;
}
class Tracker {
    Phase phase_ = Phase::Idle;
public:
    Phase phase() const { return phase_; }
    bool prepare(const Requirements &r) {
        if (phase_ != Phase::Idle) return false;
        phase_ = readyForCalibration(r) ? Phase::AGCPending
                                       : Phase::AwaitingRFAndBoard;
        return phase_ == Phase::AGCPending;
    }
    bool agcPoll(uint32_t observed, uint32_t elapsedUs) {
        if (phase_ != Phase::AGCPending) { phase_ = Phase::InvalidSequence; return false; }
        if (agcComplete(observed)) { phase_ = Phase::AGCComplete; return true; }
        if (elapsedUs >= kAGCPollTimeoutUs) phase_ = Phase::Timeout;
        return false;
    }
    bool beginPAAndNF() {
        if (phase_ != Phase::AGCComplete) { phase_ = Phase::InvalidSequence; return false; }
        phase_ = Phase::PAAndNFPending; return true;
    }
    bool paAndNFCompleted(bool pa, bool nfLoaded, bool nfStarted) {
        if (phase_ != Phase::PAAndNFPending || !pa || !nfLoaded || !nfStarted)
            return false;
        phase_ = Phase::IQPending; return true;
    }
    bool iqCompleted(bool valid) {
        if (phase_ != Phase::IQPending || !valid) return false;
        phase_ = Phase::Complete; return true;
    }
    bool operational() const { return phase_ == Phase::Complete; }
};
static_assert(agcStartValue(0) == 0x10001U, "AR9287 initial AGC bits");
static_assert(agcComplete(0x10000U) && !agcComplete(0x10001U),
              "AGC polling requires CAL bit to clear");
} } // namespace Ath9k::AR9002CalibrationPlan
