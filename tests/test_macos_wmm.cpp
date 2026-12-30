#include "HTAdapterFixture.hpp"
static void enqueue(Ath9kPCIDevice &d,unsigned dscp,unsigned marker){
 uint8_t ether[128]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;ether[14]=0x45;ether[15]=uint8_t(dscp<<2);ether[16]=uint8_t(marker);
 assert(d.networkOutput(ether,sizeof(ether)));
}
int main(){
 for(bool indirect:{false,true})for(bool ht:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,true,indirect);authorize(d);r->station.wmmActive=true;r->station.htActive=ht;for(unsigned tid=0;tid<16;++tid)r->blockAck.transmit(tid).disabled=true;
  r->station.htPeer.ac[1].aifs=7;r->station.htPeer.ac[2].cwMin=7;r->station.htPeer.ac[2].cwMax=15;
  r->station.htPeer.ac[2].txop=94;r->station.htPeer.ac[3].cwMin=3;r->station.htPeer.ac[3].cwMax=7;r->station.htPeer.ac[3].txop=47;
  r->txServicing=true;enqueue(d,0,10);enqueue(d,8,20);enqueue(d,32,30);enqueue(d,46,40);r->txServicing=false;
  assert(d.serviceStationTX(nowMs)&&r->wmmConfigured&&r->txQueues==15&&r->htRuntimeConfigured==ht);
  assert(mmio[0x1044/4]==(15U|(1023U<<10)|(7U<<20))&&mmio[0x10c8/4]==(0x100000U|94U*32U));
  const unsigned expected[4]={3,2,0,1},tids[4]={6,4,0,1};
  for(unsigned i=0;i<4;++i){assert(r->txInFlight&&r->txBatchCount==1&&!r->txAggregate);
   assert(r->activeTXQueue==expected[i]&&mmio[0x0840/4]==(1U<<expected[i]));
   assert(mmio[(0x0800+4*expected[i])/4]==r->txDescriptorDMAs[0]&&r->txSlots[0].tid==tids[i]);
   const auto bytes=wire(r,0);assert((bytes[24]&15U)==tids[i]);
   finishSingle(d);if(i<3)assert(d.serviceStationTX(nowMs));}
  for(unsigned q=0;q<4;++q)assert(r->txACSubmitted[q]==1&&r->txACCompleted[q]==1);
  assert(r->security->ccmp.txPN==4&&!r->txCount&&r->active&&r->stationLink);
  d.stopPassiveRX("wmm-end");d.releasePassiveRX();
 }
 // A pending frame in any owned queue prevents reuse, even with QCU disabled.
 for(unsigned q=1;q<4;++q){
  Ath9kPCIDevice d;auto *r=ready(d,true);authorize(d);for(unsigned tid=0;tid<16;++tid)r->blockAck.transmit(tid).disabled=true;
  assert(d.serviceStationTX(nowMs)&&r->txQueues==15);
  mmio[(0x0a00+4*q)/4]=1;assert(!d.stopStationTX(false)&&!r->txStopVerified);
  assert(!T::resettablePending(r->latestTXStopReport));
  mmio[(0x0a00+4*q)/4]=0;r->txBlocked=false;d.stopPassiveRX("wmm-proof-end");d.releasePassiveRX();
 }
 puts("WMM runtime: legacy/HT four QCU/DCUs, EDCA/TXOP, weighted order and per-TID encrypted headers without PN reuse; every extra pending queue blocks stop/reuse");
}
