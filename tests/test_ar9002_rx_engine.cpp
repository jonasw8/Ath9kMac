#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>
#include "../Ath9kMac/Hardware/RX/AR9002RXEngine.hpp"
namespace E=Ath9k::AR9002RXEngine;
namespace G=Ath9k::AR9002PassiveRXGate;
struct Mock {
    std::map<uint32_t,uint32_t> regs;
    std::vector<uint32_t> writes;
    size_t failWrite=0;
    uint32_t failRead=0xffffffffU;
    bool bme=false, failBMEOn=false, failBMEOff=false, dmaStuck=false, pcuStuck=false;
    bool mutateBeforeFailure=false, msiStuck=false;
    bool ignoreIERDisable=false, gateMACCauseWithIER=false, requireClosedFilter=false;
    unsigned foreignAccesses=0;
    uint32_t foreignRead=1,poisonOffset=0xffffffffU;
    static bool foreign(uint32_t r) {
        return r==0x40c4 || r==0x40c8 || r==0x40cc || r==0x40d4;
    }
    unsigned bmeStarts=0, delay=0;
    Mock() {regs[0x981c]=1;regs[0x8048]=0x42000020U;}
    static bool read(void *ctx,uint32_t r,uint32_t *v) {
        auto &m=*static_cast<Mock *>(ctx);if (r==m.failRead) return false;
        if (foreign(r)) {++m.foreignAccesses;*v=m.foreignRead;return true;}
        if (r==m.poisonOffset) {*v=0xdeadbeefU;return true;}
        if (r==E::kAsyncCause && m.gateMACCauseWithIER) {
            *v=(m.regs[E::kIER]&1U) && (m.regs[E::kISR]&m.regs[E::kIMR]) ? 2U : 0U;
            return true;
        }
        *v=m.regs[r];return true;
    }
    static bool write(void *ctx,uint32_t r,uint32_t v) {
        auto &m=*static_cast<Mock *>(ctx);m.writes.push_back(r);
        const bool fault=m.failWrite&&m.writes.size()==m.failWrite;
        if (fault&&!m.mutateBeforeFailure) return false;
        // Unimplemented AR9003 banks ignore writes and read nonzero on legacy
        // hardware. An MMIO store may still report success to the CPU.
        if (foreign(r)) {++m.foreignAccesses;return !fault;}
        if (m.ignoreIERDisable && r==0x24 && v==0) return !fault;
        if (r==0x0008 && v==0x20) m.regs[r]=(m.dmaStuck||
            (m.requireClosedFilter&&(m.regs[0x803c]||m.regs[0x810c]||(m.regs[0x0034]&0x10))))?4:0;
        else if (r==0x0080 || r==0x4028) m.regs[r]&=~v; // W1C
        else if (r==0x4094 && m.msiStuck) m.regs[r]=v&~1U;
        else m.regs[r]=v;
        if (r==0x8048 && (v&E::kRXGuard)) m.regs[0x806c]=m.pcuStuck?0x100000:0;
        if (r==0x0008 && v==4) {
            assert(m.bme);assert(m.regs[0x000c]==0x20000);
            assert((m.regs[0x8048]&E::kRXGuard)==E::kRXGuard);
            assert((m.regs[0x8048]&6)==6); // automatic TX disabled before RXE
        }
        // The engine can never program a TX queue.
        assert(r!=0x0840 && r!=0x0880 && r!=0x0800);
        return !fault;
    }
    static bool master(void *ctx,bool on) {
        auto &m=*static_cast<Mock *>(ctx);
        if (on) {
            ++m.bmeStarts;
            assert(m.regs[0x00a0]==0x37 && m.regs[0x803c]==0x10);
            if (m.failBMEOn) {m.bme=true;return false;}
        } else if (m.failBMEOff) return false;
        m.bme=on;return true;
    }
    static void wait(void *ctx,uint32_t us) {static_cast<Mock *>(ctx)->delay+=us;}
    E::Bus bus() {return {this,read,write,master,wait};}
};
static G::Conditions ready() {
    G::Conditions p;
    p.eepromValidated=p.boardValuesApplied=p.olcApplied=p.channelProgrammed=true;
    p.powerCalibrationApplied=p.txPermanentlyInhibited=true;
    p.initialAGCAndNFComplete=p.iqDeferredUntilRX=true;
    p.phyActive=p.ringDMA32Mapped=p.interruptHandlerReady=p.dmaStopCanBeVerified=true;
    return p;
}
int main() {
    E::State s;Mock m;
    assert(E::start(m.bus(),ready(),0x20000,false,false,s));
    assert(m.writes.size()>=20);
    assert(s.running&&m.bme&&(m.regs[0x8048]&E::kRXGuard)==0);
    assert(!m.foreignAccesses && !s.failure);
    assert((m.regs[0x8048]&6)==6);
    assert((m.regs[0x8048]&E::kSoftwareCrypto)==E::kSoftwareCrypto);
    // A nonzero filter can keep RX fed while stopping. Model the Linux
    // abort-PCU -> setrxfilter(0) -> RXD contract and require it for idle.
    Mock filtered;E::State filteredState;filtered.requireClosedFilter=true;
    assert(E::start(filtered.bus(),ready(),0x20000,false,false,filteredState));
    filtered.regs[0x810c]=1;filtered.regs[0x0034]|=0x10;
    assert(E::stop(filtered.bus(),filteredState)&&filteredState.stopped);
    assert(!filtered.regs[0x803c]&&!filtered.regs[0x810c]&&!(filtered.regs[0x0034]&0x10));
    assert(!E::start(m.bus(),ready(),0x20000,false,false,s)); // no retry
    m.regs[0x4038]=2;m.regs[0x0080]=0x11;bool ours=false;
    assert(E::acknowledge(m.bus(),s,ours)&&ours&&s.lastISR==0x11);
    assert(m.regs[0x0080]==0);
    m.regs[0x4038]=0;ours=true;
    assert(E::acknowledge(m.bus(),s,ours)&&!ours); // shared, not ours
    m.regs[0x4028]=0x1000;
    assert(!E::acknowledge(m.bus(),s,ours)&&ours&&s.syncCause==0x1000);
    assert(E::stop(m.bus(),s)&&s.stopped&&!m.bme&&s.interruptsOff);
    assert(m.regs[0x8048]&E::kRXGuard);
    // Regression: HIF MAC cause can disappear when IER is masked. The
    // previous order misses the still-pending ISR; claimAndMask must W1C
    // the sampled ISR before disabling IER, without touching foreign IRQs.
    Mock ordering;E::State os;ordering.gateMACCauseWithIER=true;
    assert(E::start(ordering.bus(),ready(),0x20000,true,true,os));
    ordering.regs[E::kISR]=1;
    assert(E::write(ordering.bus(),E::kIER,0,os));
    assert(E::acknowledge(ordering.bus(),os,ours) && !ours && ordering.regs[E::kISR]==1);
    assert(E::enable(ordering.bus(),os));
    assert(E::claimAndMask(ordering.bus(),os,ours) && ours);
    assert(os.lastAsyncCause==2 && os.lastISR==1 && os.observedISR==1);
    assert(ordering.regs[E::kISR]==0 && ordering.regs[E::kIER]==0);
    assert(E::enable(ordering.bus(),os));
    const size_t afterRearm=ordering.writes.size();
    assert(E::claimAndMask(ordering.bus(),os,ours) && !ours);
    assert(ordering.writes.size()==afterRearm && os.lastISR==0);
    // With IRQ delivery deliberately masked, a watchdog owns the awake
    // MAC and can acknowledge pending RX causes directly, with HIF=0.
    assert(E::mask(ordering.bus(),os));ordering.regs[E::kISR]=0x12;
    assert(E::claimAndMask(ordering.bus(),os,ours,true) && ours);
    assert(os.lastAsyncCause==0 && os.lastISR==0x12 && os.observedISR==0x13);
    assert(!ordering.regs[E::kISR] && !ordering.regs[E::kIER]);
    assert(E::stop(ordering.bus(),os) && !ordering.bme);
    Mock resumed;E::State resumeState;
    assert(E::start(resumed.bus(),ready(),0x20000,true,true,resumeState));
    const size_t beforeUnsafeRestart=resumed.writes.size();
    assert(!E::restart(resumed.bus(),ready(),0x20000,resumeState));
    assert(resumed.writes.size()==beforeUnsafeRestart && resumed.bme);
    assert(E::stop(resumed.bus(),resumeState));
    auto leased=ready();leased.iqDeferredUntilRX=false;leased.rxCalibrationSessionOwned=true;
    assert(E::restart(resumed.bus(),leased,0x20000,resumeState,true));
    assert(resumeState.running && resumed.bme && !resumed.regs[E::kIER]);
    assert(!resumed.regs[E::kAsyncEnable] && !resumed.regs[E::kSyncEnable]);
    assert(E::stop(resumed.bus(),resumeState));
    leased.txPermanentlyInhibited=false;
    assert(G::evaluate(leased)!=G::Blocker::Ready);
    // Every startup write failure, including side effects before failure,
    // must still be stoppable, with Bus Master physically disabled.
    size_t faultCases=0;
    size_t restartFaultCases=0;
    for (bool msi:{false,true}) {
        Mock probe;E::State ps;
        assert(E::start(probe.bus(),ready(),0x20000,msi,true,ps));
        const size_t writes=probe.writes.size();
        assert(E::stop(probe.bus(),ps)&&!probe.foreignAccesses);
        for (bool sideEffect:{false,true}) for (size_t w=1;w<=writes;++w) {
            Mock fault;E::State fs;fault.failWrite=w;fault.mutateBeforeFailure=sideEffect;
            assert(!E::start(fault.bus(),ready(),0x20000,msi,true,fs));
            assert(fs.failure && fs.failedOffset==fault.writes[w-1]);
            assert(!std::strcmp(fs.failedOperation,"write") && fs.failedExpectedValid);
            assert(E::stop(fault.bus(),fs)&&!fault.bme&&!fs.running);
            assert(!fault.foreignAccesses);++faultCases;
            Mock restartFault;E::State rs;
            assert(E::start(restartFault.bus(),ready(),0x20000,msi,true,rs));
            assert(E::stop(restartFault.bus(),rs));
            restartFault.failWrite=restartFault.writes.size()+w;
            restartFault.mutateBeforeFailure=sideEffect;
            assert(!E::restart(restartFault.bus(),ready(),0x20000,rs));
            assert(rs.failure && E::stop(restartFault.bus(),rs) && !restartFault.bme);
            assert(!restartFault.foreignAccesses);++restartFaultCases;
        }
    }
    // Every required gate fails before touching MMIO or enabling Bus Master.
    bool G::Conditions::*gates[]={&G::Conditions::eepromValidated,&G::Conditions::boardValuesApplied,
        &G::Conditions::olcApplied,&G::Conditions::channelProgrammed,&G::Conditions::powerCalibrationApplied,
        &G::Conditions::txPermanentlyInhibited,&G::Conditions::initialAGCAndNFComplete,
        &G::Conditions::iqDeferredUntilRX,&G::Conditions::phyActive,&G::Conditions::ringDMA32Mapped,
        &G::Conditions::interruptHandlerReady,&G::Conditions::dmaStopCanBeVerified};
    for (auto gate:gates) {
        Mock f;E::State t;auto p=ready();p.*gate=false;
        assert(!E::start(f.bus(),p,0x20000,false,false,t));
        assert(f.writes.empty()&&!f.bmeStarts);
    }
    for (uint32_t bad:{0U,3U}) {
        Mock f;E::State t;assert(!E::start(f.bus(),ready(),bad,false,false,t));assert(f.writes.empty());
    }
    Mock tx;E::State ts;tx.regs[0x840]=1;
    assert(!E::start(tx.bus(),ready(),0x20000,false,false,ts)&&tx.writes.empty());
    Mock bme;E::State bs;bme.failBMEOn=true;
    assert(!E::start(bme.bus(),ready(),0x20000,false,false,bs));
    assert(E::stop(bme.bus(),bs)&&!bme.bme);
    // Failed shutdown must never authorize unmapping/freeing the DMA bank.
    for (unsigned failure=0;failure<4;++failure) {
        Mock f;E::State t;assert(E::start(f.bus(),ready(),0x20000,false,false,t));
        if (failure==0) f.dmaStuck=true;
        if (failure==1) f.pcuStuck=true;
        if (failure==2) f.failBMEOff=true;
        if (failure==3) f.failRead=0x00fc;
        assert(!E::stop(f.bus(),t)&&!t.stopped);
        if (failure!=2) assert(!f.bme); // even stuck MMIO must attempt PCI BME-off
        assert(f.delay<=10100);
    }
    for (bool wide:{false,true}) {
        Mock ms;E::State t;ms.regs[0x4094]=wide?0x5064:0x5060;
        assert(E::start(ms.bus(),ready(),0x20000,true,wide,t));
        assert(!ms.foreignAccesses && (ms.regs[0x4094]&1));
        assert(E::enable(ms.bus(),t));assert(E::stop(ms.bus(),t));
    }
    Mock noMSI;E::State ns;noMSI.msiStuck=true;
    assert(!E::start(noMSI.bus(),ready(),0x20000,true,true,ns));
    assert(E::stop(noMSI.bus(),ns)&&!noMSI.bme);
    // Reserved bank reads can be poison or ordinary nonzero. Neither may
    // participate in the legacy start, IRQ handling or stop contract.
    for (uint32_t raw:{1U,0xffffffffU,0xdeadbeefU}) {
        Mock legacy;E::State t;legacy.foreignRead=raw;
        assert(E::start(legacy.bus(),ready(),0x20000,true,true,t));
        assert(E::stop(legacy.bus(),t)&&!legacy.foreignAccesses&&!t.failure);
    }
    for (uint32_t reserved:{0x40c4U,0x40c8U,0x40ccU,0x40d4U}) assert(!E::writable(reserved));
    Mock resetNeeded;E::State resetState;
    assert(E::start(resetNeeded.bus(),ready(),0x20000,false,false,resetState));
    resetNeeded.dmaStuck=true;resetNeeded.regs[0x00fc]=0x281c0;
    assert(!E::stop(resetNeeded.bus(),resetState)&&resetState.resetRequired&&!resetState.stopped);
    assert(!std::strcmp(resetState.failedOperation,"dma-reset-required")&&resetState.failedOffset==0x00fc);
    assert(!resetNeeded.bme&&resetState.busMasterOff&&resetState.pcuIdle&&resetState.interruptsOff);
    assert(resetNeeded.delay<10000);
    // A real legacy-domain readback failure MUST still block startup/stop.
    Mock sticky;E::State st;sticky.regs[0x24]=1;sticky.ignoreIERDisable=true;
    assert(!E::start(sticky.bus(),ready(),0x20000,false,false,st));
    assert(st.failure && st.failedOffset==0x24 && st.failedObserved==1 && st.failedExpected==0);
    assert(st.failedObservedValid && st.failedExpectedValid && !st.failedDuringStop);
    assert(!std::strcmp(st.failedStage,"mask-interrupts") && !std::strcmp(st.failedOperation,"readback"));
    assert(!E::stop(sticky.bus(),st) && !st.stopped && !sticky.bme);
    assert(st.failedObserved==1 && st.failedOffset==0x24); // cleanup preserves primary evidence
    Mock poison;E::State pt;poison.poisonOffset=0x4094;
    assert(!E::start(poison.bus(),ready(),0x20000,true,true,pt));
    assert(pt.failedOffset==0x4094 && pt.failedObserved==0xdeadbeef && pt.failedObservedValid);
    assert(!std::strcmp(pt.failedOperation,"poison-read"));
    assert(!std::strcmp(pt.failedStage,"prepare-legacy-msi"));
    assert(E::stop(poison.bus(),pt)&&!poison.bme);
    Mock stopRead;E::State sr;
    assert(E::start(stopRead.bus(),ready(),0x20000,false,false,sr));
    stopRead.failRead=0x24;
    assert(!E::stop(stopRead.bus(),sr) && sr.failedDuringStop && sr.failedOffset==0x24);
    assert(!sr.failedObservedValid && !std::strcmp(sr.failedOperation,"read"));
    Mock unarmed;E::State us;unarmed.bme=unarmed.failBMEOff=true;
    assert(!E::stop(unarmed.bus(),us) && !us.stopped && us.failedDuringStop);
    std::printf("AR9287 RX engine: %zu startup and %zu restart failure points, polling resume and stop guards passed\n",faultCases,restartFaultCases);
}
