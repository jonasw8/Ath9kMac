#include "MacOSRXFixture.hpp"
static R *tracked=nullptr;
static bool busy=false,nested=false,sleepOnWritable=false,sawReset=false;
static uint32_t hardwareNext=0;
static uint64_t accepted=0,decrypted=0;
static unsigned visits=0,writes=0;
static uint8_t ether[1514]={};
static Ath9kPCIDevice *owner=nullptr;
static Ath9k::CCMP::State peer;
struct Image {unsigned slot;std::vector<uint8_t> prefix,payload;};
static std::vector<Image> snapshots;
static unsigned indexOf(uint32_t address){
    for(unsigned i=0;i<R::txHardwareSlots;++i)if(tracked->txDescriptorDMAs[i]==address)return i;
    assert(false);return 0;
}
static T::Descriptor *descriptor(unsigned slot){return reinterpret_cast<T::Descriptor *>(deviceTXBytes()+slot*R::txSlotStride);}
static void writeObserver(UInt64 off,const void *,UInt64 length){
    assert(!busy&&!(mmio[0x0840/4]&1U)&&!(mmio[0x0a00/4]&3U));
    assert(off<R::txMemoryBytes&&length<=R::txMemoryBytes-off);++writes;
}
static void writable(void *){
    if(sleepOnWritable){sleepOnWritable=false;
        Ath9kPCIDevice::passivePowerNotice(owner,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);return;
    }
    if(nested){nested=false;assert(tracked->txServicing);const auto before=writes;
        assert(owner->networkOutputStatus(ether,sizeof(ether))==kIOReturnSuccess);++accepted;
        assert(writes==before); // reentrant BSD output only queues software data
    }
}
static R *station(Ath9kPCIDevice &d,bool bounced,unsigned limit=16,bool chaining=false){
    prepare(d);bounceTX=bounced;const uint8_t mac[]={2,1,2,3,4,5};memcpy(d._macAddress,mac,6);
    d.setProperty("Ath9kExperimentalAR9287Station",true);d.setProperty("Ath9kStationSSID","AP1");
    d.setProperty("Ath9kStationBSSID","02:09:08:07:06:05");d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
    d.setProperty("Ath9kStationWPA2",true);d.setProperty("Ath9kTXBatchLimit",UInt64(limit),32);
    d.setProperty("Ath9kAR9287ExperimentalTXChaining",chaining);
    d.setProperty("Ath9kStationPSK","000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const Ath9kNetworkSink sink{nullptr,nullptr,nullptr,writable};d.networkSink(sink);
    assert(d.networkEnable(true)&&d.preparePassiveRX()&&d.startPassiveRX());auto *r=d._passiveRX;
    d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
    r->iqStarted=true;r->nextIQMs=nowMs+1200000;assert(d.configureStationTX());
    uint8_t keys[39]={};keys[0]=19;keys[16]=23;r->security->ccmp.install(keys);r->security->ccmp.txPN=72;
    peer=Ath9k::CCMP::State();peer.install(keys);peer.pairwise.replay[16]=72;
    r->security->begun=r->security->authorized=true;
    r->station.phase=W::Phase::Associated;r->station.aid=4;r->station.lastBeacon=nowMs;
    r->station.rateCount=12;memcpy(r->station.rates,LRC::values,12);r->station.txRate=0x1b;
    d.stationLinkUpdate();assert(r->stationLink);
    memcpy(ether,r->station.config.bssid,6);memcpy(ether+6,mac,6);ether[12]=8;ether[13]=0;
    tracked=r;owner=&d;busy=nested=sleepOnWritable=sawReset=false;hardwareNext=0;
    accepted=decrypted=0;visits=writes=0;snapshots.clear();
    txDMAWriteObserver=writeObserver;return r;
}
static void send(Ath9kPCIDevice &d){assert(d.networkOutputStatus(ether,sizeof(ether))==kIOReturnSuccess);++accepted;}
static void beginHardware(){
    assert(!busy&&(mmio[0x0840/4]&1U)&&tracked->txInFlight);
    busy=true;hardwareNext=mmio[0x0800/4];snapshots.clear();
    uint32_t next=hardwareNext;unsigned n=0;
    while(next){const auto slot=indexOf(next);auto *ds=descriptor(slot);assert(n++<R::txHardwareSlots&&!ds->status[9]);
        const size_t length=ds->control[1]&0xfffU;
        if(tracked->txSlots[slot].eapol||tracked->txSlots[slot].management)assert(tracked->txBatchCount==1);
        assert(ds->data==tracked->txBufferDMAs[slot]&&length>=24&&length<=2048);
        assert(bool(ds->control[0]&0x20000000U)==!ds->link);
        const auto *prefix=reinterpret_cast<const uint8_t *>(ds);const auto *payload=deviceTXBytes()+slot*R::txSlotStride+2048;
        snapshots.push_back({slot,{prefix,prefix+offsetof(T::Descriptor,status)},{payload,payload+length}});
        next=ds->link;
    }
    assert(n==tracked->txBatchCount);
}
static void immutable(){
    for(const auto &s:snapshots){
        assert(!memcmp(descriptor(s.slot),s.prefix.data(),s.prefix.size()));
        assert(!memcmp(deviceTXBytes()+s.slot*R::txSlotStride+2048,s.payload.data(),s.payload.size()));
    }
}
static bool completeOne(bool holdLast=false,bool fallback=false){
    assert(busy&&hardwareNext);const auto slot=indexOf(hardwareNext);auto *ds=descriptor(slot);
    assert(!ds->status[9]);const auto *p=deviceTXBytes()+slot*R::txSlotStride+2048;const auto n=ds->control[1]&0xfffU;
    if(p[1]&0x40U){uint8_t plain[2048];assert(Ath9k::CCMP::decrypt(peer,p,n,plain,sizeof(plain)));++decrypted;}
    unsigned final=0;if(fallback&&((ds->control[2]>>20)&15U))final=1;
    hardwareNext=ds->link;ds->status[1]=1;ds->status[9]=1U|(final<<21);++visits;
    const bool last=!hardwareNext;
    if(last&&!holdLast){mmio[0x0840/4]=mmio[0x0a00/4]=0;busy=false;}
    else {mmio[0x0840/4]=1;mmio[0x0a00/4]=1;}
    return last;
}
static void finish(Ath9kPCIDevice &d){
    while(tracked->txInFlight||tracked->txCount){
        if(!busy)beginHardware();
        const bool last=completeOne(false,visits%7==0);++nowMs;
        immutable();assert(d.serviceStationTX(nowMs));if(!last)immutable();
        if(last&&tracked->txInFlight)beginHardware();
    }
}
static void dispose(Ath9kPCIDevice &d){
    txDMAWriteObserver=nullptr;ioObserver=nullptr;busy=false;hardwareNext=0;owner=nullptr;tracked=nullptr;
    auto *r=d._passiveRX;if(r->active)d.stopPassiveRX("pipeline-test-complete");const bool held=r->retainedForSafety;
    d.releasePassiveRX();
    if(held){assert(!frees&&!unmaps&&dmaBytes&&txTestBytes);
        stuckTX=stuckDMA=stuckBME=false;pciCommand=2;
        r->txCommand->release();r->txMemory->release();r->command->release();r->mapper->release();r->memory->release();delete r;}
    assert(!dmaBytes&&!txTestBytes);
}
static void observeReset(){
    if(mmio[0x7000/4]&1U){sawReset=true;busy=false;hardwareNext=0;snapshots.clear();}
}
int main(){
    for(bool bounced:{false,true}){
        Ath9kPCIDevice d;auto *r=station(d,bounced,16,true);
        send(d);send(d);send(d);
        beginHardware();assert(completeOne());
        assert(d.serviceStationTX(++nowMs)&&r->txBatchCount==2);
        beginHardware();
        const auto txdp=mmio[0x0800/4];
        txDMAWriteObserver=[](UInt64 offset,const void *p,UInt64 n){
            if(offset>=2*R::txSlotStride)return;
            assert(offset==R::txSlotStride+offsetof(T::Descriptor,link)&&n==4);
            uint32_t link=0;memcpy(&link,p,sizeof(link));
            assert(link==tracked->txDescriptorDMAs[2]&&descriptor(2)->data==tracked->txBufferDMAs[2]&&
                !descriptor(2)->link&&!descriptor(2)->status[9]);
        };
        send(d);
        assert(r->txBatchCount==3&&r->txLiveExtensions==1&&r->txLiveExtendedFrames==1);
        assert(descriptor(1)->link==r->txDescriptorDMAs[2]&&mmio[0x0800/4]==txdp);
        memcpy(snapshots[1].prefix.data()+offsetof(T::Descriptor,link),&descriptor(1)->link,4);
        immutable();
        txDMAWriteObserver=writeObserver;

        // When QCU has reached the tail, a new arrival waits for idle.
        mmio[0x0800/4]=r->txDescriptorDMAs[2];
        send(d);
        assert(r->txCount==1&&r->txLiveExtensions==1&&!descriptor(2)->link);
        finish(d);
        assert(accepted==5&&decrypted==accepted&&r->txACKed==accepted&&r->txBatches==3);
        assert(r->security->ccmp.txPN==72+accepted&&peer.pairwise.replay[16]==72+accepted);
        dispose(d);
    }
    for(bool bounced:{false,true})for(unsigned limit:{1U,16U,32U}){
        Ath9kPCIDevice d;auto *r=station(d,bounced,limit);const auto out=syncOut;
        const auto phaseWrites=propertySets["Ath9kStationState"],linkWrites=propertySets["Ath9kStationLink"];
        for(unsigned i=0;i<R::txCapacity-2;++i)send(d);
        assert(r->txSubmitted==1&&r->txInFlight&&r->txImmediateKicks); // no 20-ms timer wait
        const auto pn=r->security->ccmp.txPN;
        assert(d.networkOutputStatus(ether,sizeof(ether))==kIOReturnNoResources&&r->security->ccmp.txPN==pn);
        nested=true;finish(d);
        assert(accepted==R::txCapacity-1&&decrypted==accepted&&r->txCompleted==accepted&&r->txACKed==accepted);
        assert(r->txBatches==(1U+(accepted-1U+limit-1U)/limit)&&r->txBatchHighWater==limit&&!r->txFailed);
        // Repeated burst reuse of the SAME mapping, with per-frame crypto
        // and rate feedback, including ACKs in non-primary hardware series.
        for(unsigned round=0;round<100;++round){
            for(unsigned i=0;i<30;++i)send(d);
            finish(d);
        }
        assert(accepted==3000+R::txCapacity-1&&decrypted==accepted&&r->txACKed==accepted&&!r->txTimeouts);
        assert(r->security->ccmp.txPN==72+accepted&&peer.pairwise.replay[16]==72+accepted);
        assert(r->rateControl.fallbackACKs&&r->txRetryEstimate&&!r->bankRecycles&&!r->dmaResetAttempts);
        assert(r->active&&r->stationLink&&r->security->authorized&&(pciCommand&6U)==6U);
        assert(propertySets["Ath9kStationState"]==phaseWrites&&propertySets["Ath9kStationLink"]==linkWrites);
        assert(syncOut==out&&allocations==2&&mappings==2&&!frees&&!unmaps);
        if(bounced)assert(!txTestBytes[2049]&&(deviceTXBytes()[2049]&0x40U));
        dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=station(d,true);send(d);send(d);beginHardware();
        completeOne();++nowMs;assert(d.serviceStationTX(nowMs));beginHardware();
        // Last DONE alone is insufficient: the QCU still owns its storage.
        const auto before=writes;completeOne(true);nowMs+=10;assert(d.serviceStationTX(nowMs));
        assert(r->txInFlight&&r->txBatchDone==0&&writes==before);immutable();
        busy=false;mmio[0x0840/4]=mmio[0x0a00/4]=0;++nowMs;
        assert(d.serviceStationTX(nowMs)&&!r->txInFlight&&r->txACKed==2);dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=station(d,false);send(d);
        for(unsigned i=0;i<16;++i)send(d);
        beginHardware();completeOne();++nowMs;
        assert(d.serviceStationTX(nowMs));beginHardware();assert(r->txBatchCount==16);
        // A batch can span two seconds in total while continually advancing.
        for(unsigned i=0;i<16;++i){completeOne();nowMs+=1500;r->station.lastBeacon=nowMs;
            assert(d.serviceStationTX(nowMs,false));immutable();}
        assert(!r->txInFlight&&!r->txTimeouts&&r->txACKed==17&&r->txLastBatchElapsedMs==24000);dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=station(d,false);send(d);send(d);
        uint8_t control[32]={8,1};memcpy(control+4,r->station.config.bssid,6);
        const unsigned at=(r->txHead+r->txCount)%R::txCapacity;
        assert(d.enqueueStationFrame(control,sizeof(control),false));r->txEAPOL[at]=true;send(d);
        // The control scheduler moves EAPOL ahead of queued data. It is
        // still sent alone; the two data frames behind it share one batch.
        finish(d);assert(r->txCompleted==4&&r->txBatches==3&&r->txBatchHighWater==2);
        assert(decrypted==3&&r->security->authorized);dispose(d);
    }
    for(unsigned fault=0;fault<6;++fault){
        Ath9kPCIDevice d;auto *r=station(d,true);
        if(fault<2||fault==5){failTXWriteAt=txDMAWrites+(fault==1?2:1);partialDMAWrite=fault==5;
            assert(d.networkOutputStatus(ether,sizeof(ether))==kIOReturnSuccess);
            assert(!r->active&&!r->txBatches&&!r->txInFlight);
        }else{
            send(d);beginHardware();completeOne(true);busy=false;mmio[0x0840/4]=0;mmio[0x0a00/4]=1;
            if(fault==2)failTXReadAt=txDMAReads+1;
            if(fault==3)failTXReadAt=txDMAReads+2;
            if(fault==4)descriptor(0)->status[1]=0xdeadbeef;
            mmio[E::kISR/4]=1;d.servicePassiveRX(false);mmio[E::kISR/4]=0;
            assert(!r->active&&r->retainedForSafety&&!r->dmaResetAttempts);
        }
        dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=station(d,false);send(d);for(unsigned i=0;i<16;++i)send(d);
        beginHardware();completeOne();++nowMs;assert(d.serviceStationTX(nowMs));beginHardware();
        for(unsigned i=0;i<3;++i){completeOne();++nowMs;assert(d.serviceStationTX(nowMs,false));}
        const auto failures=r->txFailed;txDMAWriteObserver=nullptr;quietClearsTX=true;
        assert(d.stopStationTX()&&!r->txInFlight&&r->txFailed==failures+13);
        assert(!r->txBatchCount&&!r->txBatchDone);busy=false;dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=station(d,true);send(d);for(unsigned i=0;i<16;++i)send(d);
        beginHardware();completeOne();++nowMs;assert(d.serviceStationTX(nowMs));beginHardware();
        quietClearsTX=true;sleepOnWritable=true;completeOne();++nowMs;const auto before=writes;
        assert(d.serviceStationTX(nowMs));
        assert(!r->active&&!r->lease&&!r->txInFlight&&d._passivePowerBlocked&&writes==before);
        assert(!r->retainedForSafety&&r->engine.stopped&&(pciCommand&6U)==2U);dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=station(d,true);
        d.setProperty("Ath9kExperimentalAR9287PHYAfterINI",true);d.setProperty("Ath9kExperimentalAR9287CalibrateAfterINI",true);
        mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;emulateAGC=true;emulateNF=true;
        send(d);for(unsigned i=0;i<16;++i)send(d);
        beginHardware();completeOne();++nowMs;assert(d.serviceStationTX(nowMs));beginHardware();
        for(unsigned i=0;i<3;++i){completeOne();++nowMs;assert(d.serviceStationTX(nowMs,false));}
        mmio[0x0840/4]=0;mmio[0x0a00/4]=1;ioObserver=observeReset;nowMs+=2001;
        mmio[E::kISR/4]=0;d.servicePassiveRX(false);
        assert(sawReset&&r->dmaResetAttempts==1&&r->dmaResetQuiescences==1&&r->dmaResetProofVerified);
        assert(r->txSubmitted==17&&r->txCompleted==4&&r->txFailed==13&&!r->txInFlight&&d._resetReinitPending);
        assert(!r->retainedForSafety&&!r->security->authorized&&!d._iqIntegratedReport.iqValid);
        for(unsigned i=0;i<500&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
        assert(r->active&&r->dmaResetRestarts==1&&d._resetGeneration==2&&!r->stationConfigured);
        assert(!r->stationLink&&!r->security->authorized&&allocations==2&&mappings==2&&!frees&&!unmaps);dispose(d);
    }
    std::puts("Actual TX pipeline: coherent/bounced DMA, independent null-tail producer, 1/16/32-slot CCMP bursts and launch comparison, per-slot fallback, reentrant output/no registry churn, retained last descriptor, progress timeout, EAPOL isolation, six transfer faults, partial-batch stop/reset and sleep from completion passed");
}
