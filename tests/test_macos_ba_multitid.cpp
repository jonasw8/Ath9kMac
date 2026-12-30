#include "HTAdapterFixture.hpp"
static void enqueue(Ath9kPCIDevice &d,unsigned dscp){uint8_t p[128]={};memcpy(p,v_ap,6);memcpy(p+6,v_sta,6);p[12]=8;p[14]=0x45;p[15]=uint8_t(dscp<<2);assert(d.networkOutput(p,sizeof(p)));}
int main(){
 for(bool indirect:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,true,indirect);authorize(d);r->blockAck.tx.disabled=true;
  enqueue(d,46);assert(r->txInFlight&&r->txSlots[0].management&&r->blockAck.transmit(6).pending);
  const auto *body=deviceTXBytes()+2048+24;assert(body[0]==3&&body[1]==0&&((H::le16(body+3)>>2)&15U)==6);
  const auto token=r->blockAck.transmit(6).token;finishSingle(d);
  enqueue(d,0);assert(r->txInFlight&&!r->txSlots[0].management&&!r->txSlots[0].tid&&r->activeTXQueue==0);
  finishSingle(d); // A pending VO BA must not block the BE stream.
  uint8_t reply[64];management(r,reply);reply[24]=3;reply[25]=1;reply[26]=token;
  H::put16(reply+29,uint16_t(2U|(6U<<2)|(64U<<6)));
  assert(d.receiveHTManagement(reply,33)&&r->blockAck.transmit(6).active&&!r->blockAck.tx.active);
  r->txServicing=true;enqueue(d,46);enqueue(d,46);r->txServicing=false;
  assert(d.serviceStationTX(nowMs)&&r->txAggregate&&r->txBatchCount==3&&r->activeTXQueue==3);
  for(unsigned i=0;i<3;++i)assert(r->txSlots[i].tid==6);
  const auto pn=r->security->ccmp.txPN;
  auto *last=reinterpret_cast<T::Descriptor *>(deviceTXBytes()+(r->txBatchCount-1)*R::txSlotStride);
  last->status[0]=0x40000000U;last->status[1]=1;last->status[3]=7;last->status[9]=1U|(6U<<28);
  mmio[0x0840/4]=0;++nowMs;assert(d.serviceStationTX(nowMs,false));
  assert(!r->htTXWrongTID&&!r->txCount&&r->stationLink&&r->security->ccmp.txPN==pn&&r->txACCompleted[3]==4);
  d.stopPassiveRX("multi-tid-end");d.releasePassiveRX();
 }
 puts("BA adapter: VO ADDBA while BE continues, TID6 aggregation/completion on QCU3 and preserved CCMP PN in both DMA models passed");
}
