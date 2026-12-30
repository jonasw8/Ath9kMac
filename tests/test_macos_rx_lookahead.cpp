#include "MacOSRXFixture.hpp"
static R *tracked=nullptr;
static uint32_t hardwareNext=0,lastHardware=R::noDescriptor;
static bool observed[R::count],payload[R::count],lost[R::count],discard[R::count];
static bool late=false;
static unsigned publications=0;
static unsigned deliveries=0;
static void receive(void *,const uint8_t *,size_t n){assert(n==64);++deliveries;}
static unsigned indexOf(uint32_t address){
    for(unsigned i=0;i<R::count;++i)if(tracked->descriptorDMA[i]==address)return i;
    assert(false);return 0;
}
static Ath9k::AR9002LegacyRX::DMADescriptor *device(unsigned i){
    return reinterpret_cast<Ath9k::AR9002LegacyRX::DMADescriptor *>(deviceRXBytes()+i*R::stride);
}
static void readObserver(UInt64 off,UInt64 n){
    if(off<R::descriptorBytes&&n==sizeof(R::images[0])){
        const auto i=unsigned(off/R::stride);if(device(i)->hw[8]&1U)observed[i]=true;
        if(late&&i==1){device(0)->hw[8]=3;late=false;}
    }else if(off>=R::descriptorBytes){
        const auto i=unsigned((off-R::descriptorBytes)/R::bufferStride);
        assert(observed[i]&&!lost[i]&&!discard[i]);payload[i]=true;
    }
}
static void writeObserver(UInt64 off,const void *bytes,UInt64 n){
    const auto i=unsigned(off/R::stride);assert(i<R::count&&(pciCommand&6U)==6U);
    if(n==sizeof(R::images[0])){
        // Independent DMA producer retains its last completion as possible
        // prefetch owner. A lost DONE is released only by successor proof.
        assert(i!=lastHardware);
        if(lost[i])assert(observed[(i+1)%R::count]&&!(device(i)->hw[8]&1U));
        else assert(observed[i]&&(payload[i]||discard[i]));
        const auto *fresh=static_cast<const Ath9k::AR9002LegacyRX::DMADescriptor *>(bytes);
        assert(!fresh->link&&!fresh->hw[8]&&fresh->data==tracked->bufferDMA[i]);
        observed[i]=payload[i]=lost[i]=discard[i]=false;++publications;
    }else{
        assert(n==4&&!device(i)->link);const auto next=indexOf(*static_cast<const uint32_t *>(bytes));
        assert(i!=next&&!device(next)->link&&!device(next)->hw[8]);
    }
}
static R *station(Ath9kPCIDevice &d,bool bounced,bool secure=false){
    prepare(d);bounceRX=bounced;const uint8_t mac[]={2,1,2,3,4,5};memcpy(d._macAddress,mac,6);
    d.setProperty("Ath9kExperimentalAR9287Station",true);d.setProperty("Ath9kStationSSID","AP1");
    d.setProperty("Ath9kStationBSSID","02:09:08:07:06:05");d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
    if(secure){
        d.setProperty("Ath9kStationWPA2",true);
        d.setProperty("Ath9kStationPSK","000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
        const Ath9kNetworkSink sink{nullptr,receive,nullptr,nullptr};d.networkSink(sink);
    }
    assert(d.networkEnable(true)&&d.preparePassiveRX()&&d.startPassiveRX());auto *r=d._passiveRX;
    d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
    r->iqStarted=true;r->nextIQMs=nowMs+1200000;assert(d.configureStationTX());
    if(secure){
        uint8_t keys[39]={};keys[0]=19;keys[16]=23;r->security->ccmp.install(keys);
        r->security->ccmp.txPN=72;r->security->ccmp.pairwise.replay[16]=100;
        r->security->begun=r->security->authorized=true;
        r->station.phase=W::Phase::Associated;r->station.aid=4;r->station.lastBeacon=nowMs;d.stationLinkUpdate();
    }
    tracked=r;hardwareNext=r->descriptorDMA[0];lastHardware=R::noDescriptor;publications=0;
    memset(observed,0,sizeof(observed));memset(payload,0,sizeof(payload));memset(lost,0,sizeof(lost));memset(discard,0,sizeof(discard));
    dmaReadObserver=readObserver;dmaWriteObserver=writeObserver;late=false;deliveries=0;return r;
}
static unsigned produceFrame(const uint8_t *frame,size_t n){
    assert(hardwareNext);const auto i=indexOf(hardwareNext);auto *ds=device(i);assert(!ds->hw[8]);
    memcpy(deviceRXBytes()+R::descriptorBytes+i*R::bufferStride,frame,n);
    ds->hw[0]=0x0b000000;ds->hw[1]=uint32_t(n+4);ds->hw[8]=3;
    lastHardware=i;hardwareNext=ds->link;return i;
}
static unsigned produce(){
    uint8_t frame[48]={0x80};frame[16]=2;frame[21]=1;
    const uint8_t ie[]={0,3,'A','P','1',3,1,1};memcpy(frame+36,ie,sizeof(ie));
    return produceFrame(frame,44);
}
static void detach(){dmaReadObserver=nullptr;dmaWriteObserver=nullptr;tracked=nullptr;}
int main(){
    for(bool bounced:{false,true}){
        Ath9kPCIDevice d;auto *r=station(d,bounced);
        for(unsigned i=0;i<16;++i)assert(produce()==i);
        device(0)->hw[8]=0;lost[0]=true;discard[1]=true;
        assert(d.nextPassiveRXDone());d.drainPassiveRX(32);
        assert(r->cursor==16&&r->consumed==16&&r->rxLostDONE==1&&r->rxSequenceDrops==2);
        assert(r->validFrames==14&&r->heldDescriptor==15&&publications==15&&!r->engine.failure);
        // Exercise recovery across the logical wrap and dynamically appended
        // DMA links, rather than trusting a software cursor as a producer.
        for(unsigned i=16;i<R::count-1;++i){assert(produce()==i);d.drainPassiveRX(1);}
        assert(produce()==R::count-1&&produce()==0);
        device(R::count-1)->hw[8]=0;lost[R::count-1]=true;discard[0]=true;
        d.drainPassiveRX(3);assert(r->cursor==1&&r->rxLostDONE==2&&r->rxSequenceDrops==4);
        assert(produce()==1);d.drainPassiveRX(1);
        assert(r->cursor==2&&r->heldDescriptor==1&&!r->bankRecycles&&!r->dmaResetAttempts);
        detach();d.stopPassiveRX("lookahead-wrap-complete");d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes);
    }
    {
        Ath9kPCIDevice d;auto *r=station(d,true,true);
        uint8_t keys[39]={};keys[0]=19;keys[16]=23;Ath9k::CCMP::State peer;peer.install(keys);peer.txPN=100;
        uint8_t raw[82]={8,2},encrypted[128];memcpy(raw+4,r->station.config.mac,6);
        memcpy(raw+10,r->station.config.bssid,6);memcpy(raw+16,r->station.config.bssid,6);
        const uint8_t llc[]={0xaa,0xaa,3,0,0,0,8,0};memcpy(raw+24,llc,8);
        for(unsigned i=0;i<3;++i){W::put16(raw+22,uint16_t((i+1)<<4));
            const auto n=Ath9k::CCMP::encrypt(peer,raw,sizeof(raw),encrypted,sizeof(encrypted));assert(n);
            assert(produceFrame(encrypted,n)==i);}
        device(0)->hw[8]=0;lost[0]=true;discard[1]=true;d.drainPassiveRX(3);
        assert(deliveries==1&&r->rxSequenceDrops==2&&r->ethernetRX==1);
        assert(r->security->ccmp.pairwise.replay[16]==103&&r->security->ccmp.txPN==72&&!r->security->ccmp.micErrors);
        assert(r->stationLink&&r->security->authorized&&!r->dmaResetAttempts);
        detach();d.stopPassiveRX("lost-done-ccmp-complete");d.releasePassiveRX();
    }
    {
        Ath9kPCIDevice d;auto *r=station(d,true);assert(produce()==0&&produce()==1);
        device(0)->hw[8]=0;late=true;d.drainPassiveRX(2);
        assert(!r->rxLostDONE&&r->rxLateDONE==1&&!r->rxSequenceDrops&&r->validFrames==2&&r->cursor==2);
        detach();d.stopPassiveRX("late-done-complete");d.releasePassiveRX();
    }
    {
        Ath9kPCIDevice d;auto *r=station(d,false);
        for(unsigned i=0;i<5;++i)assert(produce()==i);
        device(0)->hw[8]=0;lost[0]=true;
        for(unsigned i=1;i<4;++i)discard[i]=true;
        device(1)->hw[1]|=0x1000;device(2)->hw[1]|=0x1000;
        d.drainPassiveRX(5);assert(r->rxSequenceDrops==4&&r->validFrames==1&&!r->rxDiscardUntilEnd);
        detach();d.stopPassiveRX("chained-discard-complete");d.releasePassiveRX();
    }
    for(unsigned fault=0;fault<5;++fault){
        Ath9kPCIDevice d;auto *r=station(d,true);assert(produce()==0&&produce()==1);
        device(0)->hw[8]=0;
        if(fault==0){device(0)->link=0;r->tailDescriptor=0;}
        if(fault==1)device(0)->link=0xdead0000;
        if(fault==2)device(1)->hw[8]=0xdeadbeef;
        if(fault==3)failDMAReadAt=dmaReads+2; // full successor snapshot short
        if(fault==4)device(1)->hw[0]=0xa0000000; // corrupt successor rate
        d.drainPassiveRX(2);
        assert(!r->consumed&&!publications&&!r->dmaResetAttempts);
        assert(r->engine.failure==(fault!=0)); // never advance through a null tail
        detach();d.stopPassiveRX("lookahead-fault-complete");d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes);
    }
    std::puts("Actual RX lookahead: coherent/bounced DMA, lost DONE and wrap, late-DONE race, continuation discard/CCMP PN isolation, independent hold/prefetch proof and five null/link/poison/read/rate guards passed");
}
