#include "StationAdapterFixture.hpp"
#include "../Ath9kMac/Hardware/80211/HTCoexistence.hpp"
static int owner;
static void close(Ath9kPCIDevice &d){d.stopControl();d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);d.releasePassiveRX();d.releaseControl();}
static void setup(Ath9kPCIDevice &d,R *r){
 assert(d.initializeControl());auto *c=d._control;c->owned=true;c->phase=Ath9kConnected;c->profileValid=true;c->channel=1;c->rxMask=c->txMask=8191;
 auto &p=c->profile;p.version=1;p.size=sizeof(p);p.channel=1;p.security=1;p.ssidLength=3;p.powerLimitTwiceDb=20;p.flags=Ath9kHT20;
 memcpy(p.ssid,"AP1",3);memcpy(p.bssid,v_ap,6);memcpy(p.country,"BR",2);
 d._advanced=new Ath9kAdvancedState;auto *a=d._advanced;a->owner=&owner;a->active=true;a->association=1;a->token=1;
 r->station.config.externalMLME=r->security->external=true;r->security->ccmp.pairwise.install(v_ptk+32);r->security->authorized=true;r->stationLink=true;
 r->security->ccmp.txPN=79;r->security->ccmp.pairwise.replay[0]=112;
 d._iqIntegratedReport.asyncIQ.report.iqLastCompleteMs=nowMs;mmio[C::kTiming4/4]|=C::kIQEnable;mmio[0x9c20/4]=1;
 mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;emulateAGC=emulateNF=true;
}
static void startVisit(Ath9kPCIDevice &d,R *r,bool external=false,bool singleChannel=true){
 if(!singleChannel){
  d.setProperty("Ath9kStationCountry","BR");
  d._boardCalibration.regulatoryDomain[0]=0x809c;
  for(unsigned i=0;i<3;++i)d._boardCalibration.ctl[i].index|=0x20;
 }
 setup(d,r);d._devicePMRegistered=true;
 if(!external){
  d._advanced->active=false;d._advanced->owner=nullptr;
  r->station.config.externalMLME=r->security->external=false;
  Ath9kControlRequest scan={};scan.version=ATH9K_CONTROL_ABI;scan.size=sizeof(scan);scan.flags=Ath9kScanBackground;
  Ath9kControlReply reply={};
  r->stationLink=false;
  assert(d.controlRequest(Ath9kScan,scan,reply)==kIOReturnNotReady&&!d._control->scan&&!d._control->pending);
  r->stationLink=true;
  assert(!d.controlRequest(Ath9kScan,scan,reply)&&reply.scanning&&reply.linkUp);
  if(singleChannel)d._advanced->background->remaining=2;
 }else assert(d.startBackgroundScan(false,nullptr,0,2));
 d.controlTick();assert(d._advanced->background&&d._advanced->background->waiting);
 r->txCount=0;d.backgroundTXComplete(true,true);
}

static void testBackgroundStop(){
 using B=Ath9kBackgroundState;
 for(bool external:{false,true})for(bool returning:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,true);startVisit(d,r,external);
  auto *a=d._advanced;auto *c=d._control;const auto generation=d._resetGeneration;
  const auto serial=c->scanSerial;auto *security=r->security;
  if(returning){
   d.controlTick();assert(a->background&&a->background->fast&&c->channel==2);
   nowMs+=121;
  }
  const auto sync=syncOut,synth=mmio[0x9874/4];
  stuckDMA=true;mmio[0x00fc/4]=0x281c0;mmio[0x806c/4]=0x2881;
  d.controlTick();
  assert(a->background&&a->background->fullRetuneOnly&&a->background->security==security);
  assert(d._resetReinitPending&&r->dmaResetRestartPending&&r->dmaResetProofVerified);
  assert(r->controlDMAResetAttempts==1&&r->controlDMAResetProofs==1&&r->backgroundDMAFallbacks==1);
  assert(!r->dmaResetBurst&&!r->retainedForSafety&&!d._recoveryUncertain);
  assert(!r->active&&!r->lease&&r->engine.stopped&&r->txStopVerified&&(pciCommand&6)==2);
  assert(syncOut==sync&&!frees&&!unmaps&&d._resetGeneration==generation&&mmio[0x9874/4]==synth);
  Ath9kControlRequest status={};status.version=ATH9K_CONTROL_ABI;status.size=sizeof(status);
  Ath9kControlReply reply={};
  assert(!d.controlRequest(Ath9kGetStatus,status,reply)&&reply.linkUp&&reply.scanning);
  for(unsigned i=0;i<500&&a->background;++i){
   nowMs+=10;
   if(d._resetReinitPending||d._integratedAsyncPending||r->active)d.continueIntegratedIQ();
   d.controlTick();
   auto *b=a->background;
   if(b&&b->phase==B::Exit&&b->waiting){r->txCount=0;d.backgroundTXComplete(false,true);}
  }
  assert(!a->background&&c->scanSerial==serial+1&&c->phase==Ath9kConnected&&!c->error[0]);
  assert(r->stationLink&&r->active&&c->channel==1&&r->station.phase==W::Phase::Associated);
  assert(r->security==security&&r->security->authorized&&r->security->ccmp.txPN==79&&r->security->ccmp.pairwise.replay[0]==112);
  assert(d._resetGeneration==generation+(returning?1:2)&&r->dmaResetRestarts==1);
  assert(!r->retainedForSafety&&r->fastChannelSwitches==(returning?1U:0U));
  close(d);
 }
 // Exercise the native menu request across the entire permitted mask.
 // Repeated planned stops must not consume the runtime recovery budget.
 {
  Ath9kPCIDevice d;auto *r=ready(d,true);startVisit(d,r,false,false);
  auto *a=d._advanced;auto *c=d._control;auto *security=r->security;
  const auto mask=a->background->remaining;assert(mask==0x1ffe);
  unsigned visited=0,nulls=0;
  for(unsigned i=0;i<4500&&a->background;++i){
   auto *b=a->background;
   if(b->phase==B::Enter&&b->acked){
    stuckDMA=true;mmio[0x00fc/4]=0x281c0;mmio[0x806c/4]=0x2881;
   }
   nowMs+=10;
   if(d._resetReinitPending||d._integratedAsyncPending||r->active)d.continueIntegratedIQ();
   d.controlTick();b=a->background;
   assert(r->stationLink&&!r->retainedForSafety);
   if(!b)break;
   assert(b->fullRetuneOnly);
   if(b->phase==B::Away&&r->active){
    assert(!r->stationRequested&&!r->engine.ackEnabled&&c->channel>1&&c->channel<=13);
    if(!(visited&(1U<<(c->channel-1)))){
     uint8_t beacon[44]={0x80};beacon[16]=2;beacon[21]=uint8_t(c->channel);
     beacon[36]=0;beacon[37]=3;memcpy(beacon+38,"AP1",3);
     beacon[41]=3;beacon[42]=1;beacon[43]=uint8_t(c->channel);
     d.controlObserve(beacon,sizeof(beacon),55,nowMs);
     visited|=1U<<(c->channel-1);
    }
   }
   if(b->waiting&&(b->phase==B::Enter||b->phase==B::Exit)){
    const bool enter=b->phase==B::Enter;
    if(!enter)++nulls;
    r->txCount=0;d.backgroundTXComplete(enter,true);
   }
  }
  assert(!a->background&&visited==mask&&nulls==12&&r->controlDMAResetProofs==12);
  assert(c->cache.count==12);
  assert(r->dmaResetRestarts==12&&!r->dmaResetBurst&&!r->controlDMAResetFailures);
  assert(c->scanSerial==1&&c->phase==Ath9kConnected&&!c->error[0]&&c->channel==1&&r->active);
  assert(r->security==security&&r->security->authorized&&r->backgroundDMAFallbacks==1);
  assert(!r->fastChannelSwitches&&d.startBackgroundScan(false,nullptr,0,2));
  assert(!a->background->fullRetuneOnly);
  close(d);
 }
 // Unknown DMA state, failed isolation, failed reset or failed timer must
 // never reuse mappings or write a new synth value on the fast path.
 for(unsigned fault=0;fault<5;++fault){
  Ath9kPCIDevice d;auto *r=ready(d,true);startVisit(d,r);
  const auto sync=syncOut,synth=mmio[0x9874/4];
  stuckDMA=true;mmio[0x00fc/4]=fault==0?0x281b0:0x281c0;mmio[0x806c/4]=0x2881;
  if(fault==1)stuckBME=true;
  if(fault==2)resetClearsDMA=false;
  if(fault==3)failTimer=true;
  if(fault==4)mmio[0x0a00/4]=2;
  d.controlTick();
  assert(!d._advanced->background&&d._control->phase==Ath9kRadioError&&!r->stationLink);
  assert(!r->backgroundDMAFallbacks&&!d._resetReinitPending&&!r->active&&r->retainedForSafety);
  assert(r->controlDMAResetAttempts==((fault==2||fault==3)?1U:0U));
  assert(!r->dmaResetRestarts&&syncOut==sync&&mmio[0x9874/4]==synth);
  close(d);assert(!frees&&!unmaps&&dmaBytes&&txTestBytes);
  // Fixture-only power removal, after verifying quarantine.
  stuckDMA=stuckTX=stuckBME=false;pciCommand=2;mmio[0x0840/4]=mmio[0x0008/4]=0;
  r->txCommand->release();r->txMemory->release();r->command->release();r->mapper->release();r->memory->release();delete r;
 }
}
static void testSparseMenuScan(){
 using B=Ath9kBackgroundState;
 for(unsigned scenario=0;scenario<3;++scenario){
  Ath9kPCIDevice d;auto *r=ready(d,true);
  d.setProperty("Ath9kForegroundScanSerial",UInt64(77),32);
  startVisit(d,r,false,false);
  auto *a=d._advanced;auto *c=d._control;auto *security=r->security;
  const auto generation=d._resetGeneration;
  const auto metric=[&](const char *key){
   auto *n=static_cast<OSNumber *>(d.getProperty(key));assert(n);return n->unsigned32BitValue();
  };
  // Cached at exactly the start timestamp on a channel we will hear.
  // It must not be counted as a fresh BSS without a new observation.
  Ath9kControlBSS old={};old.bssid[0]=2;old.bssid[5]=99;old.channel=2;
  old.seenMs=nowMs;c->cache.observe(old);
  // Channel 6 is silent on the first visit. Channel 11 has one beacon.
  // All others have at least two and must not be revisited.
  const unsigned sparse=(1U<<5)|(1U<<10);
  unsigned visits=0,returned=0;
  for(unsigned i=0;i<1600&&a->background;++i){
   nowMs+=10;d.controlTick();auto *b=a->background;
   assert(r->stationLink&&r->active&&!r->retainedForSafety);
   if(!b)break;
   if(b->phase==B::Away&&visits<b->visits){
    ++visits;const auto ch=c->channel;
    assert(b->fast&&!r->scanTX&&!r->engine.ackEnabled&&b->deadline==nowMs+120);
    assert(ch>1&&ch<=13&&returned+1==visits);
    if(b->secondPass)assert(ch==6||ch==11);
    if(ch==6&&!b->secondPass)continue;
    uint8_t beacon[44]={0x80};beacon[16]=2;beacon[21]=ch;
    beacon[36]=0;beacon[37]=3;memcpy(beacon+38,"AP1",3);
    beacon[41]=3;beacon[42]=1;beacon[43]=ch;
    d.controlObserve(beacon,sizeof(beacon),55,nowMs);
    if(ch!=11)d.controlObserve(beacon,sizeof(beacon),55,nowMs);
   }
   if(b->waiting&&(b->phase==B::Enter||b->phase==B::Exit)){
    const bool enter=b->phase==B::Enter;
    assert(c->channel==1&&r->security==security);
    if(!enter)++returned;
    r->txCount=0;d.backgroundTXComplete(enter,true);
    if(!enter&&returned==12){
     if(scenario==1)d.cancelControlScan();
     if(scenario==2)b->totalDeadline=nowMs+10000;
    }
   }
  }
  assert(!a->background&&c->scanSerial==1&&c->phase==Ath9kConnected&&!c->error[0]);
  assert(returned==visits&&visits==(scenario?12U:14U)&&r->fastChannelSwitches==2*visits);
  assert(r->stationLink&&c->channel==1&&r->security==security&&security->authorized);
  assert(d._resetGeneration==generation&&r->security->ccmp.txPN==79);
  assert(!c->coverage.running&&metric("Ath9kForegroundScanSerial")==77);
  assert(metric("Ath9kBackgroundScanVisitedMask")==8191&&metric("Ath9kBackgroundScanSerial")==1);
  assert(metric("Ath9kBackgroundScanHeardMask")==(scenario?0x1fdeU:0x1ffeU));
  assert(metric("Ath9kBackgroundScanRevisitMask")==(scenario?0:sparse));
  assert(!metric("Ath9kBackgroundScanProbeTXMask")&&!metric("Ath9kBackgroundScanProbeTimeoutMask"));
  assert(metric("Ath9kBackgroundScanCacheCount")==(scenario?12U:13U));
  assert(metric("Ath9kBackgroundScanFreshBSSCount")==(scenario?11U:12U));
  assert(metric("Ath9kBackgroundScanResult")==(scenario==1?Ath9kScanCancelled:Ath9kScanComplete));
  close(d);
 }
}
int main(){
 testSparseMenuScan();
 puts("AR9287 sparse channels: one bounded revisit, new vs cached BSS, PM ACKs, cancel and deadline passed");
 testBackgroundStop();
 puts("AR9287 background stop: native/external away and home recovery, 12 passive visits with verified resets, preserved link and five quarantine cases passed");
 {
  Ath9kPCIDevice d;auto *r=ready(d,true);setup(d,r);
  assert(d.startBackgroundScan());auto *b=d._advanced->background;
  for(unsigned i=0;i<3;++i){
   assert(d.serviceBackgroundScan(nowMs)&&b->waiting);
   r->txCount=0;d.backgroundTXComplete(true,false);
  }
  assert(d.serviceBackgroundScan(nowMs)&&b->phase==Ath9kBackgroundState::Exit);
  const auto generation=d._resetGeneration;
  assert(d.serviceBackgroundScan(nowMs)&&b->waiting);
  r->txCount=0;d.backgroundTXComplete(false,true);
  assert(d.serviceBackgroundScan(nowMs));nowMs+=151;
  assert(d.serviceBackgroundScan(nowMs)&&!d._advanced->background&&r->stationLink);
  assert(d._resetGeneration==generation&&r->security->ccmp.txPN==79);
  close(d);
 }
 for(bool chained:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,true);setup(d,r);
  auto *a=d._advanced;auto *c=d._control;const auto generation=d._resetGeneration;
  c->csaPending=true;c->csaChannel=2;c->csaAt=nowMs;
  d.controlTick();
  assert(a->background&&a->background->phase==Ath9kBackgroundState::ChannelSwitch&&a->background->detached);
  for(unsigned i=0;i<200&&!r->active;++i){nowMs+=10;d.continueIntegratedIQ();d.controlTick();}
  assert(r->active&&d._resetGeneration==generation+1);
  d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
  assert(d.configureStationTX());
  assert(d.serviceBackgroundScan(nowMs)&&a->background&&c->csaCount==0);
  uint8_t beacon[52]={0x80};memcpy(beacon+10,v_ap,6);memcpy(beacon+16,v_ap,6);
  beacon[32]=100;beacon[34]=1;beacon[36]=0;beacon[37]=3;memcpy(beacon+38,"AP1",3);
  beacon[41]=3;beacon[42]=1;beacon[43]=2;
  beacon[44]=37;beacon[45]=3;beacon[46]=1;beacon[47]=3;beacon[48]=4;
  beacon[10]^=2;d.controlObserve(beacon,49,60,nowMs);beacon[10]^=2;
  assert(!a->background->targetBeacon&&!c->csaPending);
  d.controlObserve(beacon,chained?49:44,60,nowMs);
  assert(a->background->targetBeacon&&d.serviceBackgroundScan(nowMs)&&!a->background);
  assert(r->stationLink&&r->security->authorized&&r->security->ccmp.txPN==79&&r->station.config.channel==2);
  assert(r->security->ccmp.pairwise.replay[0]==112&&a->association==1&&c->csaCount==1);
  assert(c->csaPending==chained);
  if(chained)assert(c->csaChannel==3&&c->csaQuiet&&r->txBlocked&&c->csaAt==nowMs+308);
  const auto &event=a->events[(a->head+a->count-1)%a->capacity];
  assert(event.eventType==Ath9kEventChannelChanged&&event.channel==2&&event.linkUp);
  close(d);
 }
 for(bool active:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d,true);setup(d,r);const auto generation=d._resetGeneration;
  const uint8_t target[]={'A','P','1'};
  Ath9kAdvancedRequest q={};q.version=ATH9K_ADVANCED_ABI;q.size=sizeof(q);q.token=1;q.operation=Ath9kAdvScan;
  q.cookie=7;q.flags=active?Ath9kAdvActiveScan:0;q.scanChannelMask=2;
  q.ssidLength=sizeof(target);memcpy(q.ssid,target,sizeof(target));
  Ath9kAdvancedReply reply={};
  assert(!d.advancedAction(&d,&q,&reply,&owner,nullptr));auto *b=d._advanced->background;
  assert(b->remaining==2&&b->activeRequested==active&&b->probe.requested==active&&!memcmp(b->probe.ssid,target,3));
  assert(d.serviceBackgroundScan(nowMs)&&b->waiting);r->txCount=0;d.backgroundTXComplete(true,true);
  assert(d.serviceBackgroundScan(nowMs));assert(b->detached&&b->phase==Ath9kBackgroundState::Away);
  if(!active)assert(b->fast&&r->active&&d._resetGeneration==generation&&!r->stationRequested&&!r->engine.ackEnabled);
  if(!active){
   const uint8_t ethernet[18]={0,0,0,0,0,0,0,0,0,0,0,0,8,0};uint8_t data[2048];
   const auto length=fromAP(ethernet,sizeof(ethernet),data);
   assert(!d.receiveOrderedStationData(data,length)&&!delivered);
  }
  for(unsigned i=0;i<1800&&d._advanced->background;++i){nowMs+=10;
   if(d._resetReinitPending||d._integratedAsyncPending||r->active)d.continueIntegratedIQ();
   // Model physical completion of calibration and Probe Requests on the
   // away channel. Neither is inferred from a queued command.
   b=d._advanced->background;
   if(!b)break;
   if(active&&r->active&&b->phase==Ath9kBackgroundState::Away){
    assert(r->scanTX&&r->stationRequested);
    d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
    if(!r->stationConfigured)assert(d.configureStationTX());
   }
   d.serviceBackgroundScan(nowMs);
   b=d._advanced->background;
   if(!b)break;
   if(b->phase==Ath9kBackgroundState::Exit&&b->waiting){r->txCount=0;d.backgroundTXComplete(false,true);}
   else if(active&&b->phase==Ath9kBackgroundState::Away)r->txCount=0;
  }
  assert(!d._advanced->background&&r->active&&r->station.phase==W::Phase::Associated&&r->stationLink);
  assert(r->security->ccmp.txPN==79&&r->security->ccmp.pairwise.replay[0]==112);
  if(!active)assert(d._resetGeneration==generation&&r->fastChannelSwitches==2);
  else assert(d._resetGeneration>=generation+2);
  q.operation=Ath9kAdvEvent;q.scanChannelMask=0;
  for(unsigned i=0;i<=d._advanced->capacity&&reply.eventType!=Ath9kEventScanDone;++i)
   assert(!d.advancedAction(&d,&q,&reply,&owner,nullptr));
  assert(d._advanced->scanDoneEvents==1&&reply.cookie==7);
  assert(reply.eventFlags==(active?Ath9kScanPassiveFallback:Ath9kScanComplete));
  close(d);
 }
 // Coexistence reports contain only validated affected channels and expire.
 Ath9k::HTCoexistence::State state;uint8_t beacon[100]={0x80};memcpy(beacon+10,v_ap,6);memcpy(beacon+16,v_ap,6);
 beacon[36]=3;beacon[37]=1;beacon[38]=5;beacon[39]=45;beacon[40]=26;beacon[42]=0x40;
 assert(state.beacon(beacon,67,5,Ath9k::ChannelSpec{1,1},100)&&state.restricted(101));
 uint8_t report[22];auto n=state.report(report,sizeof(report),101);assert(n==9&&report[0]==4&&report[1]==0&&report[4]==4&&report[5]==73&&report[8]==5);
 assert(!state.report(report,sizeof(report),102)&&!state.restricted(1800100));
 uint8_t request[29]={0xd0};request[24]=4;request[25]=0;request[26]=72;request[27]=1;request[28]=1;
 assert(state.action(request,29,200)&&state.reportPending);request[27]=2;assert(!state.action(request,29,200));
 {
  Ath9kPCIDevice d;auto *r=ready(d,true);setup(d,r);failTimer=true;
  assert(!d.startBackgroundScan()&&!d._advanced->background);
  failTimer=false;close(d);
 }
 // A malformed RF grant must not authorize a synth write.
 for(const uint32_t grant:{0U,0xffffffffU}){
  Ath9kPCIDevice d;auto *r=ready(d,true);setup(d,r);assert(d.startBackgroundScan());mmio[0x9c20/4]=grant;
  const auto synth=mmio[0x9874/4];const int result=d.fastBackgroundChannel(2);
  assert(result==(grant?-1:0)&&mmio[0x997c/4]==0&&mmio[0x9874/4]==synth);
  d.abortBackgroundScan();close(d);
 }
 // Partial input may never change the negotiated restriction or scan interval.
 Ath9k::HTCoexistence::State malformed;uint8_t trailing[30]={0xd0};
 trailing[24]=4;trailing[26]=72;trailing[27]=1;trailing[28]=4;trailing[29]=73;
 assert(!malformed.action(trailing,sizeof(trailing),55)&&!malformed.restricted(56));
 beacon[39]=0;
 assert(malformed.beacon(beacon,39,5,Ath9k::ChannelSpec{1,1},100));
 puts("Background channel transactions: passive HT20 RF-bus fast visits without reset; directed active calibrated visits; home IQ/PTK/PN/BA restoration and bounded 20/40 coexistence parsing/report passed");
}
