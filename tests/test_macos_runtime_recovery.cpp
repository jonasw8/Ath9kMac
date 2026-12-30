#include "MacOSRXFixture.hpp"
static unsigned linkChanges=0;
static R *nfTracked=nullptr;
static bool sawNFReset=false;
static void onLink(void *,bool){++linkChanges;}
static void observeNF(){
    if(mmio[0x7000/4]&1U){
        // The independent register model observes the MAC reset write.
        // That reset clears the injected NF latch, not a driver CCA write.
        sawNFReset=true;stuckNFLoad=stuckNFMeasure=false;mmio[N::kAGC/4]&=~N::kNF;
    }
    if(nfTracked&&nfTracked->periodicNF.pending&&!sawNFReset){
        assert((mmio[N::kCCA0/4]&511U)!=N::packNF(-50));
        assert((mmio[N::kCCA1/4]&511U)!=N::packNF(-50));
    }
}
static R *station(Ath9kPCIDevice &d){
    prepare(d);linkChanges=0;nfTracked=nullptr;sawNFReset=false;
    const uint8_t mac[]={2,1,2,3,4,5};memcpy(d._macAddress,mac,6);
    d.setProperty("Ath9kExperimentalAR9287Station",true);d.setProperty("Ath9kStationSSID","AP1");
    d.setProperty("Ath9kStationBSSID","02:09:08:07:06:05");d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
    d.setProperty("Ath9kStationWPA2",true);
    d.setProperty("Ath9kStationPSK","000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    d.setProperty("Ath9kExperimentalAR9287PHYAfterINI",true);d.setProperty("Ath9kExperimentalAR9287CalibrateAfterINI",true);
    const Ath9kNetworkSink sink{nullptr,nullptr,onLink,nullptr};d.networkSink(sink);
    assert(d.networkEnable(true)&&d.preparePassiveRX()&&d.startPassiveRX());auto *r=d._passiveRX;
    auto &a=d._iqIntegratedReport;a.iqValid=a.asyncIQ.report.iqValid=true;
    a.asyncIQ.report.nfFiltered[0]=-113;a.asyncIQ.report.nfFiltered[1]=-112;
    r->iqStarted=true;r->nextIQMs=nowMs+1200000;emulateNF=true;assert(d.configureStationTX());
    uint8_t keys[39]={};keys[0]=19;keys[16]=23;r->security->ccmp.install(keys);
    r->security->begun=r->security->authorized=true;r->security->ccmp.txPN=72;
    r->station.groupCipher=AthSecurity::GroupCipher::CCMP; // Same RSN as beacon() below.
    r->station.phase=W::Phase::Associated;r->station.aid=4;r->station.lastBeacon=nowMs;
    d.stationLinkUpdate();assert(r->stationLink&&linkChanges==1);
    mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;emulateAGC=true;return r;
}
static void service(Ath9kPCIDevice &d,uint32_t cause=0){
    mmio[E::kISR/4]=cause;d.servicePassiveRX(false);mmio[E::kISR/4]=0;
}
static void beacon(R *r){
    uint8_t p[96]={0x80};memcpy(p+10,r->station.config.bssid,6);memcpy(p+16,r->station.config.bssid,6);p[34]=0x11;
    const uint8_t ie[]={0,3,'A','P','1',1,4,0x82,0x84,0x8b,0x96,3,1,1,
        48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
    memcpy(p+36,ie,sizeof(ie));const auto n=36+sizeof(ie);const auto i=r->cursor;
    memcpy(deviceRXBytes()+R::descriptorBytes+i*R::bufferStride,p,n);
    auto *ds=reinterpret_cast<Ath9k::AR9002LegacyRX::DMADescriptor *>(deviceRXBytes()+i*R::stride);
    assert(!ds->hw[8]);ds->hw[0]=0x0b000000;ds->hw[1]=uint32_t(n+4);ds->hw[8]=3;
}
static void pendingTX(R *r){
    r->txInFlight=true;r->txBatchCount=1;r->txBatchDone=0;r->txStopVerified=false;r->txStartedMs=nowMs;
    auto *x=reinterpret_cast<T::Descriptor *>(txTestBytes);x->status[9]=x->status[1]=0;
    mmio[0x0840/4]=0;mmio[0x0a00/4]=1;mmio[0x0880/4]=0;
}
static void assertProofAndRestart(Ath9kPCIDevice &d,R *r){
    assert(r->dmaResetAttempts==1&&r->dmaResetQuiescences==1&&r->dmaResetProofVerified);
    assert(!r->active&&!r->stationLink&&!r->retainedForSafety&&d._resetReinitPending&&!d._recoveryUncertain);
    assert(!d._iqIntegratedReport.iqValid&&!d._iqIntegratedReport.asyncIQ.report.iqValid);
    assert(!r->security->authorized&&!r->security->ccmp.pairwise.installed&&linkChanges==2);
    assert(!r->dmaResetProofTXEnabled&&!r->dmaResetProofTXPending&&(pciCommand&6U)==2U);
    assert(!d._resumeResetAuthorized&&!d._dmaResetAuthorized&&!r->cleanResetRequested&&!r->txPendingReset);
    for(unsigned i=0;i<500&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
    assert(r->active&&r->dmaResetRestarts==1&&d._resetGeneration==2);
    assert(!r->stationConfigured&&!r->stationLink&&!r->security->authorized&&!d._iqIntegratedReport.iqValid);
    assert(d._iqIntegratedReport.asyncIQ.nfHistory.resetGeneration==2);
    uint8_t ether[64]={};assert(d.networkOutputStatus(ether,sizeof(ether))==kIOReturnNoResources);
    assert(allocations==2&&mappings==2&&!frees&&!unmaps);
}
static void dispose(Ath9kPCIDevice &d){
    nfTracked=nullptr;ioObserver=nullptr;auto *r=d._passiveRX;
    if(r->active)d.stopPassiveRX("runtime-recovery-test-complete");
    const bool retained=r->retainedForSafety;d.releasePassiveRX();
    if(retained){
        assert(!frees&&!unmaps&&dmaBytes&&txTestBytes);
        // Fixture-only physical power cycle permits disposing quarantined
        // mappings between independent cases. The kext never takes this path.
        stuckTX=stuckDMA=stuckBME=false;pciCommand=2;
        r->txCommand->release();r->txMemory->release();r->command->release();r->mapper->release();r->memory->release();delete r;
    }
    assert(!dmaBytes&&!txTestBytes);
}
int main(){
    {
        Ath9kPCIDevice d;auto *r=station(d);pendingTX(r);
        nowMs+=2001;service(d);
        assert(r->txTimeouts==1&&r->runtimeRecoveryRequests==1&&T::resettablePending(r->latestTXStopReport));
        assert(!strcmp(r->dmaResetReason,"tx-pending-after-quiet-abort"));
        assertProofAndRestart(d,r);dispose(d);
    }
    {
        // A successful bounded quiet abort preserves the live link; it
        // does not reset the radio merely because one completion was lost.
        Ath9kPCIDevice d;auto *r=station(d);pendingTX(r);quietClearsTX=true;
        nowMs+=2001;service(d);
        assert(r->active&&r->stationLink&&!r->txInFlight&&r->txTimeouts==1);
        assert(!r->runtimeRecoveryRequests&&!r->dmaResetAttempts&&r->security->authorized&&linkChanges==1);
        dispose(d);
    }
    for(unsigned fault=0;fault<9;++fault){
        Ath9kPCIDevice d;auto *r=station(d);pendingTX(r);
        if(fault==0)resetClearsDMA=false;
        if(fault==1)mmio[0x0a00/4]=0xdeadbeef;
        if(fault==2)stuckBME=true;
        if(fault==3){stuckTX=true;mmio[0x0840/4]=1;}
        if(fault==4){r->dmaResetBurst=3;r->dmaResetWindowMs=nowMs;}
        if(fault==5)failTimer=true;
        if(fault==6)mmio[0x8120/4]=0xffffffff;
        if(fault==7){
            // The old diagnostic may retain a resettable historical fault.
            // A new non-resettable stop MUST NOT inherit that privilege.
            r->txStopReport.quietAttempted=r->txStopReport.quietRestored=r->txStopReport.queueSnapshotValid=true;
            r->txStopReport.pendingTimedOut=true;r->txStopReport.failedOffset=0x0a00;r->txStopReport.lastPending=1;
            mmio[0x0a00/4]=2;assert(T::resettablePending(r->txStopReport));
        }
        if(fault==8)mmio[0x806c/4]=0x100000;
        nowMs+=2001;service(d);
        assert(!r->active&&r->retainedForSafety&&!r->dmaResetRestarts);
        assert(!d._resumeResetAuthorized&&!d._dmaResetAuthorized&&!r->cleanResetRequested&&!r->txPendingReset);
        if(fault!=0&&fault!=5)assert(!r->dmaResetAttempts);
        if(fault==7)assert(!T::resettablePending(r->latestTXStopReport));
        dispose(d);
    }
    {
        // NF remains busy despite continuing valid beacons. Short delays
        // preserve keys/link; the hard deadline requires a proven reset.
        Ath9kPCIDevice d;auto *r=station(d);stuckNFLoad=true;
        assert(d.loadPeriodicNF()&&r->periodicNF.pending);const auto begin=nowMs;
        nfTracked=r;ioObserver=observeNF;
        for(unsigned i=1;i<30;++i){nowMs=begin+i*1000;beacon(r);service(d,1);
            assert(r->active&&r->stationLink&&r->periodicNF.pending&&!r->dmaResetAttempts&&r->security->authorized);}
        nowMs=begin+R::nfRecoveryTimeoutMs;beacon(r);service(d,1);
        assert(r->nfLoadTimeouts==1&&r->nfTimeoutElapsedMs==30000&&r->nfTimeoutRXProgress==30&&sawNFReset);
        assert(!strcmp(r->runtimeRecoveryReason,"periodic-nf-load-timeout"));
        nfTracked=nullptr;assertProofAndRestart(d,r);dispose(d);
    }
    {
        // Completion observed at the deadline wins over elapsed time.
        Ath9kPCIDevice d;auto *r=station(d);stuckNFLoad=true;
        assert(d.loadPeriodicNF());nowMs+=R::nfRecoveryTimeoutMs;mmio[N::kAGC/4]&=~N::kNF;
        beacon(r);service(d,1);
        assert(r->active&&r->stationLink&&!r->periodicNF.pending&&!r->nfLoadTimeouts&&!r->dmaResetAttempts&&r->liveNFRefreshes==1);
        assert(r->security->authorized&&r->security->ccmp.txPN==72);dispose(d);
    }
    for(unsigned fault=0;fault<4;++fault){
        Ath9kPCIDevice d;auto *r=station(d);stuckNFLoad=true;assert(d.loadPeriodicNF());
        if(fault==0)stuckBME=true;
        if(fault==1){r->dmaResetBurst=3;r->dmaResetWindowMs=nowMs;}
        if(fault==2)resetClearsDMA=false;
        if(fault==3)failTimer=true;
        if(fault==2)mmio[0x806c/4]=0x100000; // PCU refuses isolation
        nowMs+=R::nfRecoveryTimeoutMs;service(d);
        assert(!r->active&&r->retainedForSafety&&!r->dmaResetRestarts);
        if(fault!=3)assert(!r->dmaResetAttempts);
        dispose(d);
    }
    for(uint32_t cause:{0x11U,0x02U}){
        Ath9kPCIDevice d;auto *r=station(d);const auto start=nowMs;
        while(nowMs<start+R::rxNoProgressTimeoutMs+60){nowMs+=20;service(d,cause);if(!r->active)break;}
        assert(r->rxNoProgressRecoveries==1&&r->runtimeRecoveryRequests==1&&!r->consumed);
        assertProofAndRestart(d,r);dispose(d);
    }
    for(bool iqWait:{false,true}){
        Ath9kPCIDevice d;auto *r=station(d);stuckNFMeasure=true;
        mmio[N::kAGC/4]|=N::kNF|N::kEnableNF|N::kNoUpdateNF;
        if(iqWait){r->nextNFMs=nowMs+60000;r->nextIQMs=nowMs;r->validFrames=1;}
        else r->nextNFMs=nowMs;
        service(d);assert(r->nfDeadlineMs&&r->active);
        nowMs=r->nfDeadlineMs;beacon(r);service(d,1);
        assert(r->runtimeRecoveryRequests==1&&!strcmp(r->runtimeRecoveryReason,
            iqWait?"iq-wait-nf-timeout":"periodic-nf-measurement-timeout"));
        stuckNFMeasure=false;assertProofAndRestart(d,r);dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=station(d);service(d,0x10);
        // One old EOL, quiet RF and TX-only causes must not accumulate a
        // false RX stall. NF maintenance remains functional during silence.
        for(unsigned i=0;i<300;++i){nowMs+=1000;service(d,i%2?0:E::kTXInterrupts);}
        assert(r->active&&!r->rxNoProgressRecoveries&&!r->runtimeRecoveryRequests&&!r->dmaResetAttempts);
        dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=station(d);pendingTX(r);nowMs+=2001;service(d);assert(d._resetReinitPending);
        Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);
        assert(!d._resetReinitPending&&d._passivePowerBlocked&&d._operationalRecoverable);
        Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemHasPoweredOn,nullptr,nullptr,0);
        for(unsigned i=0;i<500&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
        assert(r->active&&!r->retainedForSafety&&!d._recoveryUncertain);dispose(d);
    }
    std::puts("Actual runtime recovery: TX timeout entry/quiet-abort success/nine unsafe cases, 30-second NF load/measurement/IQ-wait deadlines with traffic and boundary completion/four unsafe cases, RX nonprogress with EOL or RXDESC vs quiet RF, fresh IQ/key gates, same mappings and sleep during deferred restart passed");
}
