#include "HTAdapterFixture.hpp"
namespace PS=Ath9k::PowerSave;
static bool canWake=true;
static void networkSleep(){
 if(mmio[0x704c/4]==2)mmio[0x7044/4]=1;
 else if((mmio[0x704c/4]&1)&&canWake)mmio[0x7044/4]=2;
}
static void tim(Ath9kPCIDevice &d,bool unicast=false){
 auto *r=d._passiveRX;uint8_t p[128]={};p[0]=0x80;p[32]=100;p[34]=0x11;
 memset(p+4,0xff,6);memcpy(p+10,v_ap,6);memcpy(p+16,v_ap,6);
 const uint64_t tsf=1024000;for(unsigned i=0;i<8;++i)p[24+i]=uint8_t(tsf>>(i*8));
 const uint8_t ies[]={0,3,'A','P','1',1,4,0x82,0x84,0x8b,0x96,3,1,1,5,4,1,2,0,uint8_t(unicast?128:0)};
 memcpy(p+36,ies,sizeof(ies));memcpy(p+36+sizeof(ies),v_rsn,sizeof(v_rsn));
 packet(r,r->cursor,p,36+sizeof(ies)+sizeof(v_rsn));d.drainPassiveRX(1);
 assert(r->powerSave.beacon.valid&&r->powerSave.beacon.unicast==unicast&&r->powerSave.beacon.aid==7);
 mmio[0x804c/4]=uint32_t(tsf+201000);mmio[0x8050/4]=0;
}
static void enter(Ath9kPCIDevice &d,R *r){
 tim(d);const auto pn=r->security->ccmp.txPN;nowMs+=201;
 assert(d.serviceStationTX(nowMs)&&r->txInFlight&&r->powerSave.phase==PS::Phase::Entering);
 assert(!r->radioDozing&&r->txSlots[0].powerNull==PS::Null::Enter&&r->txSlots[0].length==24);
 assert(deviceTXBytes()[2048]==0x48&&deviceTXBytes()[2049]==0x11&&r->security->ccmp.txPN==pn);
 assert(mmio[0x80d8/4]==(1U<<21)&&(mmio[0x8240/4]&0x31)==0x31);
 d.sleepStationRadio();assert(!r->radioDozing); // Never before the peer ACK.
 finishSingle(d);assert(r->powerSave.phase==PS::Phase::Dozing&&r->powerSave.entries==1);
 const unsigned before=syncOut;d.sleepStationRadio();assert(r->radioDozing&&r->stationPowerBit&&mmio[0x704c/4]==2);
 assert(mmio[0x7044/4]==1&&(mmio[0x8004/4]&0x40000)&&pciCommand&4U);
 assert(syncOut==before&&allocations==2&&mappings==2&&!unmaps&&!frees);
}
int main(){
 for(bool indirect:{false,true})for(unsigned scenario=0;scenario<6;++scenario){
  Ath9kPCIDevice d;auto *r=ready(d,true,indirect);r->station.config.powerSave=true;authorize(d);
  assert(r->powerSave.enabled);r->blockAck.tx.active=true;ioObserver=networkSleep;canWake=true;enter(d,r);
  const auto pn=r->security->ccmp.txPN;const auto outstanding=r->txOutstanding();
  if(scenario>=4){
   r->station.uapsdRequested=r->station.htPeer.uapsd=true;
   assert(d.wakeStationRadio()&&d.serviceStationTX(nowMs)&&r->txInFlight);
   assert(r->txSlots[0].powerNull==PS::Null::Trigger&&r->txSlots[0].length==26);
   assert(deviceTXBytes()[2048]==0xc8&&r->powerSave.servicePeriod);
   finishSingle(d);d.sleepStationRadio();assert(!r->radioDozing&&r->powerSave.triggers==1);
   if(scenario==4){
    uint8_t end[26]={0xc8,2};memcpy(end+4,v_sta,6);memcpy(end+10,v_ap,6);end[24]=16;
    end[15]^=1;assert(!d.receiveStationData(end,26,false)&&r->powerSave.servicePeriod);
    end[15]^=1;assert(d.receiveStationData(end,26,false)&&r->powerSave.eosp==1);
    assert(!r->powerSave.servicePeriod&&!d.receiveStationData(end,26,false));
    r->powerSave.exitNeeded=true;
   }else nowMs+=41;
   assert(d.serviceStationTX(nowMs)&&r->powerSave.phase==PS::Phase::Exiting);
   assert(r->powerSave.triggerTimeouts==unsigned(scenario==5));
   finishSingle(d);assert(r->security->ccmp.txPN==pn);
   ioObserver=nullptr;d.stopPassiveRX("uapsd");d.releasePassiveRX();continue;
  }
  if(scenario==2){
   d.setPowerState(0,&d);assert(!d._devicePowerOn&&!r->radioDozing&&!r->lease&&!r->active);
   assert(!r->retainedForSafety&&!frees&&!unmaps);uint32_t unused=0;
   assert(!Ath9kPCIDevice::passiveRead32(&d,0x7044,&unused));
   ioObserver=nullptr;d.releasePassiveRX();continue;
  }
  if(scenario==3){
   canWake=false;assert(!d.wakeStationRadio()&&r->radioDozing);
   assert(r->txOutstanding()==outstanding&&r->security->ccmp.txPN==pn&&!frees&&!unmaps&&mappings==2);
   canWake=true;assert(d.wakeStationRadio()&&!r->radioDozing);r->powerSave.exitNeeded=true;
  }
  if(scenario==1){
   tim(d,true); // Valid TIM for this AID asks the AP to release buffering.
   assert(d.serviceStationTX(nowMs)&&r->txInFlight);
  }else{
   uint8_t ether[64]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
   assert(d.networkOutput(ether,sizeof(ether))&&r->txInFlight);
   assert(r->security->ccmp.txPN==pn+1&&r->txCount==1);
  }
  assert(!r->radioDozing&&mmio[0x7044/4]==2&&r->powerSave.phase==PS::Phase::Exiting);
  assert(r->txSlots[0].powerNull==PS::Null::Exit&&deviceTXBytes()[2049]==1);
  const auto afterQueue=r->security->ccmp.txPN;finishSingle(d);
  assert(r->powerSave.phase==PS::Phase::Awake&&r->powerSave.exits==1);
  assert(d.serviceStationTX(nowMs));if(r->txInFlight)finishSingle(d);
  assert(r->security->ccmp.txPN==afterQueue&&r->stationLink&&r->active&&!r->txCount);
  assert(!(mmio[0x8004/4]&0x40000));ioObserver=nullptr;
  d.stopPassiveRX("station-power-test");d.releasePassiveRX();
 }
 puts("Station PS adapter: AP-ACK entry, real AR9287 doze/wake, TIM/data exit before payload, PN preservation, D3 ordering and retained mappings on wake failure passed in both DMA models");
}
