#include "HTAdapterFixture.hpp"
int main(){
 for(bool indirect:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,true,indirect);authorize(d);
  r->blockAck.tx.disabled=true;
  auto &tx=r->blockAck.transmit(6);tx.active=true;tx.timeoutTU=100;tx.lastActivity=nowMs;
  auto &rx=r->blockAck.rx[5];rx.active=true;rx.timeoutTU=100;rx.lastActivity=nowMs;
  r->blockAck.rx[1].active=true; // A different TID has no inactivity timeout.
  assert(r->reorder.start(5,4094,64));
  uint8_t held[64]={0x88,2};held[24]=5;W::put16(held+22,4095U<<4);
  assert(r->reorder.accept(5,held,sizeof(held),nowMs,&d,Ath9kPCIDevice::deliverOrderedStationData));
  assert(r->reorder.buffered==1);
  nowMs+=103;r->station.lastBeacon=nowMs;
  const auto pn=r->security->ccmp.txPN;
  assert(d.serviceStationTX(nowMs)&&r->txInFlight&&r->txSlots[0].management);
  assert(!tx.active&&!rx.active&&r->blockAck.rx[1].active&&!r->reorder.tids[5].active);
  assert(r->blockAck.expiredTX==1&&r->blockAck.expiredRX==1&&r->reorder.discarded==1);
  assert(r->security->ccmp.txPN==pn&&r->stationLink);
  const auto *body=deviceTXBytes()+2048+24;
  assert(body[0]==3&&body[1]==2&&((H::le16(body+2)>>12)&15U)==6&&(H::le16(body+2)&0x800U));
  finishSingle(d);assert(d.serviceStationTX(nowMs)&&r->txInFlight);
  body=deviceTXBytes()+2048+24;
  assert(body[0]==3&&body[1]==2&&((H::le16(body+2)>>12)&15U)==5&&!(H::le16(body+2)&0x800U));
  finishSingle(d);assert(d.serviceStationTX(nowMs)&&!r->txInFlight&&!tx.pending);
  // A busy TX agreement refreshes when sent, before any ACK completion.
  tx.active=true;tx.timeoutTU=100;tx.lastActivity=nowMs;
  uint8_t ether[128]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
  ether[14]=0x45;ether[15]=46U<<2;
  nowMs+=50;assert(d.networkOutput(ether,sizeof(ether))&&r->txInFlight&&tx.lastActivity==nowMs);
  auto *ds=reinterpret_cast<T::Descriptor *>(deviceTXBytes());
  ds->status[9]=1;ds->status[1]=0x102;mmio[0x0840/4]=0;
  assert(d.serviceStationTX(nowMs,false));
  nowMs+=60;r->station.lastBeacon=nowMs;assert(d.serviceStationTX(nowMs)&&tx.active);
  d.stopPassiveRX("ba-timeouts-end");d.releasePassiveRX();
 }
 puts("BA runtime timers: independent TX/RX TU expiry, DELBA direction, old reorder ciphertext discarded, unchanged CCMP PN and activity refreshed before ACK in both DMA models passed");
}
