#include <cassert>
#include <cstdint>
#include "../Ath9kMac/Hardware/Families/AR9002/AR9002PHYCalibrator.hpp"
namespace C=Ath9k::AR9002PHYCalibrator;
namespace N=Ath9k::AR9002NoiseFloor;
struct HW {
    uint32_t regs[16384]={};
    bool stuckIQ=false, stuckNFLoad=false, stuckNFMeasurement=false, poisonCCA=false;
    bool failMaxCCA=false, poisonADCSnapshot=false, failIQCleanup=false,ignoreIQCleanup=false;
    int16_t measured[2]={-113,-110};
    uint64_t nowMs=1000;
    uint32_t delays=0, loadedCCA[2]={}, nfLoads=0, nfStarts=0, priorNFStops=0;
    static bool read(void *ctx,uint32_t off,uint32_t *v) {
        auto &h=*static_cast<HW*>(ctx);
        if (off&3U || off>=65536U) return false;
        *v=h.regs[off/4];
        if (off==C::kAGC && (*v&Ath9k::AR9002CalibrationPlan::kAGCCal))
            *v &= ~Ath9k::AR9002CalibrationPlan::kAGCCal;
        if (off==N::kAGC && (*v&N::kNF) &&
            (((*v&N::kEnableNF) && !h.stuckNFMeasurement) ||
            (!(*v&N::kEnableNF) && !h.stuckNFLoad))) *v &= ~N::kNF;
        if (off==C::kTiming4 && (*v&C::kDoCal) && !h.stuckIQ) *v &= ~C::kDoCal;
        h.regs[off/4]=*v;
        if (off==N::kCCA0 && h.poisonCCA) *v=0xdeadbeef;
        if (off==0x982cU && h.poisonADCSnapshot) *v=0xdeadbeef;
        return true;
    }
    static bool write(void *ctx,uint32_t off,uint32_t v) {
        auto &h=*static_cast<HW*>(ctx);
        if ((off&3U)||off>=65536U) return false;
        if (h.failIQCleanup && off==C::kTiming4 && !(v&C::kDoCal)) return false;
        if (h.ignoreIQCleanup && off==C::kTiming4 && !(v&C::kDoCal)) return true;
        if (h.failMaxCCA && off==N::kCCA1 && (v&0x1ffU)==N::packNF(-50)) return false;
        if (off==N::kAGC) {
            const uint32_t before=h.regs[off/4];
            if ((before&N::kNF) && !(v&N::kNF)) ++h.priorNFStops;
            if ((v&N::kNF) && !(v&N::kEnableNF)) {
                assert(!(before&N::kNF));
                h.loadedCCA[0]=h.regs[N::kCCA0/4];h.loadedCCA[1]=h.regs[N::kCCA1/4];++h.nfLoads;
            }
            if ((v&(N::kNF|N::kEnableNF))==(N::kNF|N::kEnableNF) && h.nfLoads) {
                assert((h.regs[N::kCCA0/4]&0x1ffU)==N::packNF(-50));
                assert((h.regs[N::kCCA1/4]&0x1ffU)==N::packNF(-50));
                ++h.nfStarts;
                const uint32_t cc[2]={N::kCCA0,N::kCCA1};
                for(unsigned i=0;i<2;++i)
                    h.regs[cc[i]/4]=(h.regs[cc[i]/4]&~0x1ff00000U)|((uint32_t(h.measured[i])&0x1ffU)<<20);
            }
        }
        h.regs[off/4]=v;return true;
    }
    static void delay(void *ctx,uint32_t us) {static_cast<HW*>(ctx)->delays+=us;}
    static uint64_t now(void *ctx) {return static_cast<HW*>(ctx)->nowMs;}
    C::Bus bus() {return {this,read,write,delay,now};}
    C::AsyncResult poll(C::AsyncSession &s,uint64_t advance=20) {nowMs+=advance;return C::poll(bus(),s);}
    HW() {
        regs[0x981cU/4]=1;regs[0x99a4U/4]=regs[0xa39cU/4]=3;
        for(unsigned i=0;i<2;++i) {
            const unsigned delta=i*C::kTiming4ChainStride;
            regs[(C::kMeas0+delta)/4]=16384;regs[(C::kMeas1+delta)/4]=16384;
            regs[(C::kMeas2+delta)/4]=128;
        }
    }
};
C::Preconditions pre() {
    C::Preconditions p;
    p.ar9287HT20=p.rfChannelBoardApplied=p.phyActiveConfirmed=
        p.txDisabled=p.pciBusMasterDisabled=p.explicitlyAuthorized=true;
    return p;
}
static void initial(HW &h,C::AsyncSession &s) {
    assert(C::begin(h.bus(),pre(),s)==C::AsyncResult::Pending);
    for(unsigned i=0;i<4;++i) assert(h.poll(s)==C::AsyncResult::Pending);
    assert(h.poll(s)==C::AsyncResult::Complete);
    assert(s.report.agcCompleted && s.report.nfComplete && s.report.iqDeferredUntilRX);
    assert(!s.report.iqCompleted && !s.report.iqTriggerAttempted && !s.report.iqPolls);
}
static C::Preconditions rxPre() {
    auto p=pre();p.rxFramePathActive=p.rxOnlyDMAMappingVerified=true;
    p.pciBusMasterDisabled=false;return p;
}
int main() {
    static_assert(N::kFallbackNominalDbm==-112 && N::kMinimumGoodDbm==-127 && N::kMaximumGoodDbm==-97,"AR9287 NF limits");
    assert(N::decodeMeasured((uint32_t(-127)&0x1ffU)<<20)==-127);
    C::AsyncSession s;HW hw;
    auto p=pre();p.explicitlyAuthorized=false;
    assert(C::begin(hw.bus(),p,s)==C::AsyncResult::Blocked);
    auto clockless=hw.bus();clockless.monotonicMs=nullptr;
    assert(C::begin(clockless,pre(),s)==C::AsyncResult::Blocked);
    initial(hw,s);
    assert(s.report.result==C::Result::AGCNFCompleteIQDeferred && s.report.nfSamples==5);
    assert(s.report.nfFiltered[0]==-113 && s.report.nfFiltered[1]==-110);
    assert(!(hw.regs[C::kTiming4/4]&C::kDoCal));
    assert(C::startIQOnRX(hw.bus(),pre(),s)==C::AsyncResult::Blocked);
    auto stale=rxPre();stale.resetGeneration=2;
    assert(C::startIQOnRX(hw.bus(),stale,s)==C::AsyncResult::Blocked);
    stale=rxPre();stale.frequencyMHz=2417;
    assert(C::startIQOnRX(hw.bus(),stale,s)==C::AsyncResult::Blocked);
    hw.regs[0x8048U/4]=0x02000020U;
    assert(C::startIQOnRX(hw.bus(),rxPre(),s)==C::AsyncResult::Blocked);
    hw.regs[0x8048U/4]=0;hw.regs[0x981cU/4]=0;
    assert(C::startIQOnRX(hw.bus(),rxPre(),s)==C::AsyncResult::Blocked);
    hw.regs[0x981cU/4]=1;
    assert(C::startIQOnRX(hw.bus(),rxPre(),s)==C::AsyncResult::Pending);
    assert(s.report.iqTriggerAttempted && !s.report.iqDeferredUntilRX);
    assert(C::startIQOnRX(hw.bus(),rxPre(),s)==C::AsyncResult::Blocked);
    assert(hw.poll(s)==C::AsyncResult::Complete);
    assert(s.report.iqCompleted && s.report.correctedChains==2 && s.elapsedMs==20);
    assert(s.report.iqValid && s.report.iqCompletions==1 && s.report.iqLastCompleteMs==hw.nowMs);
    // The same channel/reset owner can periodically repeat IQ, preserving
    // the last valid coefficients while a fresh measurement is pending.
    assert(C::startIQOnRX(hw.bus(),rxPre(),s)==C::AsyncResult::Pending);
    assert(!s.report.iqCompleted && s.report.iqValid && !s.report.correctedChains);
    assert(hw.poll(s)==C::AsyncResult::Complete && s.report.iqCompletions==2);
    // A late timer still consumes an already completed hardware sample.
    assert(C::startIQOnRX(hw.bus(),rxPre(),s)==C::AsyncResult::Pending);
    assert(hw.poll(s,30001)==C::AsyncResult::Complete && s.report.iqCompletions==3);
    // Linux periodic timeout is retryable, only if clearing DO_CAL succeeds.
    hw.stuckIQ=true;
    assert(C::startIQOnRX(hw.bus(),rxPre(),s)==C::AsyncResult::Pending);
    hw.nowMs+=30000;
    assert(C::poll(hw.bus(),s,true)==C::AsyncResult::RetryLater);
    assert(!s.pending && s.report.iqRetryPending && s.report.iqValid && !s.report.failureValid);
    assert(s.report.iqTimeouts==1 && !(hw.regs[C::kTiming4/4]&C::kDoCal));
    assert(C::startIQOnRX(hw.bus(),rxPre(),s)==C::AsyncResult::Pending);
    hw.failIQCleanup=true;hw.nowMs+=30000;
    assert(C::poll(hw.bus(),s,true)==C::AsyncResult::Failed);
    assert(s.report.cleanupFailed && s.report.failureValid && !s.report.iqValid);
    HW initialRetry;initialRetry.stuckIQ=true;initial(initialRetry,s);
    assert(C::startIQOnRX(initialRetry.bus(),rxPre(),s)==C::AsyncResult::Pending);
    initialRetry.nowMs+=30000;
    assert(C::poll(initialRetry.bus(),s,true)==C::AsyncResult::RetryLater);
    assert(!s.report.iqValid && !s.report.iqCompleted && !s.report.failureValid);
    initialRetry.stuckIQ=false;
    assert(C::startIQOnRX(initialRetry.bus(),rxPre(),s)==C::AsyncResult::Pending);
    assert(initialRetry.poll(s)==C::AsyncResult::Complete && s.report.iqValid);
    HW ignoredClear;ignoredClear.stuckIQ=true;initial(ignoredClear,s);
    assert(C::startIQOnRX(ignoredClear.bus(),rxPre(),s)==C::AsyncResult::Pending);
    ignoredClear.ignoreIQCleanup=true;ignoredClear.nowMs+=30000;
    assert(C::poll(ignoredClear.bus(),s,true)==C::AsyncResult::Failed);
    assert(s.report.cleanupFailed && s.report.failureValid && !s.report.iqValid);
    HW nfOverlap;initial(nfOverlap,s);nfOverlap.stuckNFMeasurement=true;
    nfOverlap.regs[N::kAGC/4]|=N::kNF|N::kEnableNF;
    assert(C::startIQOnRX(nfOverlap.bus(),rxPre(),s)==C::AsyncResult::Blocked);
    assert(!s.report.iqTriggerAttempted);
    HW stuck;stuck.stuckIQ=true;initial(stuck,s);
    assert(C::startIQOnRX(stuck.bus(),rxPre(),s)==C::AsyncResult::Pending);
    assert(stuck.poll(s,20)==C::AsyncResult::Pending);
    assert(stuck.poll(s,40000)==C::AsyncResult::Timeout);
    assert(s.report.iqElapsedMs==40020 && s.report.result==C::Result::IQTimeout);
    assert(s.report.iqLastRaw&C::kDoCal);
    assert(!(stuck.regs[C::kTiming4/4]&C::kDoCal));
    HW rollback;assert(C::begin(rollback.bus(),pre(),s)==C::AsyncResult::Pending);
    rollback.nowMs-=1;
    assert(C::poll(rollback.bus(),s)==C::AsyncResult::Failed && s.report.result==C::Result::ClockError);
    HW interrupted;assert(C::begin(interrupted.bus(),pre(),s)==C::AsyncResult::Pending);
    C::abort(interrupted.bus(),s);
    assert(!s.pending && s.report.result==C::Result::Cancelled && !s.report.iqTriggerAttempted);
    HW interruptedIQ;interruptedIQ.stuckIQ=true;initial(interruptedIQ,s);
    assert(C::startIQOnRX(interruptedIQ.bus(),rxPre(),s)==C::AsyncResult::Pending);
    C::abort(interruptedIQ.bus(),s);
    assert(!s.pending && !(interruptedIQ.regs[C::kTiming4/4]&C::kDoCal));
    HW nfStuck;nfStuck.stuckNFLoad=true;
    assert(C::begin(nfStuck.bus(),pre(),s)==C::AsyncResult::Failed);
    assert(s.report.result==C::Result::NFLoadTimeout && !s.report.nfLoaded);
    HW nfWait;nfWait.stuckNFMeasurement=true;
    assert(C::begin(nfWait.bus(),pre(),s)==C::AsyncResult::Pending);
    assert(nfWait.poll(s)==C::AsyncResult::Pending && s.report.iqDeferredUntilRX);
    assert(nfWait.poll(s,30000)==C::AsyncResult::Timeout);
    assert(s.report.result==C::Result::NFMeasurementTimeout && !s.report.nfComplete && !s.report.iqTriggerAttempted);
    HW bad;bad.poisonCCA=true;
    assert(C::begin(bad.bus(),pre(),s)==C::AsyncResult::Failed);
    assert(s.report.result==C::Result::ReadError && s.report.failureOffset==N::kCCA0);
    HW maxFailed;maxFailed.failMaxCCA=true;
    assert(C::begin(maxFailed.bus(),pre(),s)==C::AsyncResult::Failed);
    assert(s.report.nfLoaded && !s.report.nfStarted && s.report.result==C::Result::WriteError);
    HW range;range.measured[1]=-90;
    assert(C::begin(range.bus(),pre(),s)==C::AsyncResult::Pending);
    assert(range.poll(s)==C::AsyncResult::Pending);
    assert(s.nfHistory.sanitized==1 && s.nfHistory.interference);
    assert(s.report.nfMeasured[1]==N::kMaximumGoodDbm && s.nfHistory.lastMeasured[1]==-90);
    HW cleanFailed;cleanFailed.stuckIQ=true;initial(cleanFailed,s);
    assert(C::startIQOnRX(cleanFailed.bus(),rxPre(),s)==C::AsyncResult::Pending);
    cleanFailed.failIQCleanup=true;
    assert(cleanFailed.poll(s,30000)==C::AsyncResult::Timeout);
    assert(s.report.result==C::Result::IQTimeout && s.report.cleanupFailed);
    N::History history;history.reset(2412,7);
    const int16_t samples[5][2]={{-120,-110},{-112,-108},{-111,-115},{-113,-109},{-114,-112}};
    for (const auto &sample:samples) assert(history.append(sample));
    assert(history.median(0)==-113 && history.median(1)==-110);
    assert(history.ready(2412,7) && !history.ready(2417,7) && !history.ready(2412,8));
    const int16_t invalid[2]={-128,-110};assert(!history.append(invalid));
    history.reset(2417,8);assert(!history.count && history.median(0)==-112);
    return 0;
}
