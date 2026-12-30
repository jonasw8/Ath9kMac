#include "HTAdapterFixture.hpp"
static void mixedTX(bool indirect,bool eapolFirst){
 Ath9kPCIDevice d;auto *r=ready(d,true,indirect);authorize(d);
 r->blockAck.tx.active=true;r->blockAck.tx.window=16;
 r->station.htPeer.cwMin=31;
 assert(d.serviceStationTX(nowMs)&&r->htRuntimeConfigured&&!r->txInFlight);
 auto &fast=r->htRateControl.stats[7];fast.successes=10;fast.probability=1024;
 r->htRateControl.stats[5].probability=896; // MCS11 wins over MCS5 for the same PHY speed.

 uint8_t ether[1514]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
 r->txServicing=true;
 if(!eapolFirst)assert(d.networkOutput(ether,sizeof(ether)));
 ether[12]=0x88;ether[13]=0x8e;assert(d.networkOutput(ether,sizeof(ether)));
 ether[12]=8;ether[13]=0;
 if(eapolFirst)assert(d.networkOutput(ether,sizeof(ether)));
 assert(d.networkOutput(ether,sizeof(ether)));
 r->txServicing=false;
 const auto pn=r->security->ccmp.txPN;

 // Kernel EAPOL goes through the Ethernet entry point and has no QoS
 // header. It must never be packed as a data MPDU in the TID 0 aggregate.
 assert(d.serviceStationTX(nowMs)&&r->active&&r->stationLink&&r->txInFlight);
 assert(!r->txAggregate&&r->txBatchCount==1&&r->txSlots[0].eapol&&r->txCount==2);
 assert((deviceTXBytes()[2048]&0xfcU)==8U);
 finishSingle(d);assert(d.serviceStationTX(nowMs)&&r->txInFlight&&r->txAggregate);
 // Two large MPDUs with CWmin 31 cannot also reserve MCS0 in 6 ms.
 // The spare attempt belongs to the primary and is charged to the same budget.
 const auto &plan=r->txSlots[0].rates;
 assert(r->txBatchCount==2&&plan.used==3);
 const uint8_t rates[]={135,134,139},tries[]={2,1,1};
 Ath9k::HT20::RetrySegment actual(31,1023),original(31,1023);
 const unsigned bytes=2U*(r->txSlots[0].length+8U);
 for(unsigned i=0;i<3;++i){
  assert(plan.series[i].rate==rates[i]&&plan.series[i].tries==tries[i]);
  const unsigned cost=Ath9k::HT20::duration(rates[i],bytes,plan.sgi(i),plan.wide(i))+
                      Ath9k::LegacyTXPolicy::duration(0x0b,32);
  assert(original.add(cost));
  for(unsigned j=0;j<tries[i];++j)assert(actual.add(cost));
 }
 assert(!original.add(Ath9k::HT20::duration(128,bytes,r->htRateControl.shortGI,r->htRateControl.wide)));
 finishAggregate(d,0,3);
 assert(r->stationLink&&r->security->ccmp.txPN==pn&&!r->txCount&&!r->runtimeRecoveryRequests);
 d.stopPassiveRX("mixed-tx-end");d.releasePassiveRX();
}
static void qosBoundary(bool indirect){
 Ath9kPCIDevice d;auto *r=ready(d,true,indirect);authorize(d);
 r->blockAck.tx.active=true;r->blockAck.tx.window=16;
 assert(d.serviceStationTX(nowMs)&&r->htRuntimeConfigured&&!r->txInFlight);

 uint8_t ether[180]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
 r->txServicing=true;
 assert(d.networkOutput(ether,sizeof(ether))&&d.networkOutput(ether,sizeof(ether)));
 // A previously queued non-QoS data frame can survive a peer mode update.
 r->station.htActive=r->station.wmmActive=false;
 assert(d.networkOutput(ether,sizeof(ether)));
 r->station.htActive=true;
 assert(d.networkOutput(ether,sizeof(ether)));
 r->txServicing=false;

 assert(d.serviceStationTX(nowMs)&&r->txAggregate&&r->txBatchCount==2&&r->txCount==2);
 finishAggregate(d,0,3);
 assert(d.serviceStationTX(nowMs)&&r->txInFlight&&!r->txAggregate&&r->txBatchCount==1&&r->txCount==1);
 assert(deviceTXBytes()[2048]==0x08&&!r->txSlots[0].eapol);
 finishSingle(d);assert(d.serviceStationTX(nowMs)&&r->txInFlight&&!r->txAggregate);
 finishSingle(d);assert(r->stationLink&&!r->txCount&&r->security->ccmp.txPN==4);
 d.stopPassiveRX("qos-boundary-end");d.releasePassiveRX();
}
static void largeRX(bool indirect){
 Ath9kPCIDevice d;auto *r=ready(d,false,indirect);
 assert(r->station.config.htAMPDUParameters==0x1b);
 r->station.htActive=r->station.wmmActive=true;
 r->station.htPeer.ht=r->station.htPeer.wmm=r->station.htPeer.operation=true;
 r->station.htPeer.rxMCS=0xffff;
 assert(r->reorder.start(0,4091,64));
 // The 2-byte gap in DMA is removed before reordering. Each air MPDU
 // occupies 1015 + 4 (FCS) + 4 (delimiter) bytes and one byte between MPDUs.
 uint8_t image[1017]={0x88,2};
 memcpy(image+4,v_sta,6);memcpy(image+10,v_ap,6);memcpy(image+16,v_ap,6);
 image[28]=image[29]=0xaa;image[30]=3;image[34]=8;
 constexpr unsigned groups=32;
 static_assert(groups*64>=2*R::count,"wrap the complete descriptor ring twice");
 for(unsigned group=0;group<groups;++group){
  for(unsigned j=0;j<64;++j){
   const unsigned i=(group*64+j)%R::count;
   H::put16(image+22,uint16_t(((4091U+group*64+63-j)&4095U)<<4));
   packet(r,i,image,sizeof(image));
   auto *ds=reinterpret_cast<Ath9k::AR9002LegacyRX::DMADescriptor *>(deviceRXBytes()+i*R::stride);
   ds->hw[0]=0x87000000U;
   ds->hw[8]|=0x20000U|(j==63?0:0x10000U);
  }
  d.drainPassiveRX(32);
  assert(delivered==group*64);
  d.drainPassiveRX(32);
  assert(delivered==(group+1)*64&&r->active&&r->stationLink);
 }
 assert(!r->errors&&!r->dmaResetAttempts&&r->htRXAggregates==groups);
 assert(r->htRXSubframes==groups*64&&r->htRXAggregateDMABytes==groups*64*(sizeof(image)+4));
 d.stopPassiveRX("large-rx-end");d.releasePassiveRX();
}
int main(){
 for(bool indirect:{false,true}){
  largeRX(indirect);
  mixedTX(indirect,true);mixedTX(indirect,false);qosBoundary(indirect);
 }
 for(bool indirect:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,true,indirect);authorize(d);
  assert(d.serviceStationTX(nowMs)&&r->txInFlight&&r->txSlots[0].management&&r->blockAck.tx.pending);
  assert((mmio[0x803c/4]&0x400U)&&r->htRuntimeConfigured);const auto token=r->blockAck.tx.token;
  finishSingle(d);uint8_t action[64];management(r,action);action[24]=3;action[25]=1;action[26]=token;
  H::put16(action+29,uint16_t(2U|(16U<<6)));assert(d.receiveHTManagement(action,33)&&r->blockAck.tx.active);
  management(r,action);action[24]=3;action[25]=0;action[26]=9;H::put16(action+27,uint16_t(3U|(64U<<6)));
  assert(d.receiveHTManagement(action,33)&&r->reorder.tids[0].active);
  assert(d.serviceStationTX(nowMs));finishSingle(d);
  uint8_t ether[1514]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
  r->txServicing=true;for(unsigned i=0;i<3;++i)assert(d.networkOutput(ether,sizeof(ether)));r->txServicing=false;
  assert(d.serviceStationTX(nowMs)&&r->txAggregate&&r->txBatchCount==2);
  const auto first=wire(r,0),second=wire(r,1);assert(first[0]==0x88&&(first[1]&0x40U)&&r->security->ccmp.txPN==3);
  auto *firstDS=reinterpret_cast<T::Descriptor *>(deviceTXBytes());auto *lastDS=reinterpret_cast<T::Descriptor *>(deviceTXBytes()+R::txSlotStride);
  assert((firstDS->control[1]&0x60000000U)==0x60000000U&&(firstDS->control[6]&0xffffU)>3000);
  assert((lastDS->control[1]&0x60000000U)==0x40000000U&&!lastDS->control[2]&&!lastDS->control[6]);
  const auto pn=r->security->ccmp.txPN;finishAggregate(d,0,1);
  assert(r->htTXPartialBA==1&&r->htTXRetried==1&&r->txCount==2&&!r->txInFlight&&r->security->ccmp.txPN==pn);
  assert(d.serviceStationTX(nowMs)&&r->txAggregate);const auto retry=wire(r,0);
  assert((retry[1]&8U)&&retry.size()==second.size()&&W::le16(retry.data()+22)==W::le16(second.data()+22));
  assert(!memcmp(retry.data()+26,second.data()+26,second.size()-26));finishAggregate(d,1,3);
  assert(r->htTXAggregates==2&&r->htTXSubframes==4&&!r->txCount&&r->security->ccmp.txPN==3);
  // Two authenticated AP packets arrive reversed. Decrypt/replay commits
  // occur in sequence order, after removal of the hardware QoS pad.
  Ath9k::CCMP::State peer;peer.pairwise.install(r->security->supplicant.keys.pairwise);
  std::vector<uint8_t> encrypted[2];uint8_t plain[128]={0x88,2};memcpy(plain+4,v_sta,6);memcpy(plain+10,v_ap,6);memcpy(plain+16,v_ap,6);
  const uint8_t snap[]={0xaa,0xaa,3,0,0,0,8,0};memcpy(plain+26,snap,8);
  for(unsigned i=0;i<2;++i){W::put16(plain+22,uint16_t(i<<4));uint8_t output[128];
   const auto n=Ath9k::CCMP::encrypt(peer,plain,84,output,sizeof(output));assert(n==100);encrypted[i].assign(output,output+n);}
  const auto received=r->ethernetRX;for(unsigned i=0;i<2;++i){const auto &source=encrypted[1-i];uint8_t padded[128]={};
   memcpy(padded,source.data(),26);memcpy(padded+28,source.data()+26,source.size()-26);packet(r,r->cursor,padded,source.size()+2);
   auto *ds=reinterpret_cast<Ath9k::AR9002LegacyRX::DMADescriptor *>(deviceRXBytes()+r->cursor*R::stride);ds->hw[8]|=i?0x20000U:0x30000U;
   ds->hw[0]=(ds->hw[0]&0x00ffffffU)|((i?0x87U:0x8fU)<<24);ds->hw[3]=1;
   d.drainPassiveRX(1);if(!i)assert(r->ethernetRX==received&&r->reorder.buffered==1&&!r->linkRXRateKbps);}
  assert(r->ethernetRX==received+2&&r->security->ccmp.pairwise.replay[0]==2&&!r->security->ccmp.replayErrors);
  assert(r->linkRXRateKbps==144444);
  // Pairwise key replacement keeps the negotiated BA session but discards
  // buffered old-key ciphertext; M4 gates the port as before.
  assert(d.processEAPOL(r_pair1,sizeof(r_pair1)));assert(d.serviceStationTX(nowMs));finishSingle(d);
  assert(d.processEAPOL(r_pair3,sizeof(r_pair3))&&!r->stationLink&&r->reorder.tids[0].active&&r->blockAck.tx.active);
  assert(!r->linkRXRateKbps&&!r->linkTXRateKbps);
  assert(d.serviceStationTX(nowMs));finishSingle(d);assert(r->stationLink&&r->reorder.tids[0].active);
  // Rekey must preserve a usable HT table as well as its configured flag.
  // A green controlled port alone previously hid the next-packet radio stop.
  assert(r->htRuntimeConfigured&&r->htRateControl.supported);
  const auto completedAfterRekey=r->txCompleted,pnAfterRekey=r->security->ccmp.txPN;
  assert(d.networkOutput(ether,64)&&r->active&&r->txInFlight);
  finishSingle(d);
  assert(r->active&&r->stationLink&&r->txCompleted==completedAfterRekey+1&&
         r->security->ccmp.txPN==pnAfterRekey+1&&r->blockAck.tx.active&&r->reorder.tids[0].active);
  d.stopPassiveRX("ht-runtime-end");assert(!r->reorder.tids[0].active);d.releasePassiveRX();
 }
 std::puts("Actual HT runtime: EAPOL/QoS aggregate boundaries, coherent/indirect DMA, WMM/ADDBA, partial BA retries, ordered CCMP PN and BA retained across rekey passed");
}
