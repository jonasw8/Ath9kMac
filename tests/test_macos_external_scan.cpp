#include "StationAdapterFixture.hpp"
#include <memory>
static int owner;
static IOReturn advanced(Ath9kPCIDevice &d,Ath9kAdvancedRequest &q,Ath9kAdvancedReply &reply,unsigned op){
 q.version=ATH9K_ADVANCED_ABI;q.size=sizeof(q);q.operation=op;q.generation=d._resetGeneration;
 q.token=d._advanced?d._advanced->token:0;q.association=d._advanced?d._advanced->association:0;
 reply=Ath9kAdvancedReply(); // Match the public UserClient's zeroed output workspace.
 return d.advancedAction(&d,&q,&reply,&owner,nullptr);
}
static void close(Ath9kPCIDevice &d){d.stopControl();d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);d.releasePassiveRX();d.releaseControl();assert(!dmaBytes&&!txTestBytes);}
static void auth(Ath9kPCIDevice &d,Ath9kAdvancedRequest &q,Ath9kAdvancedReply &reply,unsigned transaction,unsigned power=20){
 q=Ath9kAdvancedRequest();q.powerLimitTwiceDb=power;q.security=Ath9kSecuritySAE;q.flags=Ath9kAdvHT|Ath9kAdvPMF;q.channel=1;q.ssidLength=3;memcpy(q.ssid,"AP1",3);memcpy(q.bssid,v_ap,6);
 q.cookie=transaction;if(transaction==2)q.flags|=Ath9kAdvContinue;
 q.data[0]=0xb0;memcpy(q.data+4,v_ap,6);memcpy(q.data+10,v_sta,6);memcpy(q.data+16,v_ap,6);
 W::put16(q.data+24,3);W::put16(q.data+26,uint16_t(transaction));W::put16(q.data+28,transaction==1?126:0);
 q.dataLength=transaction==1?128:64;
 for(unsigned i=30;i<q.dataLength;++i)q.data[i]=uint8_t(i+transaction);
 assert(!advanced(d,q,reply,Ath9kAdvAuthenticate));
}
static void pollIQ(Ath9kPCIDevice &d,uint64_t time){
 nowMs=time;d.servicePassiveRX(false);d.controlTick();
}
static void nextNonBSSEvent(Ath9kPCIDevice &d,Ath9kAdvancedRequest &q,Ath9kAdvancedReply &reply){
 for(unsigned i=0;i<Ath9kAdvancedState::capacity;++i){
  q=Ath9kAdvancedRequest();
  assert(!advanced(d,q,reply,Ath9kAdvEvent));
  if(reply.eventType!=Ath9kEventBSS)return;
 }
 assert(false&&"unexpected number of BSS events");
}
int main(){
 auto q=std::make_unique<Ath9kAdvancedRequest>();auto reply=std::make_unique<Ath9kAdvancedReply>();
 for(unsigned previous=0;previous<4;++previous)for(bool active:{false,true})for(bool indirect:{false,true}){
  if(indirect&&(active||previous))continue;
  Ath9kPCIDevice d;auto *r=ready(d,previous!=0,indirect);assert(d.initializeControl());d._devicePMRegistered=true;
  auto *c=d._control;memcpy(c->country,"BR",3);c->owned=true;c->phase=previous?Ath9kConnecting:Ath9kIdle;c->profileValid=previous!=0;
  c->scanSerial=7; // A GUI scan before opening the external authenticator.
  if(previous){auto &p=c->profile;p.version=1;p.size=sizeof(p);p.channel=1;p.security=1;p.ssidLength=3;
   memcpy(p.ssid,"AP1",3);memcpy(p.bssid,v_ap,6);memcpy(p.country,"BR",2);memset(p.pmk,0x56,sizeof(p.pmk));
   p.flags=Ath9kHT20;p.powerLimitTwiceDb=20;r->security->authorized=true;}
  r->stationLink=previous==2;
  if(previous==2)c->phase=Ath9kConnected;
  *q=Ath9kAdvancedRequest();q->country[0]='B';q->country[1]='R';assert(!advanced(d,*q,*reply,Ath9kAdvAcquire));
  auto *a=d._advanced;
  if(previous==3){a->active=a->readyPending=true;a->association=1;r->station.config.externalMLME=true;r->security->external=true;}
  // No stale ScanDone for the GUI's earlier serial.
  d.advancedTick(nowMs);*q=Ath9kAdvancedRequest();assert(!advanced(d,*q,*reply,Ath9kAdvEvent)&&reply->eventType==0);
  *q=Ath9kAdvancedRequest();q->flags=active?Ath9kAdvActiveScan:0;assert(!advanced(d,*q,*reply,Ath9kAdvScan));
  assert(c->scan&&!c->restore&&!c->profileValid&&!a->active&&!a->readyPending&&!a->background);
  for(const auto byte:reinterpret_cast<const uint8_t(&)[sizeof(c->profile)]>(c->profile))assert(!byte);
  // BSS evidence must remain ahead of ScanDone in the polling ABI.
  uint8_t bss[36]={0x80};d.advancedEvent(Ath9kEventBSS,bss,sizeof(bss));
  c->remainingMask=0;c->waiting=false;c->pending=true;d.controlTick();
  assert(!c->scan&&!c->pending&&!c->waiting&&c->phase==Ath9kIdle&&!r->active&&!r->retainedForSafety);
  *q=Ath9kAdvancedRequest();assert(!advanced(d,*q,*reply,Ath9kAdvEvent)&&reply->eventType==Ath9kEventBSS);
  assert(!advanced(d,*q,*reply,Ath9kAdvEvent)&&reply->eventType==Ath9kEventScanDone);
  d.advancedTick(nowMs);assert(!advanced(d,*q,*reply,Ath9kAdvEvent)&&!reply->eventType&&a->scanDoneEvents==1);
  if(!previous){
   // The selected SAE Commit is accepted immediately after ScanDone, rather
   // than racing a restoration of the previous profile. RF completion is
   // modeled; cryptographic peer interoperability requires the real AP.
   mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;emulateAGC=emulateNF=true;
   d.setProperty("Ath9kControlLastError","station-not-ready-timed-out");
   d.setProperty("Ath9kControlInitialRadioFailure","no-valid-rx-frame");
   auth(d,*q,*reply,1);const auto association=a->association;assert(c->pending&&a->readyPending);
   assert(!d.getProperty("Ath9kControlLastError")&&!d.getProperty("Ath9kControlInitialRadioFailure"));
   d.controlTick();
   for(unsigned i=0;i<500&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
   assert(r->active&&!d._iqIntegratedReport.iqValid&&!r->stationConfigured);
   auto &cal=d._iqIntegratedReport.asyncIQ;
   fillBeacon(r,r->cursor);
   if(indirect)packet(r,r->cursor,r->buffer(r->cursor),44);
   pollIQ(d,nowMs+20);
   assert(cal.pending&&a->readyPending&&c->phase==Ath9kPreparing&&!a->authFramesQueued);
   pollIQ(d,cal.deadlineMs);
   assert(cal.report.iqRetryPending&&cal.report.iqTimeouts==1&&!a->authFramesQueued);
   pollIQ(d,r->nextIQMs);
   assert(cal.pending&&a->readyPending);
   pollIQ(d,r->startedMs+61000);
   assert(cal.pending&&!cal.report.iqValid&&c->waiting&&a->readyPending&&!r->txCount&&!a->authFramesQueued);
   if(active){
    pollIQ(d,cal.deadlineMs);
    const auto *failure=OSDynamicCast(OSString,d.getProperty("Ath9kExternalLastAuthPreparationFailure"));
    assert(failure&&std::string(failure->getCStringNoCopy())=="iq-retry-exhausted");
    assert(c->phase==Ath9kRadioError&&!c->profileValid&&!a->active&&!a->readyPending);
    assert(!r->active&&!r->retainedForSafety&&!d._recoveryUncertain&&!(pciCommand&4U));
    assert(cal.report.iqTimeouts==2&&!cal.report.iqCompletions&&!a->authFramesQueued);
    nextNonBSSEvent(d,*q,*reply);
    assert(reply->eventType==Ath9kEventDisconnected&&reply->association==association);
    close(d);continue;
   }
   mmio[C::kTiming4/4]&=~C::kDoCal;
   for(unsigned chain=0;chain<2;++chain){
    const uint32_t offset=chain*C::kTiming4ChainStride;
    mmio[(C::kMeas0+offset)/4]=16384;mmio[(C::kMeas1+offset)/4]=16384;
    mmio[(C::kMeas2+offset)/4]=128;
   }
   pollIQ(d,nowMs+20);
   assert(cal.report.iqValid&&r->stationConfigured&&c->phase==Ath9kConnecting);
   // RF readiness alone cannot replace target BSS capabilities.
   assert(!r->station.rateCount);d.controlTick();assert(a->readyPending&&!r->txCount);
   r->station.rateCount=1;r->station.rates[0]=0x82;d.controlTick();
   assert(r->station.config.externalMLME&&r->station.phase==W::Phase::Authenticating&&!a->readyPending&&r->txCount);
   nextNonBSSEvent(d,*q,*reply);assert(reply->eventType==Ath9kEventReady&&reply->cookie==1);
   auto *descriptor=reinterpret_cast<T::Descriptor *>(deviceTXBytes());
   if(indirect){
    assert(d.serviceStationTX(nowMs)&&r->txInFlight&&!r->txCount);
    assert(a->saeTX[0].submitted==1&&W::le16(deviceTXBytes()+2048+26)==1);
   }
   const auto generation=d._resetGeneration;auth(d,*q,*reply,2);
   assert(a->association==association&&d._resetGeneration==generation&&!c->pending&&!c->waiting);
   d.advancedTick(nowMs);assert(!a->readyPending&&a->authRequests==2&&a->authFramesQueued==2);
   nextNonBSSEvent(d,*q,*reply);assert(reply->eventType==Ath9kEventReady&&reply->cookie==2);
   if(indirect){
    // A Commit already owned by hardware still completes with its own cookie.
    descriptor->status[1]=1;descriptor->status[9]=1;mmio[0x0840/4]=0;
   }
   // Payload readback can fail independently of DMA staging and descriptor status.
   failTXPayloadRead=true;
   const auto syncBefore=syncOut,rxSyncBefore=rxSyncOut;
   assert(d.serviceStationTX(nowMs)&&r->txInFlight);
   assert(a->saeTX[1].submitted==1&&W::le16(deviceTXBytes()+2048+26)==2);
   assert(syncOut==syncBefore+1&&rxSyncOut==rxSyncBefore&&a->authLength==64);
   assert(W::equal(deviceTXBytes()+2048+4,a->authFrame+4,a->authLength-4));
   if(indirect){
    nextNonBSSEvent(d,*q,*reply);
    assert(reply->eventType==Ath9kEventTXStatus&&reply->cookie==1&&reply->eventFlags==1);
    assert(W::le16(reply->data+26)==1&&a->saeTX[0].acked==1);
   }
   nextNonBSSEvent(d,*q,*reply);
   assert(!reply->eventType&&!a->saeTX[1].acked&&!a->saeTX[1].noACK);
   descriptor->status[1]=indirect?2:1;descriptor->status[9]=1;
   mmio[0x0840/4]=0;
   assert(d.serviceStationTX(nowMs+1)&&!r->txInFlight&&!r->txCount);
   nextNonBSSEvent(d,*q,*reply);
   assert(reply->eventType==Ath9kEventTXStatus&&reply->cookie==2&&reply->eventFlags==!indirect);
   assert(W::le16(reply->data+26)==2&&a->saeSuperseded==!indirect);
   assert(reply->dataLength==64&&W::equal(reply->data,deviceTXBytes()+2048,64));
   assert(a->saeTX[1].acked==!indirect&&a->saeTX[1].noACK==indirect);
   if(indirect){
    // A failed DMA synchronization keeps TX idle. The known AR9287 RX/PCU
    // stall during the resulting stop can use verified controlled recovery.
    auth(d,*q,*reply,2);d.advancedTick(nowMs+1);
    const auto resets=r->controlDMAResetProofs,submitted=r->txSubmitted;
    failSyncOutAt=syncOut+1;
    stuckDMA=true;mmio[0x00fc/4]=0x281c0;mmio[0x806c/4]=0x00902400;
    assert(!d.serviceStationTX(nowMs+2)&&!r->txInFlight&&!mmio[0x0840/4]);
    assert(a->saeTX[1].submitted==1&&r->txSubmitted==submitted);
    const auto *failure=OSDynamicCast(OSString,d.getProperty("Ath9kStationLastTXFailure"));
    assert(failure&&std::string(failure->getCStringNoCopy())=="tx-sae-dma-sync-failed");
    assert(!r->active&&!r->lease&&!(pciCommand&4U)&&r->controlDMAResetProofs==resets+1);
    assert(!r->retainedForSafety&&!d._recoveryUncertain&&c->phase==Ath9kRadioError&&!a->active);
    *q=Ath9kAdvancedRequest();
    assert(!advanced(d,*q,*reply,Ath9kAdvScan)&&c->scan);
    d.controlTick();
    for(unsigned i=0;i<500&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
    assert(r->active&&c->scan&&r->lease&&!r->retainedForSafety);
   }
  }
  close(d);
 }
 {
  Ath9kPCIDevice d;auto *r=ready(d,true);assert(d.initializeControl());d._devicePMRegistered=true;auto *c=d._control;
  c->owned=c->profileValid=true;c->phase=Ath9kConnected;r->security->authorized=true;r->stationLink=true;
  *q=Ath9kAdvancedRequest();assert(!advanced(d,*q,*reply,Ath9kAdvAcquire));auto *a=d._advanced;
  a->active=true;a->association=1;r->station.config.externalMLME=r->security->external=true;r->security->ccmp.txPN=88;
  d._iqIntegratedReport.asyncIQ.report.iqLastCompleteMs=nowMs;
  mmio[C::kTiming4/4]|=C::kIQEnable;
  *q=Ath9kAdvancedRequest();assert(!advanced(d,*q,*reply,Ath9kAdvScan));
  assert(a->background&&a->active&&c->profileValid&&r->stationLink&&r->security->ccmp.txPN==88);
  d.abortBackgroundScan();close(d);
 }
 {
  Ath9kPCIDevice d;ready(d);assert(d.initializeControl());d._devicePMRegistered=true;auto *c=d._control;
  *q=Ath9kAdvancedRequest();assert(!advanced(d,*q,*reply,Ath9kAdvAcquire));
  c->owned=c->profileValid=c->pending=true;c->profile.ssidLength=3;
  *q=Ath9kAdvancedRequest();assert(advanced(d,*q,*reply,Ath9kAdvScan)==kIOReturnBusy);
  assert(c->profileValid&&c->profile.ssidLength==3&&c->pending);close(d);
 }
 {
  Ath9kPCIDevice d;ready(d);assert(d.initializeControl());d._devicePMRegistered=true;
  *q=Ath9kAdvancedRequest();assert(!advanced(d,*q,*reply,Ath9kAdvAcquire));
  *q=Ath9kAdvancedRequest();assert(!advanced(d,*q,*reply,Ath9kAdvScan));auto *a=d._advanced;auto *c=d._control;
  for(unsigned i=0;i<a->capacity;++i)d.advancedEvent(Ath9kEventBSS,nullptr,0);
  c->remainingMask=0;c->waiting=false;c->pending=true;d.controlTick();
  *q=Ath9kAdvancedRequest();assert(!advanced(d,*q,*reply,Ath9kAdvEvent)&&reply->eventType==Ath9kEventBSS);
  assert(!a->fatal&&!a->scanDoneEvents&&!d._passiveRX->active);
  for(unsigned i=1;i<a->capacity;++i)assert(!advanced(d,*q,*reply,Ath9kAdvEvent)&&reply->eventType==Ath9kEventBSS);
  assert(!advanced(d,*q,*reply,Ath9kAdvEvent)&&reply->eventType==Ath9kEventScanDone&&a->scanDoneEvents==1&&!a->fatal);
  assert(!advanced(d,*q,*reply,Ath9kAdvEvent)&&!reply->eventType);close(d);
 }
 {
  Ath9kPCIDevice d;ready(d);assert(d.initializeControl());*q=Ath9kAdvancedRequest();assert(!advanced(d,*q,*reply,Ath9kAdvAcquire));
  ++d._control->scanSerial;*q=Ath9kAdvancedRequest();q->version=ATH9K_ADVANCED_ABI;q->size=sizeof(*q);q->operation=Ath9kAdvEvent;q->token=d._advanced->token;
  int stranger;assert(d.advancedAction(&d,q.get(),reply.get(),&stranger,nullptr)==kIOReturnNotPrivileged);
  assert(!d._advanced->scanDoneEvents&&!d._advanced->count);close(d);
 }
 for(const auto result:{Ath9kScanTimedOut,Ath9kScanFailed,Ath9kScanCancelled,Ath9kScanSuspended}){
  Ath9kPCIDevice d;ready(d);assert(d.initializeControl());d._devicePMRegistered=true;
  auto *c=d._control;
  *q=Ath9kAdvancedRequest();assert(!advanced(d,*q,*reply,Ath9kAdvAcquire));
  q->cookie=42;assert(!advanced(d,*q,*reply,Ath9kAdvScan));
  assert(advanced(d,*q,*reply,Ath9kAdvScan)==kIOReturnBusy);
  const auto serial=c->scanSerial;
  if(result==Ath9kScanTimedOut){nowMs=c->scanDeadline;d.controlTick();}
  if(result==Ath9kScanFailed)d.controlFailure("test-retune-failure");
  if(result==Ath9kScanCancelled){
   q->cookie=41;assert(!advanced(d,*q,*reply,Ath9kAdvCancelScan)&&!c->scanCancelled);
   q->cookie=42;assert(!advanced(d,*q,*reply,Ath9kAdvCancelScan));
   d.controlTick();
  }
  if(result==Ath9kScanSuspended)d.quiesceForPower();
  assert(!c->scan&&c->scanSerial==serial+1);
  nextNonBSSEvent(d,*q,*reply);
  assert(reply->eventType==Ath9kEventScanDone&&reply->eventFlags==result&&reply->cookie==42);
  nextNonBSSEvent(d,*q,*reply);assert(!reply->eventType&&d._advanced->scanDoneEvents==1);
  close(d);
 }
 for(const bool cancel:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d);assert(d.initializeControl());d._devicePMRegistered=true;
  d.quiesceForPower();d._systemSleeping=true;d._devicePowerOn=false;
  *q=Ath9kAdvancedRequest();assert(!advanced(d,*q,*reply,Ath9kAdvAcquire));
  q->cookie=43;q->scanChannelMask=1;
  assert(!advanced(d,*q,*reply,Ath9kAdvScan));
  assert(d._advanced->deferredScan.pending&&!d._control->scan&&!r->active);
  if(cancel){
   q->scanChannelMask=0;assert(!advanced(d,*q,*reply,Ath9kAdvCancelScan));
   nextNonBSSEvent(d,*q,*reply);
   assert(reply->eventType==Ath9kEventScanDone&&reply->eventFlags==Ath9kScanCancelled&&reply->cookie==43);
  }
  d._systemSleeping=false;d._devicePowerOn=true;d._passivePowerBlocked=false;d.controlPowerResume();
  assert(!d._advanced->deferredScan.pending&&d._control->scan==!cancel);
  close(d);
 }
 {
  Ath9kPCIDevice d;auto *r=ready(d);assert(d.initializeControl());d._devicePMRegistered=true;
  *q=Ath9kAdvancedRequest();q->country[0]='B';q->country[1]='R';
  assert(!advanced(d,*q,*reply,Ath9kAdvAcquire));
  mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;emulateAGC=emulateNF=true;
  *q=Ath9kAdvancedRequest();q->flags=Ath9kAdvActiveScan;q->scanChannelMask=1;
  assert(!advanced(d,*q,*reply,Ath9kAdvScan));d.controlTick();
  for(unsigned i=0;i<500&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
  assert(r->active&&r->scanTX);
  auto *c=d._control;
  auto &cal=d._iqIntegratedReport;
  cal.iqValid=cal.asyncIQ.report.iqValid=true;cal.asyncIQ.report.iqLastCompleteMs=nowMs;
  assert(d.configureStationTX());
  d.controlTick();assert(d.serviceStationTX(nowMs)&&r->txInFlight&&c->activeScan.submitted);
  auto *desc=reinterpret_cast<T::Descriptor *>(deviceTXBytes());
  desc->status[9]=desc->status[1]=1;mmio[0x0840/4]=0;
  assert(d.serviceStationTX(nowMs,false)&&!r->txInFlight);d.controlTick();
  c->cache.count=1; // Candidate heard on the visited channel.
  const auto generation=d._resetGeneration;
  nowMs=c->dwellDeadline;d.controlTick();
  assert(!c->scan&&c->scanHoldDeadline>nowMs&&r->active&&!r->scanTX&&!r->engine.ackEnabled);
  nextNonBSSEvent(d,*q,*reply);assert(reply->eventType==Ath9kEventScanDone);
  auth(d,*q,*reply,1,30);d.controlTick();
  assert(c->scanHoldReuses==1&&d._resetGeneration==generation&&r->active&&r->station.config.externalMLME);
  assert(r->regulatory.requestedLimit==30&&r->regulatory.result==Ath9k::Regulatory::Result::Ready);
  assert(r->stationConfigured&&r->engine.ackEnabled&&!r->stationLink);
  close(d);
 }
 puts("External scan and SAE: ordered BSS/ScanDone, ownership fencing, IQ retry beyond 60 s, no TX before valid IQ and BSS, Commit/Confirm progression, bounded IQ exhaustion and background preservation passed");
}
