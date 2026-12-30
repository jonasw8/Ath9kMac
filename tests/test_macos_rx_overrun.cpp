#include "MacOSRXFixture.hpp"
static unsigned links=0;
static unsigned deliveries=0;
static void link(void *,bool){++links;}
static void receive(void *,const uint8_t *p,size_t n){assert(n==64&&p[12]==8);++deliveries;}
static R *station(Ath9kPCIDevice &d){
    prepare(d);const uint8_t mac[]={2,1,2,3,4,5};memcpy(d._macAddress,mac,6);
    d.setProperty("Ath9kExperimentalAR9287Station",true);
    d.setProperty("Ath9kStationSSID","AP1");d.setProperty("Ath9kStationBSSID","02:09:08:07:06:05");
    d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
    d.setProperty("Ath9kStationWPA2",true);
    d.setProperty("Ath9kStationPSK","000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    d.setProperty("Ath9kExperimentalAR9287PHYAfterINI",true);
    d.setProperty("Ath9kExperimentalAR9287CalibrateAfterINI",true);
    const Ath9kNetworkSink sink{nullptr,receive,link,nullptr};d.networkSink(sink);
    assert(d.networkEnable(true)&&d.preparePassiveRX()&&d.startPassiveRX());
    auto *r=d._passiveRX;d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
    // Retained finite-bank recovery fallback. Production station streaming
    // has a separate independent producer/ownership test in this revision.
    r->streaming=false;
    r->iqStarted=true;r->nextIQMs=nowMs+1200000;emulateNF=true;
    assert(d.recyclePassiveRX(false)&&r->stationConfigured&&r->security);
    r->security->begun=r->security->authorized=true;r->security->deadline=nowMs+15000;
    uint8_t keys[39]={};keys[0]=19;keys[16]=23;r->security->ccmp.install(keys);
    r->security->ccmp.txPN=72;r->security->ccmp.pairwise.replay[16]=81;
    r->station.phase=W::Phase::Associated;r->station.aid=4;r->station.lastBeacon=nowMs;
    r->programmedSlot=20;r->programmedCWMin=31;
    d.stationLinkUpdate();links=0;
    mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;emulateAGC=true;
    return r;
}
static void pendingTX(R *r){
    r->txInFlight=true;r->txBatchCount=1;r->txBatchDone=0;r->txStopVerified=false;r->txStartedMs=nowMs;
    mmio[0x0840/4]=0;mmio[0x0a00/4]=1;mmio[0x0880/4]=0;
}
static void overrun(Ath9kPCIDevice &d){
    auto *r=d._passiveRX;
    for(size_t i=r->cursor;i<R::count;++i)fillBeacon(r,i);
    mmio[E::kISR/4]=0x39; // actual RXOK/RXERR/RXEOL/RXORN snapshot
    d.servicePassiveRX(true);mmio[E::kISR/4]=0;
}
static void releaseHeld(Ath9kPCIDevice &d,R *r){
    d.releasePassiveRX();assert(!frees&&!unmaps&&dmaBytes&&txTestBytes);
    stuckTX=stuckDMA=stuckBME=false;pciCommand=2;
    r->txCommand->release();r->txMemory->release();r->command->release();r->mapper->release();r->memory->release();delete r;
}
int main(){
    {
        Ath9kPCIDevice d;auto *r=station(d);quietClearsTX=true;
        const auto baseline=r->bankRecycles;
        uint8_t keys[39]={};keys[0]=19;keys[16]=23;
        Ath9k::CCMP::State peer;peer.install(keys);peer.txPN=81;
        for(unsigned round=0;round<12;++round){
            // Burst reaches the null tail before the workloop can service it.
            // The exact TX stop signature must NOT drop WPA2 or the link.
            pendingTX(r);const auto expected=r->consumed+R::count-r->cursor;overrun(d);
            assert(r->active&&r->stationLink&&!links&&r->security->authorized);
            assert(r->consumed==expected&&r->cursor==0&&!r->rxBudgetPending);
            assert(r->security->ccmp.txPN==72&&r->security->ccmp.pairwise.replay[16]==81+round);
            assert(r->security->ccmp.pairwise.bytes[0]==19);
            assert(r->bankRecycles==baseline+round+1&&r->fifoOverruns==round+1&&r->fifoRearms==round+1);
            assert(r->txAbortAttempts==round+1&&r->txAbortSucceeded==round+1&&!r->txStopFailures);
            assert(!r->dmaResetAttempts&&!r->retainedForSafety&&!d._recoveryUncertain);
            assert(allocations==2&&mappings==2&&!frees&&!unmaps&&(pciCommand&6U)==6U);
            // Next device-written descriptor carries new CCMP traffic. It
            // must reach the Ethernet sink using the EXISTING key/replay state.
            uint8_t raw[82]={8,2};memcpy(raw+4,r->station.config.mac,6);
            memcpy(raw+10,r->station.config.bssid,6);memcpy(raw+16,r->station.config.bssid,6);
            W::put16(raw+22,uint16_t((round+1)<<4));
            const uint8_t llc[]={0xaa,0xaa,3,0,0,0,8,0};memcpy(raw+24,llc,8);
            const size_t n=Ath9k::CCMP::encrypt(peer,raw,sizeof(raw),r->buffer(0),R::bufferSize);assert(n);
            auto *ds=r->descriptor(0);ds->hw[0]=0x0b000000;ds->hw[1]=uint32_t(n+4);ds->hw[8]=3;
            mmio[E::kISR/4]=1;d.servicePassiveRX(true);mmio[E::kISR/4]=0;
            assert(r->cursor==1&&deliveries==round+1&&r->ethernetRX==round+1);
            assert(r->security->ccmp.pairwise.replay[16]==82+round&&!r->security->ccmp.micErrors);
        }
        // Normal traffic recycles at 896 consumed entries, before null tail.
        const auto before=r->bankRecycles;
        for(size_t i=r->cursor;i<R::recycleAt;++i)fillBeacon(r,i);
        mmio[E::kISR/4]=1;
        for(size_t i=0;i<R::recycleAt/32;++i){d.servicePassiveRX(true);mmio[E::kISR/4]=1;}
        mmio[E::kISR/4]=0;
        assert(r->earlyBankRecycles==1&&r->bankRecycles==before+1&&r->cursor==0);
        assert(r->stationLink&&!links&&r->security->ccmp.txPN==72&&r->security->ccmp.pairwise.replay[16]==93);
        // Abort control access cannot change software crypto or RX policy.
        assert(!Ath9kPCIDevice::stationWrite32(&d,0x8048,mmio[0x8048/4]^0x18));
        d.stopPassiveRX("overrun-tests-complete");d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes);
    }
    {
        // Quiet abort itself times out, but RX/IRQ/BME isolate cleanly.
        // Full MAC reset must prove BOTH queues idle before a new generation.
        Ath9kPCIDevice d;auto *r=station(d);pendingTX(r);overrun(d);
        assert(r->dmaResetAttempts==1&&r->dmaResetQuiescences==1&&r->dmaResetProofVerified);
        assert(r->dmaResetLastTXEnabled==0&&r->dmaResetLastTXPending==1);
        assert(r->dmaResetProofTXEnabled==0&&r->dmaResetProofTXPending==0);
        assert(!strcmp(r->dmaResetReason,"tx-pending-after-quiet-abort"));
        assert(d._resetReinitPending&&!r->active&&!r->stationLink&&links==1&&!r->retainedForSafety);
        assert(!r->txInFlight&&r->txStopVerified&&!r->security->authorized);
        for(unsigned i=0;i<500&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
        assert(r->active&&r->dmaResetRestarts==1&&d._resetGeneration==2&&!d._recoveryUncertain);
        assert(allocations==2&&mappings==2&&!frees&&!unmaps);
        d.stopPassiveRX("tx-reset-complete");d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes);
    }
    for(unsigned fault=0;fault<7;++fault){
        Ath9kPCIDevice d;auto *r=station(d);pendingTX(r);
        if(fault==0)resetClearsDMA=false;
        if(fault==1)mmio[0x0a00/4]=0xdeadbeef;
        if(fault==2)stuckBME=true;
        if(fault==3){stuckTX=true;mmio[0x0840/4]=1;}
        if(fault==4){r->dmaResetBurst=3;r->dmaResetWindowMs=nowMs;}
        if(fault==5)failTimer=true;
        if(fault==6)mmio[0x8120/4]=0xffffffff;
        overrun(d);
        assert(!r->active&&r->retainedForSafety&&!r->dmaResetRestarts);
        assert(!d._resumeResetAuthorized&&!d._dmaResetAuthorized&&!r->txPendingReset);
        if(fault==0||fault==5)assert(r->dmaResetAttempts==1);
        else assert(!r->dmaResetAttempts);
        releaseHeld(d,r);
    }
    std::puts("Actual adapter: 12 full-bank RXORN+EOL/TX-pending bursts preserve WPA2/link/PN and mappings, early recycle, verified TX-stall reset/restart and 7 quarantine cases passed");
}
