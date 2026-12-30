#include "MacOSRXFixture.hpp"
static R *tracked=nullptr;
static uint32_t hardwareNext=0,lastHardware=R::noDescriptor;
static bool observedDone[R::count]={},copiedPayload[R::count]={};
static unsigned delivered=0,linkChanges=0,published=0;
static uint32_t indexOf(uint32_t dma){
    assert(tracked);
    for(uint32_t i=0;i<R::count;++i)if(tracked->descriptorDMA[i]==dma)return i;
    assert(false);return 0;
}
static Ath9k::AR9002LegacyRX::DMADescriptor *deviceDescriptor(uint32_t i){
    return reinterpret_cast<Ath9k::AR9002LegacyRX::DMADescriptor *>(deviceRXBytes()+i*R::stride);
}
static void observeRead(UInt64 off,UInt64 length){
    if(off<R::descriptorBytes&&length==sizeof(R::images[0])){
        const auto i=unsigned(off/R::stride);if(deviceDescriptor(i)->hw[8]&1U)observedDone[i]=true;
    }else if(off>=R::descriptorBytes){
        const auto i=unsigned((off-R::descriptorBytes)/R::bufferStride);
        assert(i<R::count&&observedDone[i]);copiedPayload[i]=true;
    }
}
static void observeWrite(UInt64 off,const void *bytes,UInt64 length){
    assert((pciCommand&6U)==6U&&off<R::descriptorBytes&&off%R::stride==0);
    const auto i=unsigned(off/R::stride);
    if(length==sizeof(R::images[0])){
        const auto &fresh=*static_cast<const Ath9k::AR9002LegacyRX::DMADescriptor *>(bytes);
        // An independent producer retains the last completed descriptor as
        // a possible prefetch owner until it completes a successor.
        assert(i!=lastHardware&&observedDone[i]&&copiedPayload[i]);
        assert(deviceDescriptor(i)->hw[8]&1U);
        assert(!fresh.link&&fresh.data==tracked->bufferDMA[i]&&fresh.ctl1==R::bufferSize);
        for(auto value:fresh.hw)assert(!value);
        observedDone[i]=copiedPayload[i]=false;++published;
    }else{
        assert(length==4&&!deviceDescriptor(i)->link);
        const auto next=indexOf(*static_cast<const uint32_t *>(bytes));
        assert(i!=next&&!deviceDescriptor(next)->link&&!deviceDescriptor(next)->hw[8]);
    }
}
static void observeIO(){
    // RXE resumes the old null tail once its link has been extended. The
    // producer never follows a software cursor or fabricates a DMA address.
    if(tracked&&!hardwareNext&&(mmio[0x0008/4]&4U))
        hardwareNext=lastHardware==R::noDescriptor?mmio[0x000c/4]:deviceDescriptor(lastHardware)->link;
}
static bool produce(const uint8_t *frame,size_t length){
    observeIO();if(!hardwareNext)return false;
    const auto i=indexOf(hardwareNext);auto *ds=deviceDescriptor(i);
    assert(!ds->hw[8]); // no overwrite of a completed, unconsumed buffer
    assert(ds->data==tracked->bufferDMA[i]&&length+4<=R::bufferSize);
    memcpy(deviceRXBytes()+R::descriptorBytes+i*R::bufferStride,frame,length);
    ds->hw[0]=0x0b000000;ds->hw[1]=uint32_t(length+4);ds->hw[4]=45U<<24;ds->hw[8]=3;
    lastHardware=i;hardwareNext=ds->link;return true;
}
static size_t beacon(uint8_t *p){
    memset(p,0,96);p[0]=0x80;memcpy(p+10,tracked->station.config.bssid,6);memcpy(p+16,tracked->station.config.bssid,6);p[34]=0x11;
    const uint8_t ie[]={0,3,'A','P','1',1,4,0x82,0x84,0x8b,0x96,3,1,1,
        48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
    memcpy(p+36,ie,sizeof(ie));return 36+sizeof(ie);
}
static void onData(void *,const uint8_t *p,size_t n){assert(n==64&&p[12]==8);++delivered;}
static void onLink(void *,bool){++linkChanges;}
static R *station(Ath9kPCIDevice &d,bool bounced){
    tracked=nullptr;prepare(d);bounceRX=bounced;
    const uint8_t mac[]={2,1,2,3,4,5};memcpy(d._macAddress,mac,6);
    d.setProperty("Ath9kExperimentalAR9287Station",true);d.setProperty("Ath9kStationSSID","AP1");
    d.setProperty("Ath9kStationBSSID","02:09:08:07:06:05");
    d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);d.setProperty("Ath9kStationWPA2",true);
    d.setProperty("Ath9kStationPSK","000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const Ath9kNetworkSink sink{nullptr,onData,onLink,nullptr};d.networkSink(sink);
    assert(d.networkEnable(true)&&d.preparePassiveRX()&&d.startPassiveRX());
    auto *r=d._passiveRX;assert(r->streaming);emulateNF=true;
    d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
    r->iqStarted=true;r->nextIQMs=nowMs+1200000;
    // Actual service must configure station RX/TX without RXD or BME-off.
    d.servicePassiveRX(false);assert(r->active&&r->stationConfigured&&!r->bankRecycles&&!r->dmaResetAttempts);
    uint8_t keys[39]={};keys[0]=19;keys[16]=23;r->security->ccmp.install(keys);
    r->security->begun=r->security->authorized=true;
    r->station.phase=W::Phase::Associated;r->station.aid=4;r->station.lastBeacon=nowMs;
    d.stationLinkUpdate();delivered=linkChanges=published=0;
    tracked=r;lastHardware=R::noDescriptor;hardwareNext=r->descriptorDMA[0];
    memset(observedDone,0,sizeof(observedDone));memset(copiedPayload,0,sizeof(copiedPayload));
    dmaReadObserver=observeRead;dmaWriteObserver=observeWrite;ioObserver=observeIO;
    return r;
}
static void service(Ath9kPCIDevice &d,uint32_t cause=1){
    mmio[E::kISR/4]=cause;d.servicePassiveRX(true);mmio[E::kISR/4]=0;
}
static void detachModel(){tracked=nullptr;dmaReadObserver=nullptr;dmaWriteObserver=nullptr;ioObserver=nullptr;}
static void pendingTX(R *r){
    r->txInFlight=true;r->txBatchCount=1;r->txBatchDone=0;r->txStopVerified=false;r->txStartedMs=nowMs;
    auto *desc=reinterpret_cast<T::Descriptor *>(txTestBytes);desc->status[9]=desc->status[1]=0;
    mmio[0x0840/4]=0;mmio[0x0a00/4]=1;
}
static void completeTX(){
    auto *desc=reinterpret_cast<T::Descriptor *>(txTestBytes);desc->status[9]=desc->status[1]=1;
    mmio[0x0840/4]=mmio[0x0a00/4]=0;
}
int main(){
    for(bool bounced:{false,true}){
        Ath9kPCIDevice d;auto *r=station(d,bounced);uint8_t b[96];const auto size=beacon(b);
        assert(produce(b,size));service(d);assert(r->heldDescriptor==0&&!published);
        assert(produce(b,size));service(d);assert(r->heldDescriptor==1&&published==1);
        // Fill the whole available chain before servicing it. The independent
        // producer stops at its null tail; no circular overwrite is possible.
        pendingTX(r);
        while(produce(b,size)){}
        service(d,0x31);for(unsigned n=0;n<R::count/32;++n)service(d);
        assert(r->active&&r->fifoOverruns==1&&r->fifoRearms==1&&r->streamKicks);
        assert(r->txInFlight&&mmio[0x0a00/4]==1&&!r->txAbortAttempts&&!r->txStopFailures);
        completeTX();assert(d.serviceStationTX(nowMs,false)&&!r->txInFlight);
        // Every normal RXD would hit the physical 0x1c0 failure. Ten minutes
        // of streaming, NF maintenance and protected Ethernet must avoid it.
        stuckDMA=true;mmio[0x00fc/4]=0x281c0;
        uint8_t keys[39]={};keys[0]=19;keys[16]=23;Ath9k::CCMP::State peer;peer.install(keys);
        uint8_t raw[82]={8,2},encrypted[128];memcpy(raw+4,r->station.config.mac,6);
        memcpy(raw+10,r->station.config.bssid,6);memcpy(raw+16,r->station.config.bssid,6);
        const uint8_t llc[]={0xaa,0xaa,3,0,0,0,8,0};memcpy(raw+24,llc,8);
        const auto initialSyncOut=rxSyncOut,initialSyncIn=rxSyncIn;
        bool observedPending=false,observedDeferred=false;
        for(unsigned tick=0;tick<30000;++tick){
            nowMs+=20;
            // A frame holds the fifth NF load longer than both the old 1 ms
            // limit and Linux's wait window. Data must continue meanwhile.
            if(tick==7500){stuckNFLoad=true;r->nextNFMs=nowMs;pendingTX(r);}
            if(tick==7550){stuckNFLoad=false;completeTX();}
            if(tick%50==0)assert(produce(b,size));
            else{W::put16(raw+22,uint16_t((tick&4095U)<<4));
                const auto n=Ath9k::CCMP::encrypt(peer,raw,sizeof(raw),encrypted,sizeof(encrypted));assert(n&&produce(encrypted,n));}
            service(d);d.servicePassiveRX(false);
            observedPending=observedPending||r->periodicNF.pending;
            observedDeferred=observedDeferred||r->periodicNF.deferred;
            assert(r->active&&r->stationLink&&r->security->authorized&&!linkChanges);
            assert(d._iqIntegratedReport.iqValid&&!d._iqIntegratedReport.failureValid);
            assert(!r->bankRecycles&&!r->dmaResetAttempts&&d._resetGeneration==1);
            assert((pciCommand&6U)==6U&&rxSyncOut==initialSyncOut&&rxSyncIn==initialSyncIn);
            assert(!r->txAbortAttempts&&!r->txStopFailures&&!r->txTimeouts);
        }
        assert(delivered==29400&&r->ethernetRX==29400&&!r->security->ccmp.micErrors);
        assert(observedPending&&observedDeferred&&r->nfLoadsDeferred==1&&!r->periodicNF.pending&&r->liveNFRefreshes>=19);
        assert(r->descriptorsReplenished==r->consumed-1&&published==r->descriptorsReplenished);
        assert(allocations==2&&mappings==2&&!unmaps&&!frees);
        if(bounced)assert(!r->descriptor(0)->hw[8]); // CPU alias stayed stale
        detachModel();stuckDMA=false;mmio[0x00fc/4]=0;
        d.stopPassiveRX("streaming-test-complete");d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes);
    }
    for(unsigned fault=0;fault<8;++fault){
        Ath9kPCIDevice d;auto *r=station(d,true);uint8_t b[96];const auto n=beacon(b);
        assert(produce(b,n)&&produce(b,n));
        if(fault==0)failDMAReadAt=dmaReads+1;
        if(fault==1)failDMAReadAt=dmaReads+2;
        if(fault==2)failDMAWriteAt=dmaWrites+1;
        if(fault==3)failDMAWriteAt=dmaWrites+2;
        if(fault==4){failDMAWriteAt=dmaWrites+2;partialDMAWrite=true;}
        if(fault==5)deviceDescriptor(0)->hw[0]=0xdeadbeef;
        if(fault==6)deviceDescriptor(2)->hw[8]=0xfeeefeee; // poison while peeking beyond drained frames
        if(fault==7)r->heldDescriptor=R::count; // ownership metadata must not index past the bank
        stuckDMA=true;mmio[0x00fc/4]=0x281c0;service(d);
        assert(!r->active&&r->engine.failure&&r->retainedForSafety&&!r->dmaResetAttempts);
        detachModel();d.releasePassiveRX();assert(!unmaps&&!frees&&dmaBytes&&txTestBytes);
        // Fixture-only power cycle after proving that quarantine held both maps.
        stuckDMA=false;pciCommand=2;r->txCommand->release();r->txMemory->release();
        r->command->release();r->mapper->release();r->memory->release();delete r;
    }
    for(unsigned fault=0;fault<6;++fault){
        Ath9kPCIDevice d;auto *r=station(d,true);const auto writes=dmaWrites;
        if(fault==0)r->active=false;
        if(fault==1)r->lease=false;
        if(fault==2)d._passivePowerBlocked=true;
        if(fault==3)d._recoveryUncertain=true;
        if(fault==4)pciCommand=2;
        const auto completed=fault==5?uint32_t(R::count):0U;
        assert(!d.replenishPassiveRX(completed)&&r->engine.failure&&dmaWrites==writes);
        detachModel();r->active=r->lease=true;d._passivePowerBlocked=d._recoveryUncertain=false;pciCommand=6;
        d.stopPassiveRX("lease-guard-test");d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes);
    }
    std::puts("Actual streaming RX: coherent and bounced DMA, independent null-tail producer/prefetch ownership, 2 x ten-minute simulations/58,800 CCMP Ethernet frames, delayed live NF with pending TX, zero bank stops/resets/link drops, 8 DMA fault quarantines and 6 pre-write lease guards passed");
}
