#include <cassert>
#include <initializer_list>
#include <cstddef>
#include <initializer_list>
#include "AR9287Fixtures.hpp"
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287IntegratedINI.hpp"
namespace I = Ath9k::AR9287IntegratedINI;
static I::Workspace workspace;
namespace B = Ath9k::AR9287BoardValues;
namespace A = Ath9k::AR9287AnalogPlan;
struct Mock {
    uint32_t reg[16384] = {};
    size_t writes = 0;
    size_t failAt = 0;
    uint32_t failPDADC = 0;
    uint32_t activeOn = 0;
    uint32_t activeOff = 0;
    uint32_t wait = 0;
    uint64_t nowMs = 1000;
    uint32_t pllStamp = 0, derivedStamp = 0;
    static uint64_t now(void *ctx) {return static_cast<Mock *>(ctx)->nowMs;}
    bool agcStuck = false;
    bool iqStuck = false;
    bool failPhyOff = false;
    bool failPhyEnableAfterWrite = false;
    static bool read(void *ctx, uint32_t off, uint32_t *out) {
        Mock &m = *static_cast<Mock *>(ctx);
        if ((off & 3) || off / 4 >= 16384) return false;
        *out = m.reg[off / 4];
        if (off == Ath9k::AR9002CalibrationPlan::kAGCControl &&
            (*out & Ath9k::AR9002CalibrationPlan::kAGCCal) && !m.agcStuck) {
            *out &= ~Ath9k::AR9002CalibrationPlan::kAGCCal;
            m.reg[off/4] = *out;
        }
        if (off == Ath9k::AR9002NoiseFloor::kAGC &&
            (*out & Ath9k::AR9002NoiseFloor::kNF) &&
            true) {
            *out &= ~Ath9k::AR9002NoiseFloor::kNF;
            m.reg[off/4] = *out;
        }
        if (off == Ath9k::AR9002PHYCalibrator::kTiming4 &&
            (*out & Ath9k::AR9002PHYCalibrator::kDoCal) && !m.iqStuck) {
            *out &= ~Ath9k::AR9002PHYCalibrator::kDoCal;
            m.reg[off/4] = *out;
        }
        return true;
    }
    static bool write(void *ctx, uint32_t off, uint32_t value) {
        Mock &m = *static_cast<Mock *>(ctx);
        ++m.writes;
        if (m.failAt && m.writes == m.failAt) return false;
        if (m.failPDADC && off == m.failPDADC) return false;
        if (m.failPhyOff && off == Ath9k::AR9287ChannelPlan::kPHYActive && value == 0 && m.activeOn) return false;
        if ((off & 3) || off / 4 >= 16384) return false;
        if (off == Ath9k::AR9287ChannelPlan::kPHYActive) {
            if (value == 1) ++m.activeOn;
            if (value == 0) ++m.activeOff;
        }
        m.reg[off/4] = value;
        if (off == Ath9k::AR9002Reset::kRTCPLLControl) m.pllStamp=m.wait;
        if (off == Ath9k::AR9002PLL::kRTCSleepClock) m.derivedStamp=m.wait;
        if (off == Ath9k::AR9002NoiseFloor::kAGC && (value & Ath9k::AR9002NoiseFloor::kEnableNF)) {
            const uint32_t measured=(uint32_t(-112)&0x1ffU)<<20;
            for (uint32_t cca : {Ath9k::AR9002NoiseFloor::kCCA0,Ath9k::AR9002NoiseFloor::kCCA1})
                m.reg[cca/4]=(m.reg[cca/4]&~0x1ff00000U)|measured;
        }
        if (m.failPhyEnableAfterWrite &&
            off == Ath9k::AR9287ChannelPlan::kPHYActive && value == 1)
            return false; // register changed despite callback failure
        return true;
    }
    static void delay(void *ctx, uint32_t us) {
        static_cast<Mock *>(ctx)->wait += us;
    }
};
static I::Preconditions pre(bool phy = false) {
    I::Preconditions p;
    p.ar9287Revision11 = p.eepromValidated = p.rtcOn =
        p.resetVerified = p.pllDiagnosticVerified = p.pciMemoryOnly =
        p.rxAndTxMuted = p.authorizedINI = true;
    p.authorizedPHYProbe = phy;
    p.txMask = p.rxMask = 3;
    p.barLength = 65536;
    p.macRevision = 1;
    return p;
}
int main() {
    Mock m;
    m.reg[Ath9k::AR9002Reset::kRTCStatus / 4] =
        Ath9k::AR9002Reset::kRTCStatusOn;
    I::Bus bus{&m, Mock::read, Mock::write, Mock::delay, Mock::now};
    I::Report r;
    auto modal=calibratedBoard();
    B::Plan preparedBoard;
    A::Plan preparedAnalog;
    assert(B::prepare(modal, preparedBoard) == B::Result::OK);
    assert(preparedBoard.count == 16);
    assert(A::prepare(modal, true, preparedAnalog) && preparedAnalog.count == 4);
    assert(I::run(bus, pre(), modal, r,workspace) ==
           I::Result::INIProgrammedNoPHY);
    assert(r.digitalBoardWrites == 16 && r.analogWrites == 4);
    for(unsigned tx : {1U,3U})for(unsigned rx : {1U,3U}){
        auto one=modal;auto params=pre();
        one.txMask=params.txMask=uint8_t(tx);one.rxMask=params.rxMask=uint8_t(rx);
        assert(I::run(bus,params,one,r,workspace)==I::Result::INIProgrammedNoPHY);
        assert(m.reg[0x99a4/4]==rx&&m.reg[0xa39c/4]==rx&&m.reg[0x832c/4]==tx);
        params.txMask=2;
        assert(I::run(bus,params,one,r,workspace)!=I::Result::INIProgrammedNoPHY);
    }
    // Initial AGC/NF preparation defers IQ; it does not assert full calibration.
    Mock calibrated;
    calibrated.reg[Ath9k::AR9002Reset::kRTCStatus/4] = Ath9k::AR9002Reset::kRTCStatusOn;
    for (unsigned chain=0; chain<2; ++chain) {
        const unsigned shift=0x1000U*chain;
        calibrated.reg[(Ath9k::AR9002PHYCalibrator::kMeas0+shift)/4]=16384;
        calibrated.reg[(Ath9k::AR9002PHYCalibrator::kMeas1+shift)/4]=16384;
        calibrated.reg[(Ath9k::AR9002PHYCalibrator::kMeas2+shift)/4]=128;
    }
    I::Preconditions deepPre=pre(true);
    deepPre.authorizedDeepCalibration=true;
    I::Bus calibBus{&calibrated, Mock::read, Mock::write, Mock::delay, Mock::now};
    assert(I::run(calibBus, deepPre, modal, r,workspace) ==
           I::Result::PHYCalibrationPending);
    assert(calibrated.reg[Ath9k::AR9287ChannelPlan::kPHYActive/4] == 1);
    for (unsigned i=0;i<4;++i) {
        calibrated.nowMs+=20;
        assert(I::pollCalibration(calibBus,r)==I::Result::PHYCalibrationPending);
    }
    calibrated.nowMs+=20;
    assert(I::pollCalibration(calibBus,r)==I::Result::PreRXReadyIQDeferred);
    assert(r.preRXPreparationPassed && !r.preparationPassed && r.nfComplete && r.asyncIQ.report.nfSamples==5);
    assert(r.pllSettled && calibrated.derivedStamp-calibrated.pllStamp>=100);
    assert(r.rfChannelPrepared && r.powerApplied && r.deltaSlopeApplied && r.macTimingApplied);
    assert(r.agcCompleted && r.nfStarted && !r.iqCompleted &&
           r.iqChainsCorrected==0 && r.phyActiveConfirmed && r.phyOffConfirmed);
    assert(!r.failureValid && r.failedOffset==0 && r.initialPHYOffConfirmed);
    assert(calibrated.reg[Ath9k::AR9287ChannelPlan::kPHYActive/4]==0);
    // Only an explicitly preallocated RX owner may retain the prepared PHY.
    Mock handoff;
    handoff.reg[Ath9k::AR9002Reset::kRTCStatus/4]=Ath9k::AR9002Reset::kRTCStatusOn;
    I::Bus handoffBus{&handoff,Mock::read,Mock::write,Mock::delay,Mock::now};
    auto livePre=deepPre;livePre.retainPHYForRX=true;
    assert(I::run(handoffBus,livePre,modal,r,workspace)==I::Result::PHYCalibrationPending);
    for (unsigned i=0;i<5;++i) {handoff.nowMs+=20;(void)I::pollCalibration(handoffBus,r);}
    assert(r.result==I::Result::PreRXReadyPHYActive && r.preRXPreparationPassed);
    assert(r.retainPHYForRX && !r.phyOffAttempted && !r.phyOffConfirmed);
    assert(handoff.reg[Ath9k::AR9287ChannelPlan::kPHYActive/4]==1);
    assert(!r.preparationPassed && !r.iqCompleted); // IQ still belongs after RX
    assert(I::phyOff(handoffBus,r) && r.phyOffConfirmed); // failed handoff/unload cleanup
    Mock handoffTimeout;
    handoffTimeout.reg[Ath9k::AR9002Reset::kRTCStatus/4]=Ath9k::AR9002Reset::kRTCStatusOn;
    I::Bus timeoutBus{&handoffTimeout,Mock::read,Mock::write,Mock::delay,Mock::now};
    assert(I::run(timeoutBus,livePre,modal,r,workspace)==I::Result::PHYCalibrationPending);
    handoffTimeout.nowMs+=30000;
    assert(I::pollCalibration(timeoutBus,r)==I::Result::PHYCalibrationFailure);
    assert(r.phyOffConfirmed && !r.preRXPreparationPassed); // opt-in cannot retain on failure
    // Preserve evidence from the active PHY before timeout cleanup turns it off.
    Mock stuckIQ;
    stuckIQ.iqStuck = true;
    stuckIQ.reg[Ath9k::AR9002Reset::kRTCStatus/4] = Ath9k::AR9002Reset::kRTCStatusOn;
    I::Bus stuckBus{&stuckIQ, Mock::read, Mock::write, Mock::delay, Mock::now};
    assert(I::run(stuckBus, deepPre, modal, r,workspace)==I::Result::PHYCalibrationPending);
    stuckIQ.nowMs+=30000;
    assert(I::pollCalibration(stuckBus,r)==I::Result::PHYCalibrationFailure);
    assert(r.phyOffConfirmed && !r.iqCompleted && r.iqElapsedMs==30000);
    assert(r.asyncIQ.report.nfMaxCCAProgrammed);
    assert(r.asyncIQ.report.snapshot.elapsedMs==30000);
    assert(r.asyncIQ.report.snapshot.values[Ath9k::AR9002PHYCalibrator::SnapshotPHYActive]==1);
    assert(stuckIQ.reg[Ath9k::AR9287ChannelPlan::kPHYActive/4]==0);
    assert(!r.asyncIQ.report.iqTriggerAttempted && r.asyncIQ.report.iqDeferredUntilRX);
    assert(r.asyncIQ.report.result==Ath9k::AR9002PHYCalibrator::Result::NFMeasurementTimeout);
    assert(!(stuckIQ.reg[Ath9k::AR9002PHYCalibrator::kTiming4/4]&Ath9k::AR9002PHYCalibrator::kDoCal));
    Mock cancelled;
    cancelled.reg[Ath9k::AR9002Reset::kRTCStatus/4]=Ath9k::AR9002Reset::kRTCStatusOn;
    I::Bus cancelBus{&cancelled,Mock::read,Mock::write,Mock::delay,Mock::now};
    assert(I::run(cancelBus,deepPre,modal,r,workspace)==I::Result::PHYCalibrationPending);
    assert(I::cancelCalibration(cancelBus,r)==I::Result::PHYCalibrationCancelled);
    assert(r.phyOffConfirmed && !r.preRXPreparationPassed && !r.preparationPassed);
    // A fresh mock is necessary: the previous run is not rollback-safe.
    Mock clean;
    clean.reg[Ath9k::AR9002Reset::kRTCStatus / 4] =
        Ath9k::AR9002Reset::kRTCStatusOn;
    bus = {&clean, Mock::read, Mock::write, Mock::delay, Mock::now};
    auto p = pre();
    p.authorizedINI = false;
    assert(I::run(bus, p, modal, r,workspace) == I::Result::Blocked);
    assert(clean.writes == 0 && !r.powerCycleRequired);
    p.authorizedINI = true;
    assert(I::run(bus, p, modal, r,workspace) == I::Result::INIProgrammedNoPHY);
    assert(r.iniRows == 714 && r.digitalBoardWrites == 16 && r.analogWrites == 4);
    assert(r.c968OffValid && r.channelFrequencyMHz == 2412);
    assert(!r.phyWasEnabled && r.powerCycleRequired);
    assert((clean.reg[Ath9k::AR9287LinuxRegisters::kDiagSW/4] &
        (Ath9k::AR9287LinuxRegisters::kRXAbort |
         Ath9k::AR9287LinuxRegisters::kRXDisable)) != 0);
    assert(clean.activeOn == 0);
    // Use fresh reset state for a separate, explicitly authorized PHY pulse.
    Mock m2;
    m2.reg[Ath9k::AR9002Reset::kRTCStatus / 4] =
        Ath9k::AR9002Reset::kRTCStatusOn;
    I::Bus bus2{&m2, Mock::read, Mock::write, Mock::delay, Mock::now};
    assert(I::run(bus2, pre(true), modal, r,workspace) ==
           I::Result::PHYProbeCompleteNotCalibrated);
    assert(r.phyOffConfirmed && r.agcCompleted && r.agcPolls != 0);
    assert(m2.activeOn == 1 && m2.activeOff >= 1);
    assert(m2.reg[Ath9k::AR9287ChannelPlan::kPHYActive / 4] == 0);
    Mock agcTimed;
    agcTimed.reg[Ath9k::AR9002Reset::kRTCStatus / 4] =
        Ath9k::AR9002Reset::kRTCStatusOn;
    agcTimed.agcStuck = true;
    I::Bus busTimeout{&agcTimed, Mock::read, Mock::write, Mock::delay, Mock::now};
    assert(I::run(busTimeout, pre(true), modal, r,workspace) == I::Result::AGCFailure);
    assert(r.phyOffConfirmed && !r.agcCompleted && r.powerCycleRequired);
    Mock offFailed;
    offFailed.reg[Ath9k::AR9002Reset::kRTCStatus / 4] =
        Ath9k::AR9002Reset::kRTCStatusOn;
    offFailed.failPhyOff = true;
    I::Bus busOff{&offFailed, Mock::read, Mock::write, Mock::delay, Mock::now};
    assert(I::run(busOff, pre(true), modal, r,workspace) == I::Result::PHYOffFailure);
    assert(!r.phyOffConfirmed && r.powerCycleRequired);
    Mock onAmbiguous;
    onAmbiguous.reg[Ath9k::AR9002Reset::kRTCStatus / 4] =
        Ath9k::AR9002Reset::kRTCStatusOn;
    onAmbiguous.failPhyEnableAfterWrite = true;
    I::Bus busOnAmbiguous{&onAmbiguous, Mock::read, Mock::write, Mock::delay, Mock::now};
    assert(I::run(busOnAmbiguous, pre(true), modal, r,workspace) == I::Result::WriteFailure);
    assert(r.phyOffAttempted && r.phyOffConfirmed && r.powerCycleRequired);
    assert(onAmbiguous.reg[Ath9k::AR9287ChannelPlan::kPHYActive/4] == 0);
    Mock failed;
    failed.reg[Ath9k::AR9002Reset::kRTCStatus / 4] =
        Ath9k::AR9002Reset::kRTCStatusOn;
    failed.failAt = 3;
    I::Bus bus3{&failed, Mock::read, Mock::write, Mock::delay, Mock::now};
    assert(I::run(bus3, pre(), modal, r,workspace) == I::Result::WriteFailure);
    assert(r.powerCycleRequired && r.stage == I::Stage::AsyncFIFO);
    // Exercise every preparation write failure. None may activate PHY or
    // claim a passed preparation after a partial hardware transaction.
    const size_t count=clean.writes;
    for (size_t index=1;index<=count;++index) {
        Mock fault;
        fault.reg[Ath9k::AR9002Reset::kRTCStatus/4]=Ath9k::AR9002Reset::kRTCStatusOn;
        fault.failAt=index;
        I::Bus fb{&fault,Mock::read,Mock::write,Mock::delay,Mock::now};
        assert(I::run(fb,pre(),modal,r,workspace)==I::Result::WriteFailure);
        assert(!r.preparationPassed && !fault.activeOn && r.powerCycleRequired);
    }
    Mock killed;
    killed.reg[Ath9k::AR9002Reset::kRTCStatus/4]=Ath9k::AR9002Reset::kRTCStatusOn;
    auto switchBoard=modal;switchBoard.rfSilent=1; // active-low RF kill, GPIO0 low
    I::Bus kb{&killed,Mock::read,Mock::write,Mock::delay,Mock::now};
    assert(I::run(kb,pre(true),switchBoard,r,workspace)==I::Result::RFKillBlocked);
    assert(r.rfKillChecked && r.rfKillBlocked && !killed.activeOn);
    Mock revision13;
    revision13.reg[Ath9k::AR9002Reset::kRTCStatus/4]=Ath9k::AR9002Reset::kRTCStatusOn;
    auto revPre=pre();revPre.macRevision=3;revPre.frequencyMHz=2437;
    I::Bus rb{&revision13,Mock::read,Mock::write,Mock::delay,Mock::now};
    assert(I::run(rb,revPre,modal,r,workspace)==I::Result::INIProgrammedNoPHY);
    assert(r.asyncFIFOApplied && r.macClockMHz==117 && r.channelFrequencyMHz==2437);
    namespace P=Ath9k::AR9287PowerControl;
    for(bool reject:{false,true}){
        Mock clpc;
        clpc.reg[Ath9k::AR9002Reset::kRTCStatus/4]=Ath9k::AR9002Reset::kRTCStatusOn;
        const auto end=P::kPDADCTable+P::kPDADCChainStride+4U*(P::kPDADCWords-1);
        if(reject)clpc.failPDADC=end;
        I::Bus cb{&clpc,Mock::read,Mock::write,Mock::delay,Mock::now};
        const auto expected=reject?I::Result::WriteFailure:I::Result::INIProgrammedNoPHY;
        assert(I::run(cb,pre(),closedLoopBoard(),r,workspace)==expected);
        assert(r.closedLoopPower&&!clpc.activeOn);
        if(reject)assert(!r.powerApplied&&r.failureValid&&r.failedOffset==end&&r.powerCycleRequired);
        else assert(r.powerApplied&&r.analogWrites==3&&r.powerWrites==73&&clpc.reg[end/4]==0x57575757U);
    }
    return 0;
}
