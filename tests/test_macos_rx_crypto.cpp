#include "StationAdapterFixture.hpp"
#include <memory>
static int owner;
static Ath9kAdvancedRequest q;
static Ath9kAdvancedReply reply;
static IOReturn call(Ath9kPCIDevice &d,unsigned op){q.version=ATH9K_ADVANCED_ABI;q.size=sizeof(q);q.operation=op;
 q.token=d._advanced?d._advanced->token:0;q.association=d._advanced?d._advanced->association:0;q.generation=d._resetGeneration;
 return d.advancedAction(&d,&q,&reply,&owner,nullptr);}
static void key(Ath9kPCIDevice &d,unsigned index,bool pairwise,uint8_t byte){q=Ath9kAdvancedRequest();q.algorithm=Ath9kKeyCCMP;
 q.flags=pairwise?Ath9kAdvPairwise:0;q.keyIndex=index;q.dataLength=16;memcpy(q.bssid,v_ap,6);memset(q.data,byte,16);assert(call(d,Ath9kAdvKey)==0);}
static void close(Ath9kPCIDevice &d){d.stopControl();d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);d.releasePassiveRX();d.releaseControl();}
static size_t hardwareImage(uint8_t *out,unsigned index,uint64_t pn,bool qos=false,uint16_t seq=0){
 uint8_t plain[60]={};plain[0]=qos?0x88:8;plain[1]=2;memcpy(plain+4,v_sta,6);memcpy(plain+10,v_ap,6);memcpy(plain+16,v_ap,6);
 if(index<4){memset(plain+4,0xff,6);}W::put16(plain+22,uint16_t(seq<<4));
 const unsigned h=qos?26:24;const uint8_t snap[]={0xaa,0xaa,3,0,0,0,8,0};memcpy(plain+h,snap,8);memset(plain+h+8,0x51,12);
 Ath9k::CCMP::State tx;uint8_t bytes[16];memset(bytes,index==4?0x31:0x72,16);tx.pairwise.install(bytes);tx.txPN=pn-1;
 const auto n=Ath9k::CCMP::encrypt(tx,plain,h+20,out,128);assert(n);
 // The software AES peer emulates an authenticated AR9287 result. Preserve
 // the IV/MIC exactly as the real legacy RX descriptor contract does.
 memcpy(out+h+8,plain+h,20);if(index<4)out[h+3]|=uint8_t(index<<6);return n;
}
int main(){
 for(bool indirect:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,true,indirect);assert(d.initializeControl());q=Ath9kAdvancedRequest();assert(!call(d,Ath9kAdvAcquire));
  auto *a=d._advanced;a->active=true;a->association=1;r->station.config.externalMLME=r->security->external=true;r->station.config.hardwareRXCCMP=true;
  key(d,0,true,0x31);assert(r->engine.hardwareDecrypt&&r->hardwareKeys.rxProgrammed&&r->engine.running);
  assert(!(mmio[0x8048/4]&0x10U)&&r->cryptoEpoch==2);r->security->ccmp.txPN=17;
  auto epoch=r->cryptoEpoch,bank=r->bankRecycles;key(d,0,true,0x31);
  assert(r->cryptoEpoch==epoch&&r->bankRecycles==bank&&r->security->ccmp.txPN==17);
  a->m4Acknowledged=true;q=Ath9kAdvancedRequest();q.flags=1;assert(!call(d,Ath9kAdvPort));assert(r->stationLink);
  uint8_t wire[128];auto n=hardwareImage(wire,4,1);packet(r,r->cursor,wire,n);
  auto *desc=reinterpret_cast<Ath9k::AR9002LegacyRX::DMADescriptor *>(deviceRXBytes()+r->cursor*R::stride);desc->hw[8]|=0x100U|(4U<<9);
  d.servicePassiveRX(false);assert(delivered==1&&r->hardwareRXFrames==1&&r->security->ccmp.pairwise.replay[16]==1);
  // Replay and stale epoch are rejected before Ethernet delivery.
  Ath9k::RXReorder::CryptoTag tag{epoch,4,true};assert(!d.receiveStationData(wire,n,false,&tag)&&delivered==1);
  tag.epoch=epoch-1;assert(!d.receiveStationData(wire,n,false,&tag)&&delivered==1);
  // Hardware reports a MIC error; it may never take the software key-miss
  // exception or be promoted to authenticated plaintext.
  n=hardwareImage(wire,4,2);packet(r,r->cursor,wire,n);desc=reinterpret_cast<Ath9k::AR9002LegacyRX::DMADescriptor *>(deviceRXBytes()+r->cursor*R::stride);
  desc->hw[8]=1U|0x100U|(4U<<9)|S::kMICError;d.servicePassiveRX(false);assert(delivered==1&&r->security->ccmp.pairwise.replay[16]==1);
  key(d,1,false,0x72);assert(r->hardwareKeys.groupMask==2&&r->security->ccmp.txPN==17&&r->security->ccmp.pairwise.replay[16]==1);
  n=hardwareImage(wire,1,9);tag={r->cryptoEpoch,1,true};assert(d.receiveStationData(wire,n,false,&tag)&&delivered==2);
  assert(r->security->ccmp.group[1].replay[16]==9);tag.index=4;assert(!d.receiveStationData(wire,n,false,&tag));
  q=Ath9kAdvancedRequest();q.algorithm=Ath9kKeyNone;q.flags=Ath9kAdvPairwise;assert(!call(d,Ath9kAdvKey));
  assert(!r->security->authorized&&!r->security->ccmp.pairwise.installed&&mmio[0x8894/4]==7&&!mmio[0x889c/4]);
  close(d);assert(!dmaBytes&&!txTestBytes);
 }
 puts("Hardware RX adapter: verified stop/drain/install/ring transaction; PTK/GTK slots, authenticated status, MIC rejection, epoch/replay, reinstall PN and erasure in both DMA models passed");
}
