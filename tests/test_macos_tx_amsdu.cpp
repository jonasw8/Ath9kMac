#include "HTAdapterFixture.hpp"
static unsigned subframes=0;
static void msdu(void *,const uint8_t *p,size_t n){assert(n==300&&p[12]==8&&p[19]==subframes);++subframes;}
int main(){
 for(bool indirect:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,true,indirect);r->station.config.amsduEnabled=true;authorize(d);r->blockAck.tx.active=true;
  if(indirect){r->txHead=R::txCapacity-2;r->station.dataSequence[0]=4094;}
  const unsigned firstSequence=r->station.dataSequence[0];
  uint8_t ether[1514]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
  r->txServicing=true;for(unsigned i=0;i<3;++i){ether[19]=uint8_t(i);assert(d.networkOutput(ether,300));}
  assert(d.networkOutput(ether,sizeof(ether)));r->txServicing=false;
  assert(!r->security->ccmp.txPN&&r->txCount==4);
  assert(d.serviceStationTX(nowMs)&&r->txInFlight&&!r->txAggregate&&r->txBatchCount==1);
  assert(r->txAMSDUs==1&&r->txAMSDUMSDUs==3&&r->security->ccmp.txPN==1&&r->txCount==1&&r->station.dataSequence[0]==((firstSequence+2)&4095U));
  auto frame=wire(r,0);assert(frame[24]&0x80U);Ath9k::CCMP::State ap;ap.pairwise.install(r->security->supplicant.keys.pairwise);
  uint8_t plain[2048],scratch[1514];const auto length=Ath9k::CCMP::decrypt(ap,frame.data(),frame.size(),plain,sizeof(plain));assert(length);
  plain[1]=2;memcpy(plain+10,v_ap,6);subframes=0;
  assert(Ath9k::RXData::amsdu(plain,length,v_ap,v_ap,scratch,nullptr,msdu)&&subframes==3);
  finishSingle(d);assert(d.serviceStationTX(nowMs)&&r->txInFlight&&!r->txAggregate);
  frame=wire(r,0);assert(!(frame[24]&0x80U)&&(W::le16(frame.data()+22)>>4)==((firstSequence+1)&4095U));
  assert(r->security->ccmp.txPN==2&&Ath9k::CCMP::decrypt(ap,frame.data(),frame.size(),plain,sizeof(plain)));
  finishSingle(d);assert(r->active&&r->stationLink&&!r->txCount&&r->ccmpEncryptCalls==2);
  d.stopPassiveRX("amsdu-end");d.releasePassiveRX();
 }
 puts("TX A-MSDU runtime: three MSDUs/one protected MPDU, one PN at wire time, no A-MSDU-in-A-MPDU, preserved SSN order and second queued packet in both DMA models passed");
}
