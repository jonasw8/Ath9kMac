#include "MacOSRXFixture.hpp"

static void setNF(int16_t first=-114,int16_t second=-112) {
    const int16_t values[2]={first,second};
    const uint32_t offsets[2]={N::kCCA0,N::kCCA1};
    for (unsigned i=0;i<2;++i)
        mmio[offsets[i]/4]=(mmio[offsets[i]/4]&~0x1ff00000U)|((uint32_t(values[i])&0x1ffU)<<20);
}
static void iqMeasurements() {
    mmio[C::kTiming4/4]&=~C::kDoCal;
    for (unsigned c=0;c<2;++c) {
        const uint32_t offset=c*C::kTiming4ChainStride;
        mmio[(C::kMeas0+offset)/4]=16384;
        mmio[(C::kMeas1+offset)/4]=16384;
        mmio[(C::kMeas2+offset)/4]=128;
    }
}
static void continuous(Ath9kPCIDevice &d,bool msi=true) {
    prepare(d);d.setProperty("Ath9kExperimentalAR9287ContinuousRX",true);
    emulateNF=true;setNF();preferMSI=automaticMSIBME=msi;
    assert(d.preparePassiveRX() && d._passiveRX->continuous && d.startPassiveRX());
}
static void frameIRQ(Ath9kPCIDevice &d) {
    auto *r=d._passiveRX;fillBeacon(r,r->cursor);mmio[E::kISR/4]=1;
    Ath9kPCIDevice::passiveRXInterrupt(&d,r->interrupt,1);mmio[E::kISR/4]=0;
}
static void bank(Ath9kPCIDevice &d,bool eol=true) {
    auto *r=d._passiveRX;
    const uint64_t target=r->bankRecycles+1;
    for (size_t i=r->cursor;i<R::count;++i) fillBeacon(r,i);
    mmio[E::kISR/4]=eol?0x11:1;
    Ath9kPCIDevice::passiveRXInterrupt(&d,r->interrupt,1);mmio[E::kISR/4]=0;
    for (size_t i=0;i<R::count/32 && r->active && r->bankRecycles<target;++i) {
        nowMs+=20;d.servicePassiveRX(false);
    }
}
static void completeIQ(Ath9kPCIDevice &d) {
    assert(d._iqIntegratedReport.asyncIQ.pending);
    iqMeasurements();nowMs+=20;d.servicePassiveRX(false);
    assert(d._iqIntegratedReport.iqValid && !d._iqIntegratedReport.asyncIQ.pending);
}
static void releaseAfterStop(Ath9kPCIDevice &d) {
    assert(!d._passiveRX->active && d._passiveRX->engine.stopped && !(pciCommand&4));
    d.releasePassiveRX();assert(unmaps==1 && frees==1 && !dmaBytes);
}
static void releaseHeldFixture(Ath9kPCIDevice &d) {
    R *held=d._passiveRX;d.releasePassiveRX();assert(!unmaps && !frees && dmaBytes);
    stuckDMA=stuckBME=false;pciCommand&=~4U;
    held->command->release();held->mapper->release();held->memory->release();delete held;
}
int main() {
    // Recycle on EOL and on cursor exhaustion, without ending the session,
    // resetting the PHY or losing the pending IQ deadline/trigger.
    Ath9kPCIDevice d;continuous(d);auto *r=d._passiveRX;
    bank(d);assert(r->active && r->bankRecycles==1 && r->cursor==0);
    assert(r->consumed==1024 && r->recycleDescriptors==992 && r->lastRecycleStopVerified);
    assert(d._iqIntegratedReport.asyncIQ.pending && d._iqIntegratedReport.asyncIQ.report.iqTriggerAttempted);
    const auto iqDeadline=d._iqIntegratedReport.asyncIQ.deadlineMs;
    assert(mmio[C::kTiming4/4]&C::kDoCal);
    bank(d,false);bank(d);
    assert(r->active && r->bankRecycles==3 && r->consumed==3072 && r->cursor==0);
    assert(d._iqIntegratedReport.asyncIQ.deadlineMs==iqDeadline && r->iqAttempts==1);
    assert(syncOut==4 && allocations==1 && mappings==1 && mmio[0x981c/4]==1 && (pciCommand&6)==6);
    assert(!Ath9kPCIDevice::passiveNFWrite32(&d,N::kCCA0,0));
    assert(!Ath9kPCIDevice::passiveCalWrite32(&d,0x840,1));
    assert(r->descriptor(R::count-1)->link==0 && !r->descriptor(0)->hw[8]);
    completeIQ(d);
    // No 32-second deadline; periodic NF reload pauses DMA with BME off,
    // and a fresh IQ preserves validity of the previous two-chain result.
    nowMs=r->startedMs+40000;d.servicePassiveRX(false);
    assert(r->active && r->nfRefreshes==1 && r->bankRecycles==4);
    assert(r->iqAttempts==1 && !d._iqIntegratedReport.asyncIQ.pending);
    assert(d._iqIntegratedReport.iqValid && d._iqIntegratedReport.iqCompleted);
    assert(d._iqIntegratedReport.preparationPassed && mmio[0x981c/4]==1);
    assert(mmio[N::kAGC/4]&N::kNoUpdateNF);
    // Ten minutes of simulated IRQ/timer activity, repeated NF/IQ and bank
    // reuse. The same single prepared DMA mapping must remain allocated.
    for (unsigned tick=0;tick<30000;++tick) {
        nowMs+=20;
        if (d._iqIntegratedReport.asyncIQ.pending &&
            nowMs-d._iqIntegratedReport.asyncIQ.startedMs>=100) iqMeasurements();
        if (tick%5==0 || tick%5==2) frameIRQ(d);
        d.servicePassiveRX(false);assert(r->active);
    }
    assert(r->elapsedMs>=640000 && r->consumed>15000 && r->nfRefreshes>=19);
    assert(d._iqIntegratedReport.asyncIQ.report.iqCompletions==1 && r->bankRecycles>=20);
    assert(allocations==1 && mappings==1 && !unmaps && !frees && syncOut==1+r->bankRecycles);
    assert(r->consumed==r->irqDescriptors+r->watchdogDescriptors+r->recycleDescriptors);
    assert(r->beacons==r->validFrames && !r->errors && !r->malformed);
    d.publishIntegratedINIReport(d._iqIntegratedReport);d.publishPassiveRX();
    assert(d.getProperty("Ath9kIntegratedINIHardwareCalibrated")==kOSBooleanTrue);
    assert(d.getProperty("Ath9kPassiveRXContinuous")==kOSBooleanTrue);
    // Valid IQ is held through longcal. Only the 20-minute validity
    // interval starts a new attempt, with the same channel/reset context.
    const uint64_t revalidate=r->nextIQMs;r->nextNFMs=revalidate+60000;
    nowMs=revalidate-1;d.servicePassiveRX(false);assert(r->iqAttempts==1);
    nowMs=revalidate;d.servicePassiveRX(false);assert(r->iqAttempts==2&&d._iqIntegratedReport.asyncIQ.pending);
    completeIQ(d);
    const auto banks=r->bankRecycles;
    const auto completions=d._iqIntegratedReport.asyncIQ.report.iqCompletions;
    IOPowerStateChangeNotification note{};
    Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,&note,0);
    assert(d._passivePowerBlocked && !d.startPassiveRX());
    assert(r->lastRecycleStopVerified && !r->retainedForSafety);releaseAfterStop(d);
    // Fallback survives recycling: do not accidentally re-enable MSI/IER
    // or the OS event source while the session is owned by the watchdog.
    Ath9kPCIDevice fallback;continuous(fallback);auto *fr=fallback._passiveRX;
    mmio[E::kISR/4]=0;
    for (unsigned i=0;i<R::unclaimedIRQBudget;++i) fallback.servicePassiveRX(true);
    assert(fr->pollingFallback && !enabledSources[fr->interrupt]);
    for (unsigned round=0;round<2;++round) {
        for (size_t i=0;i<R::count;++i) fillBeacon(fr,i);
        mmio[E::kISR/4]=0x11;nowMs+=20;fallback.servicePassiveRX(false);mmio[E::kISR/4]=0;
        assert(fr->active && fr->bankRecycles==round+1 && fr->cursor==0);
        assert(!enabledSources[fr->interrupt] && !mmio[E::kIER/4] && !mmio[E::kAsyncEnable/4]);
    }
    assert(fr->consumed==2048 && !fr->irqOwned && !fr->irqDescriptors);
    fallback.stopPassiveRX("fallback-test-complete");releaseAfterStop(fallback);
    // A first IQ timeout keeps RX alive, clears DO_CAL and can be retried.
    Ath9kPCIDevice retry;continuous(retry);frameIRQ(retry);auto *rr=retry._passiveRX;
    nowMs+=30000;retry.servicePassiveRX(false);
    assert(rr->active && retry._iqIntegratedReport.asyncIQ.report.iqRetryPending);
    assert(!retry._iqIntegratedReport.failureValid && !retry._iqIntegratedReport.iqValid);
    assert(retry._iqIntegratedReport.asyncIQ.report.iqTimeouts==1 && !(mmio[C::kTiming4/4]&C::kDoCal));
    nowMs+=5000;retry.servicePassiveRX(false);
    assert(rr->iqAttempts==2 && retry._iqIntegratedReport.asyncIQ.pending);
    completeIQ(retry);assert(retry._iqIntegratedReport.preparationPassed);
    retry.stopPassiveRX("retry-test-complete");releaseAfterStop(retry);
    // Never erase/reuse or unmap a bank if the pause cannot verify DMA
    // idle or physically disable Bus Master, even during later cleanup.
    for (bool bme:{false,true}) {
        Ath9kPCIDevice unsafe;continuous(unsafe);auto *ur=unsafe._passiveRX;
        for (size_t i=0;i<R::count;++i) fillBeacon(ur,i);
        if (bme) stuckBME=true;else stuckDMA=true;
        mmio[E::kISR/4]=0x11;unsafe.servicePassiveRX(true);mmio[E::kISR/4]=0;
        assert(!ur->active && !ur->bankRecycles && !ur->lastRecycleStopVerified);
        assert(ur->retainedForSafety && syncOut==1 && ur->descriptor(0)->hw[8]==3 && ur->buffer(0)[0]==0x80);
        releaseHeldFixture(unsafe);
    }
    for (unsigned fault=0;fault<3;++fault) {
        Ath9kPCIDevice failure;continuous(failure);auto *er=failure._passiveRX;
        if (fault==0) failSyncOutAt=2;
        if (fault==1) failRearmIER=true;
        if (fault==2) failSyncInAt=syncIn+2; // normal drain succeeds, stopped-bank sync fails
        bank(failure);
        assert(!er->active && !er->bankRecycles && !(pciCommand&4));
        failRearmIER=false;releaseAfterStop(failure);
    }
    // NF load timeout must not be retried as if it were a benign IQ timeout.
    Ath9kPCIDevice nfFailure;continuous(nfFailure);frameIRQ(nfFailure);completeIQ(nfFailure);
    stuckNFLoad=true;nowMs=nfFailure._passiveRX->nextNFMs;nfFailure.servicePassiveRX(false);
    assert(!nfFailure._passiveRX->active && nfFailure._iqIntegratedReport.failureValid);
    assert(nfFailure._passiveRX->nfFailureOffset==N::kAGC && nfFailure._passiveRX->bankRecycles==0);
    releaseAfterStop(nfFailure);
    // NF measurement pending is bounded, while traffic continues; stale
    // pending NF must not start a competing periodic IQ calibration.
    Ath9kPCIDevice nfPending;continuous(nfPending);frameIRQ(nfPending);completeIQ(nfPending);
    stuckNFMeasure=true;mmio[N::kAGC/4]|=N::kNF|N::kEnableNF;
    nowMs=nfPending._passiveRX->nextNFMs;nfPending.servicePassiveRX(false);
    assert(nfPending._passiveRX->active && nfPending._passiveRX->nfWaiting);
    const auto attempts=nfPending._passiveRX->iqAttempts;
    nowMs+=30000;nfPending.servicePassiveRX(false);
    assert(!nfPending._passiveRX->active && nfPending._passiveRX->iqAttempts==attempts);
    assert(nfPending._iqIntegratedReport.asyncIQ.report.result==C::Result::NFMeasurementTimeout);
    releaseAfterStop(nfPending);
    Ath9kPCIDevice clock;continuous(clock);nowMs-=1;clock.servicePassiveRX(false);
    assert(!clock._passiveRX->active);releaseAfterStop(clock);
    Ath9kPCIDevice scheduling;continuous(scheduling);failTimer=true;scheduling.servicePassiveRX(false);
    assert(!scheduling._passiveRX->active);releaseAfterStop(scheduling);
    std::printf("Continuous actual-adapter model: 10-minute traffic simulation plus 20-minute IQ boundary, %llu bank reuses, %u IQ completions, periodic NF, retry, fallback and injected stop/rearm failures passed\n",
        static_cast<unsigned long long>(banks),completions);
}
