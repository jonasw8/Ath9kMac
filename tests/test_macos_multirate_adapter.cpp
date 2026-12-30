#include "MacOSRXFixture.hpp"
namespace RC=Ath9k::LegacyRateControl;
static unsigned linkChanges=0,deliveries=0,writableCalls=0;
static void onLink(void *,bool){++linkChanges;}
static void onData(void *,const uint8_t *,size_t){++deliveries;}
static void onWritable(void *){++writableCalls;}
static R *station(Ath9kPCIDevice &d,bool enabled){
    prepare(d);linkChanges=deliveries=writableCalls=0;
    const uint8_t mac[]={2,1,2,3,4,5};memcpy(d._macAddress,mac,6);
    d.setProperty("Ath9kExperimentalAR9287Station",true);d.setProperty("Ath9kStationSSID","AP1");
    d.setProperty("Ath9kStationBSSID","02:09:08:07:06:05");
    d.setProperty("Ath9kStationWPA2",true);d.setProperty("Ath9kLegacyRateControl",enabled);
    d.setProperty("Ath9kStationPSK","000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
    const Ath9kNetworkSink sink{nullptr,onData,onLink,onWritable};d.networkSink(sink);
    assert(d.networkEnable(true)&&d.preparePassiveRX()&&d.startPassiveRX());
    auto *r=d._passiveRX;assert(r->streaming&&r->useLegacyRateControl==enabled);emulateNF=true;
    d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
    r->iqStarted=true;r->nextIQMs=nowMs+1200000;
    assert(d.configureStationTX());
    // Advertised peer rates are parsed by the real station module, before
    // opening the controlled port. The handshake itself has separate vectors.
    uint8_t beacon[96]={0x80};memcpy(beacon+10,r->station.config.bssid,6);memcpy(beacon+16,r->station.config.bssid,6);beacon[34]=0x11;beacon[35]=4;
    const uint8_t ie[]={0,3,'A','P','1',1,8,0x82,0x84,0x8b,0x96,12,18,24,36,
        50,4,48,72,96,108,3,1,1,48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
    memcpy(beacon+36,ie,sizeof(ie));assert(r->station.beacon(beacon,36+sizeof(ie),nowMs));
    uint8_t keys[39]={};keys[0]=19;keys[16]=23;r->security->ccmp.install(keys);
    r->security->begun=r->security->authorized=true;
    r->station.phase=W::Phase::Associated;r->station.pendingAuth=false;r->station.aid=7;
    r->station.lastBeacon=nowMs;d.stationLinkUpdate();
    assert(r->stationLink&&linkChanges==1&&r->rateControl.supported==(enabled?0xfff:0));
    return r;
}
static void finish(Ath9kPCIDevice &d,unsigned final,bool ack,uint8_t retries=0,uint32_t errors=0){
    auto *desc=reinterpret_cast<T::Descriptor *>(txTestBytes);
    desc->status[9]=1U|(final<<21);desc->status[1]=(ack?1U:2U)|(uint32_t(retries)<<8)|errors;
    mmio[0x0840/4]=mmio[0x0a00/4]=0;nowMs+=1;
    assert(d.serviceStationTX(nowMs,false));
}
static void transmit(Ath9kPCIDevice &d,const uint8_t *ether,size_t n,uint32_t limit){
    auto *r=d._passiveRX;assert(d.networkOutputStatus(ether,n)==kIOReturnSuccess);
    assert(d.serviceStationTX(nowMs)&&r->txInFlight&&!r->inFlightEAPOL&&!r->inFlightManagement);
    const auto plan=r->inFlightRates;assert(plan.used&&plan.used<=4);
    const auto *desc=reinterpret_cast<const T::Descriptor *>(txTestBytes);
    unsigned tries=0,final=plan.used-1;bool ack=false;
    for(unsigned j=0;j<plan.used;++j){
        assert(((desc->control[2]>>(16+4*j))&15U)==plan.series[j].tries);
        assert(((desc->control[3]>>(8*j))&255U)==plan.series[j].rate);
        tries+=plan.series[j].tries;
        if(!ack&&RC::kbps(plan.series[j].rate)<=limit){final=j;ack=true;}
    }
    assert(tries>=plan.used&&tries<=7&&(txTestBytes[2049]&0x40U)); // real CCMP MPDU
    finish(d,final,ack,ack?0:plan.series[final].tries-1);
    assert(r->active&&r->stationLink&&r->security->authorized);
}
int main(){
    Ath9kPCIDevice d;auto *r=station(d,true);
    uint8_t ether[1514]={};memcpy(ether,r->station.config.bssid,6);memcpy(ether+6,r->station.config.mac,6);ether[12]=8;
    for(unsigned i=0;i<160;++i)transmit(d,ether,sizeof(ether),54000);
    assert(RC::kbps(r->station.dataRate)==54000&&r->rateControl.probeACKs);
    const auto fallbackBefore=r->rateControl.fallbackACKs;
    for(unsigned i=0;i<96;++i)transmit(d,ether,sizeof(ether),12000);
    assert(RC::kbps(r->station.dataRate)<=12000&&r->rateControl.fallbackACKs>fallbackBefore);
    for(unsigned i=0;i<512;++i)transmit(d,ether,sizeof(ether),54000);
    assert(RC::kbps(r->station.dataRate)==54000&&r->txACKed==768&&!r->txFailed&&!r->txTimeouts);
    assert(r->txRetryEstimate&&r->txFinalSeries[1]+r->txFinalSeries[2]+r->txFinalSeries[3]);
    // FIFO/filter failures are transport evidence, not RF training samples.
    assert(d.networkOutputStatus(ether,sizeof(ether))==kIOReturnSuccess&&d.serviceStationTX(nowMs));
    const auto stats=r->rateControl;finish(d,0,false,0,4);
    for(unsigned i=0;i<RC::count;++i)assert(r->rateControl.stats[i].attempts==stats.stats[i].attempts);
    // Permanent frame errors must be distinguishable from queue backpressure.
    assert(d.networkOutputStatus(nullptr,64)==kIOReturnBadArgument);
    assert(d.networkOutputStatus(ether,13)==kIOReturnBadArgument);
    uint8_t alien[64]={};memcpy(alien,ether,14);alien[6]^=0x10;
    assert(d.networkOutputStatus(alien,sizeof(alien))==kIOReturnBadArgument);
    for(unsigned i=0;i<R::txCapacity-2;++i)assert(d.networkOutputStatus(ether,64)==kIOReturnSuccess);
    assert(d.networkOutputStatus(ether,64)==kIOReturnNoResources);
    assert(d.serviceStationTX(nowMs));finish(d,0,true);
    assert(d.networkOutputStatus(ether,64)==kIOReturnSuccess&&writableCalls>=770);
    r->txCount=0;
    // Accepted TX bytes and delivered RX bytes have explicit boundaries;
    // the sampled counters are not a claim about WAN speed or RF airtime.
    nowMs+=1000;d.servicePassiveRX(false);const auto at=r->throughputAtMs;
    const auto beforeRX=r->ethernetRXBytes,beforeTX=r->ethernetTXBytes;
    assert(d.networkOutputStatus(ether,64)==kIOReturnSuccess);
    Ath9kPCIDevice::deliverStationEthernet(&d,ether,64);assert(deliveries==1);
    nowMs+=1000;d.servicePassiveRX(false);
    assert(at&&r->ethernetRXBytes==beforeRX+64&&r->ethernetTXBytes==beforeTX+64);
    assert(r->rxBitsPerSecond==512&&r->txBitsPerSecond==512);
    assert(r->bankRecycles==0&&r->dmaResetAttempts==0&&linkChanges==1&&(pciCommand&6U)==6U);
    assert(numbers[static_cast<OSNumber *>(properties["Ath9kStationDataRateKbps"])]==54000);
    d.networkEnable(false);d.stopPassiveRX("multirate-test-complete");d.releasePassiveRX();
    assert(!dmaBytes&&!txTestBytes);
    // An explicit opt-out preserves the older one-rate descriptor path.
    Ath9kPCIDevice old;auto *o=station(old,false);
    assert(old.networkOutputStatus(ether,64)==kIOReturnSuccess&&old.serviceStationTX(nowMs));
    const auto *desc=reinterpret_cast<const T::Descriptor *>(txTestBytes);
    assert(!o->inFlightRates.used&&desc->control[2]==((7U<<16)|0x8000U)&&desc->control[3]==o->station.dataRate);
    finish(old,0,true);assert(!o->rateControl.submitted);
    old.networkEnable(false);old.stopPassiveRX("rate-optout-test-complete");old.releasePassiveRX();
    std::puts("Actual multirate adapter: CCMP data promotes to 54 Mbps, falls back at 12 Mbps and recovers; final-series ACK/retries, FIFO isolation, typed queue errors, byte samples, stable RX and one-rate opt-out passed");
}
