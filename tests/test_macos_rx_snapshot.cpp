#include "StationAdapterFixture.hpp"
using Descriptor=Ath9k::AR9002LegacyRX::DMADescriptor;
enum class Race {Retry,Defer,LatePeek,ServicePeek,PoisonProbe,PoisonImage};
static Race race=Race::Retry;
static unsigned target=0,remaining=0,wordReads=0,imageReads=0,payloadReads=0;
static bool firstPeek=false,lastImageDone=false;
static size_t frameLength=0;
static uint8_t frame[2048];
static R *tracked=nullptr;
static Descriptor *device(unsigned i){return reinterpret_cast<Descriptor *>(deviceRXBytes()+i*R::stride);}
static void producer(UInt64 off,UInt64 n){
 const auto status=target*R::stride+offsetof(Descriptor,hw)+8*sizeof(uint32_t);
 if(off==status&&n==4){
  ++wordReads;
  if(firstPeek&&wordReads==(race==Race::ServicePeek?2U:1U)){
   firstPeek=false;packet(tracked,target,frame,frameLength);return;
  }
  if(race==Race::PoisonImage&&wordReads==2){device(target)->hw[8]=0xdeadbeef;return;}
  if(remaining&&(device(target)->hw[8]&1U)){--remaining;device(target)->hw[8]=0;}
 }
 if(off==target*R::stride&&n==sizeof(Descriptor)){
  ++imageReads;lastImageDone=(device(target)->hw[8]&1U)!=0;
  if(race==Race::PoisonProbe)device(target)->hw[8]=0xdeadbeef;
  else if(race!=Race::Defer)device(target)->hw[8]=3;
 }
 if(off>=R::descriptorBytes){
  ++payloadReads;
  if(off==R::descriptorBytes+target*R::bufferStride)assert(lastImageDone);
 }
}
static R *start(Ath9kPCIDevice &d,bool indirect,Race mode,unsigned races,unsigned index=0,bool secure=false){
 auto *r=ready(d,secure,indirect);tracked=r;race=mode;remaining=races;target=index;
 wordReads=imageReads=payloadReads=0;lastImageDone=false;firstPeek=mode==Race::LatePeek||mode==Race::ServicePeek;
 uint8_t ether[64]={};memcpy(ether,v_sta,6);memcpy(ether+6,v_ap,6);ether[12]=8;
 frameLength=fromAP(ether,sizeof(ether),frame);r->cursor=index;dmaReadObserver=producer;return r;
}
static void finish(Ath9kPCIDevice &d,R *r){
 dmaReadObserver=nullptr;tracked=nullptr;d.stopPassiveRX("snapshot-test-complete");
 const bool retained=r->retainedForSafety;d.releasePassiveRX();
 if(retained){
  assert(!frees&&!unmaps&&dmaBytes&&txTestBytes);
  // Fixture-only physical power removal, never a driver recovery path.
  stuckDMA=stuckTX=stuckBME=false;pciCommand=2;
  r->txCommand->release();r->txMemory->release();r->command->release();r->mapper->release();r->memory->release();delete r;
 }
 assert(!dmaBytes&&!txTestBytes);
}
int main(){
 for(bool indirect:{false,true}){
  for(unsigned transient:{1U,2U}){
   Ath9kPCIDevice d;auto *r=start(d,indirect,Race::Retry,transient);packet(r,0,frame,frameLength);
   const auto writes=dmaWrites,syncs=rxSyncOut;d.drainPassiveRX(1);
   assert(!r->engine.failure&&r->active&&delivered==1&&r->consumed==1&&payloadReads==1);
   assert(r->rxSnapshotRetries==transient&&r->rxSnapshotRecovered==1&&!r->rxSnapshotDeferred&&!r->rxSnapshotExhausted);
   assert(r->rxSnapshotLastIndex==0&&r->rxSnapshotLastProbe==3&&r->rxSnapshotLastImage==0&&r->rxSnapshotLastAttempts==transient+1);
   assert(wordReads==transient+1&&imageReads==transient+1&&dmaWrites==writes&&rxSyncOut==syncs&&!r->dmaResetAttempts);
   finish(d,r);
  }
  for(bool tail:{false,true})for(bool mismatch:{false,true}){
   Ath9kPCIDevice d;const auto index=tail?unsigned(R::count-1):0U;
   auto *r=start(d,indirect,Race::LatePeek,mismatch?1:0,index);
   const auto writes=dmaWrites,syncs=rxSyncOut;
   assert(d.nextPassiveRXDone());
   assert(!r->engine.failure&&!r->consumed&&!payloadReads&&dmaWrites==writes&&rxSyncOut==syncs);
   assert(r->rxSnapshotRecovered==unsigned(mismatch)&&!r->rxSnapshotExhausted);
   // The next descriptor is NOT complete; the completed current/null tail
   // must schedule service without waiting for a successor completion.
   assert(device(index)->hw[8]==3);d.drainPassiveRX(1);
   assert(delivered==1&&r->consumed==1&&r->heldDescriptor==index&&!r->engine.failure);
   finish(d,r);
  }
  {
   Ath9kPCIDevice d;auto *r=start(d,indirect,Race::ServicePeek,1);
   // Match the physical failure site: completion becomes visible between
   // the service drain and its mask-after-acknowledge budget peek.
   d.servicePassiveRX(false);
   assert(r->active&&!r->engine.failure&&!r->retainedForSafety&&r->stationLink&&r->rxBudgetPending);
   assert(!r->consumed&&!payloadReads&&r->rxSnapshotRecovered==1&&!r->dmaResetAttempts);
   d.servicePassiveRX(false);
   assert(r->active&&r->consumed==1&&delivered==1&&payloadReads==1&&!r->engine.failure&&!r->retainedForSafety);
   finish(d,r);
  }
  {
   Ath9kPCIDevice d;auto *r=start(d,indirect,Race::Defer,1);packet(r,0,frame,frameLength);
   const auto writes=dmaWrites,syncs=rxSyncOut;d.drainPassiveRX(1);
   assert(r->active&&!r->engine.failure&&!r->consumed&&!delivered&&!payloadReads);
   assert(r->rxSnapshotDeferred==1&&r->rxSnapshotRetries==1&&!r->rxSnapshotRecovered&&!r->rxSnapshotExhausted);
   assert(dmaWrites==writes&&rxSyncOut==syncs&&r->heldDescriptor==R::noDescriptor);
   dmaReadObserver=nullptr;packet(r,0,frame,frameLength);d.drainPassiveRX(1);
   assert(r->consumed==1&&delivered==1);finish(d,r);
  }
  {
   Ath9kPCIDevice d;auto *r=start(d,indirect,Race::Defer,1,0,true);
   uint8_t keys[39]={};keys[0]=19;keys[16]=23;r->security->ccmp.install(keys);
   r->security->ccmp.txPN=72;r->security->ccmp.pairwise.replay[16]=100;
   r->security->begun=r->security->authorized=true;d.stationLinkUpdate();
   Ath9k::CCMP::State peer;peer.install(keys);peer.txPN=100;
   for(unsigned i=0;i<3;++i){uint8_t encrypted[2048];W::put16(frame+22,uint16_t((i+1)<<4));
    const auto n=Ath9k::CCMP::encrypt(peer,frame,frameLength,encrypted,sizeof(encrypted));assert(n);packet(r,i,encrypted,n);}
   d.drainPassiveRX(3);
   assert(r->consumed==3&&r->rxLostDONE==1&&r->rxSequenceDrops==2&&payloadReads==1&&delivered==1);
   assert(r->security->ccmp.pairwise.replay[16]==103&&r->security->ccmp.txPN==72&&!r->security->ccmp.micErrors);
   assert(r->stationLink&&r->security->authorized&&!r->engine.failure&&!r->dmaResetAttempts);
   finish(d,r);
  }
  for(unsigned fault=0;fault<6;++fault){
   Ath9kPCIDevice d;auto *r=start(d,indirect,Race::Retry,R::rxSnapshotAttempts);packet(r,0,frame,frameLength);
   if(fault==1)failDMAReadAt=dmaReads+3; // status read on retry
   if(fault==2)failDMAReadAt=dmaReads+4; // full image on retry
   if(fault==3)race=Race::PoisonProbe;
   if(fault==4){race=Race::PoisonImage;remaining=1;}
   if(fault==5){race=Race::Defer;remaining=1;failDMAReadAt=dmaReads+4;} // software link on retry
   const auto writes=dmaWrites,syncs=rxSyncOut;Descriptor out{};
   assert(!d.readRXDescriptor(0,out));
   assert(r->engine.failure&&!r->consumed&&!payloadReads&&!delivered&&dmaWrites==writes&&rxSyncOut==syncs&&!r->dmaResetAttempts);
   if(!fault){
    assert(wordReads==R::rxSnapshotAttempts&&imageReads==R::rxSnapshotAttempts);
    assert(r->rxSnapshotExhausted==1&&r->rxSnapshotRetries==R::rxSnapshotAttempts-1);
    assert(!strcmp(r->engine.failedOperation,"descriptor-done-regressed"));
    assert(r->engine.failedObservedValid&&r->engine.failedExpectedValid&&r->engine.failedExpected==1&&r->engine.failedMask==1);
    // The same RX 0x1c0 seen in the physical capture must not erase the
    // primary snapshot fault or authorize reset/reuse of uncertain buffers.
    stuckDMA=true;mmio[0x00fc/4]=0x281c0;
   }
   else if(fault==1)assert(!strcmp(r->engine.failedOperation,"descriptor-status-read-short"));
   else if(fault==2)assert(!strcmp(r->engine.failedOperation,"descriptor-read-short"));
   else if(fault==3||fault==4)assert(!strcmp(r->engine.failedOperation,"descriptor-status-poison"));
   else assert(!strcmp(r->engine.failedOperation,"descriptor-link-read-short"));
   if(!fault){dmaReadObserver=nullptr;d.stopPassiveRX("persistent-snapshot-with-stuck-rx");
    assert(r->retainedForSafety&&!r->engine.stopped&&!r->dmaResetAttempts&&!frees&&!unmaps);}
   finish(d,r);
  }
 }
 puts("RX snapshots: direct/indirect transient DONE regression, bounded retries, late peek/null tail, InProgress ownership, successor discard with CCMP PN, persistent/short/poison faults and stuck RX quarantine passed");
}
