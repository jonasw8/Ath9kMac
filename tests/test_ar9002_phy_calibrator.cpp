#include <cassert>
#include <cstdint>
#include "../Ath9kMac/Hardware/Families/AR9002/AR9002PHYCalibrator.hpp"
namespace C = Ath9k::AR9002PHYCalibrator;
struct Fixture {
    uint32_t registers[16384] = {};
    unsigned writes = 0;
    unsigned delayTotal = 0;
    bool stuckIQ = false;
    bool stuckAGC = false;
    bool failNF = false;
    bool badIQ = false;
    Fixture() {
        for (unsigned chain=0;chain<2;++chain) {
            const uint32_t delta = 0x1000U * chain;
            registers[(C::kMeas0+delta)/4] = 16384;
            registers[(C::kMeas1+delta)/4] = 16384;
            registers[(C::kMeas2+delta)/4] = static_cast<uint32_t>(chain ? -128 : 128);
        }
    }
    static bool read(void* ctx, uint32_t offset, uint32_t* val) {
        Fixture &f=*static_cast<Fixture*>(ctx);
        if (offset >= 65536 || (offset&3U)) return false;
        *val = f.registers[offset/4];
        if (offset == C::kAGC && (*val & Ath9k::AR9002CalibrationPlan::kAGCCal) && !f.stuckAGC) {
            *val &= ~Ath9k::AR9002CalibrationPlan::kAGCCal;
            f.registers[offset/4]=*val;
        }
        if (offset == C::kTiming4 && (*val & C::kDoCal) && !f.stuckIQ) {
            *val &= ~C::kDoCal;
            f.registers[offset/4]=*val;
        }
        if (f.badIQ && offset == C::kMeas1) *val=0;
        return true;
    }
    static bool write(void* ctx, uint32_t offset, uint32_t val) {
        Fixture &f=*static_cast<Fixture*>(ctx);
        if (offset >= 65536 || (offset&3U)) return false;
        if (f.failNF && offset == C::kAGC && (val & C::kNFStart)) return false;
        ++f.writes;
        f.registers[offset/4]=val;
        return true;
    }
    static void wait(void* ctx, uint32_t us) {
        static_cast<Fixture*>(ctx)->delayTotal += us;
    }
    C::Bus bus() { return {this, read, write, wait}; }
};
static C::Preconditions pre() {
    C::Preconditions p;
    p.ar9287HT20=p.rfChannelBoardApplied=p.phyActiveConfirmed=
        p.txDisabled=p.pciBusMasterDisabled=p.explicitlyAuthorized=true;
    return p;
}
int main() {
    assert(!C::calculateIQ(0, 0, 0).valid);
    assert(C::calculateIQ(16384, 16384, 128).valid);
    assert(C::calculateIQ(16384, 16384, -128).valid);
    Fixture f;
    C::Report out;
    auto p=pre(); p.explicitlyAuthorized=false;
    assert(C::run(f.bus(),p,out)==C::Result::Blocked && f.writes==0);
    assert(C::run(f.bus(),pre(),out)==C::Result::IQAndNFStartedNotOperational);
    assert(out.agcCompleted && out.nfStarted && out.iqCompleted);
    assert(out.correctedChains==2 && out.iqPolls>0);
    assert((f.registers[C::kTiming4/4] & C::kIQEnable)!=0);
    Fixture agc; agc.stuckAGC=true;
    assert(C::run(agc.bus(),pre(),out)==C::Result::AGCTimeoutOrFailure);
    assert(!out.nfStarted && !out.iqCompleted && out.failureValid);
    Fixture bad; bad.badIQ=true;
    assert(C::run(bad.bus(),pre(),out)==C::Result::InvalidIQData);
    assert(out.nfStarted && !out.iqCompleted && out.correctedChains==0);
    Fixture iq; iq.stuckIQ=true;
    assert(C::run(iq.bus(),pre(),out)==C::Result::IQTimeout);
    assert(out.nfStarted && !out.iqCompleted && out.failureValid);
    Fixture nf; nf.failNF=true;
    assert(C::run(nf.bus(),pre(),out)==C::Result::WriteError);
    assert(out.agcCompleted && !out.nfStarted && out.failureOffset==C::kAGC);
    return 0;
}
