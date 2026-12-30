#include "HTAdapterFixture.hpp"
static R *setup(Ath9kPCIDevice &d){auto *r=ready(d,true,true);authorize(d);assert(d.serviceStationTX(nowMs));finishSingle(d);
 uint8_t action[64];management(r,action);action[24]=3;action[25]=1;action[26]=r->blockAck.tx.token;
 H::put16(action+29,uint16_t(2U|(16U<<6)));assert(d.receiveHTManagement(action,33));return r;}
static void batch(Ath9kPCIDevice &d,unsigned frames=2){auto *r=d._passiveRX;uint8_t ether[1514]={};
 memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;r->txServicing=true;
 for(unsigned i=0;i<frames;++i)assert(d.networkOutput(ether,sizeof(ether)));
 r->txServicing=false;r->htRateControl.sinceProbe=0;
 assert(d.serviceStationTX(nowMs)&&r->txAggregate);}
int main(){
 for(unsigned fault:{0U,1U,2U,4U}){Ath9kPCIDevice d;auto *r=setup(d);batch(d);const auto pn=r->security->ccmp.txPN;
  auto *last=reinterpret_cast<T::Descriptor *>(deviceTXBytes()+(r->txBatchCount-1)*R::txSlotStride);
  if(fault==0)failTXReadAt=txDMAReads+1;
  if(fault==1){last->status[9]=1;failTXReadAt=txDMAReads+2;}
  if(fault==2)last->status[9]=0xdeadbeef;
  if(fault==4){last->status[9]=1;last->status[0]=0x40000000;last->status[1]=1;failTXReadAt=txDMAReads+3;}
  mmio[0x0840/4]=mmio[0x0a00/4]=0;
  assert(!d.serviceStationTX(nowMs,false)&&r->security->ccmp.txPN==pn);
  assert(!r->htTXRetried&&!r->htRateControl.stats[0].attempts);
  failTXReadAt=0;d.stopPassiveRX("injected-ht-fault");d.releasePassiveRX();
 }
 // A bitmap alongside a transport failure is not an RF ACK and must not
 // train the rate estimator. Retries keep the original encrypted payload.
 Ath9kPCIDevice transport;auto *tr=setup(transport);batch(transport);
 const auto transportACKs=tr->txACKed;
 auto *bad=reinterpret_cast<T::Descriptor *>(deviceTXBytes()+(tr->txBatchCount-1)*R::txSlotStride);
 bad->status[0]=0x40000000U;bad->status[1]=5;bad->status[3]=3;bad->status[9]=1;
 mmio[0x0840/4]=mmio[0x0a00/4]=0;
 assert(transport.serviceStationTX(nowMs,false)&&tr->txACKed==transportACKs&&tr->htTXRetried==2);
 for(unsigned i=0;i<16;++i)assert(!tr->htRateControl.stats[i].attempts&&tr->txHTTraffic[i].attempts==0);
 assert(tr->txHTTraffic[0].transportErrors==2);
 transport.stopPassiveRX("ht-transport-fault");transport.releasePassiveRX();
 // A DONE/TxOK without a BA bitmap cannot acknowledge an aggregate.
 Ath9kPCIDevice noBA;auto *r=setup(noBA);batch(noBA);const auto acked=r->txACKed;
 finishAggregate(noBA,0,~uint64_t(0),false);assert(r->txACKed==acked&&r->htTXNoBA==1&&r->htTXRetried==2);
 const auto pn=r->security->ccmp.txPN;
 // Two bounded software retries, followed by a BAR to release the peer's
 // receive window. The BAR has a BA response duration, not an ACK duration.
 for(unsigned retry=0;retry<2;++retry){assert(noBA.serviceStationTX(nowMs)&&r->txAggregate);finishAggregate(noBA,0,0,false);}
 assert(r->txBAProgressPending&&r->htTXRetried==4&&r->security->ccmp.txPN==pn);
 assert(noBA.serviceStationTX(nowMs)&&r->txInFlight&&!r->txAggregate);
 const auto *ds=reinterpret_cast<T::Descriptor *>(deviceTXBytes());assert((ds->control[0]&4095U)==24&&deviceTXBytes()[2048]==0x84);
 assert(W::le16(deviceTXBytes()+2050)==458&&W::le16(deviceTXBytes()+2066)==32);finishSingle(noBA);
 // Retried old sequence and new sequence beyond the negotiated BA window
 // must not be placed in the same aggregate.
 batch(noBA);finishAggregate(noBA,2,1);assert(r->txCount==1);
 uint8_t ether[64]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
 r->station.dataSequence[0]=40;r->txServicing=true;assert(noBA.networkOutput(ether,sizeof(ether)));r->txServicing=false;
 assert(noBA.serviceStationTX(nowMs)&&!r->txAggregate&&r->txBatchCount==1);
 const auto mcs=r->txSlots[0].primaryRate&15U;const auto bytes=r->txHTTraffic[mcs].bytes;
 const auto length=r->txSlots[0].length;finishSingle(noBA);
 assert(r->txHTTraffic[mcs].bytes==bytes+length); // MAC bytes exclude the DMA QoS pad.
 noBA.stopPassiveRX("ht-negative-end");noBA.releasePassiveRX();
 std::puts("Actual HT faults: status/image/retry DMA failures, poison rejection, missing BA never ACKed, bounded same-PN retries, BAR duration and negotiated-window gaps passed");
}
