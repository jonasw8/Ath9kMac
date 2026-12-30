#pragma once
#include <stdint.h>

// Thread-agnostic policy only. The macOS IOService owner remains responsible
// for serialization through its workloop/gate before IRQs are introduced.
namespace Ath9k {
enum class HWPhase : uint8_t {
    Detached, PCIReady, DiagnosticArmed, DiagnosticComplete,
    RFPrepared, Calibrated, PHYActive, RXRingReady, Receiving,
    RecoveryUncertain, Stopped, Associated
};

inline const char *phaseName(HWPhase p) {
    switch (p) {
    case HWPhase::Detached: return "detached";
    case HWPhase::PCIReady: return "pci-ready";
    case HWPhase::DiagnosticArmed: return "diagnostic-armed";
    case HWPhase::DiagnosticComplete: return "diagnostic-complete";
    case HWPhase::RFPrepared: return "rf-prepared";
    case HWPhase::Calibrated: return "calibrated";
    case HWPhase::PHYActive: return "phy-active";
    case HWPhase::RXRingReady: return "rx-ring-ready";
    case HWPhase::Receiving: return "receiving";
    case HWPhase::RecoveryUncertain: return "recovery-uncertain";
    case HWPhase::Stopped: return "stopped";
    case HWPhase::Associated: return "associated";
    }
    return "unknown";
}

class HardwareLifecycle {
    HWPhase phase_ = HWPhase::Detached;
public:
    HWPhase phase() const { return phase_; }
    bool attach() {
        if (phase_ != HWPhase::Detached) return false;
        phase_ = HWPhase::PCIReady;
        return true;
    }
    bool beginDiagnostic() {
        if (phase_ != HWPhase::PCIReady) return false;
        phase_ = HWPhase::DiagnosticArmed;
        return true;
    }
    bool endDiagnostic(bool fullyRestored) {
        if (phase_ != HWPhase::DiagnosticArmed) return false;
        phase_ = fullyRestored ? HWPhase::DiagnosticComplete : HWPhase::RecoveryUncertain;
        return fullyRestored;
    }
    void recoveryUncertain() { phase_ = HWPhase::RecoveryUncertain; }
    bool canWriteExperimental() const { return phase_ == HWPhase::DiagnosticArmed; }
    bool coldResetRequired() const { return phase_ == HWPhase::RecoveryUncertain; }
    bool stop() {
        // Never clear evidence of an uncertain hardware state by stopping.
        if (coldResetRequired()) return false;
        phase_ = HWPhase::Stopped;
        return true;
    }
    bool receive(bool rfAndAGCAndNF,bool phy,bool mapping,bool irq) {
        if(phase_==HWPhase::Detached||coldResetRequired()||!rfAndAGCAndNF||!phy||!mapping||!irq)return false;
        phase_=HWPhase::Receiving;return true;
    }
    bool associated(bool link) {
        if(phase_!=HWPhase::Receiving&&phase_!=HWPhase::Associated)return false;
        phase_=link?HWPhase::Associated:HWPhase::Receiving;return true;
    }
    bool resetVerified(bool reset,bool stopped) {
        if(coldResetRequired()||phase_!=HWPhase::Stopped||!reset||!stopped)return false;
        phase_=HWPhase::PCIReady;return true;
    }
};
} // namespace Ath9k
