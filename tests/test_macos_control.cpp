#include "StationAdapterFixture.hpp"
#include <memory>
static Ath9kControlRequest request(){Ath9kControlRequest q={};q.version=1;q.size=sizeof(q);return q;}
static Ath9kControlReply *reply=nullptr;
static IOReturn call(Ath9kPCIDevice &d,unsigned s,Ath9kControlRequest q=request()){return d.controlRequest(s,q,*reply);}
static void setup(Ath9kPCIDevice &d){prepare(d);memcpy(d._macAddress,v_sta,6);
 d._boardCalibration.regulatoryDomain[0]=0x809c;
 for(unsigned i=0;i<3;++i)d._boardCalibration.ctl[i].index=uint8_t(0x30U|((i==0)?1U:(i==1)?2U:5U));
 d._integratedRunning=d._integratedAsyncPending=false;d._iqIntegratedReport=I::Report();
 mmio[0x981c/4]=0;mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;
 emulateAGC=emulateNF=true;
 assert(d.initializeControl()&&d.preparePassiveRX()&&d.prepareStationTXMemory());
 assert(d.initializeDevicePower());assert(d.networkEnable(true));
 auto q=request();q.country[0]='B';q.country[1]='R';assert(call(d,Ath9kSetCountry,q)==0);
 assert(reply->rxChannelMask==0x1fff&&reply->txChannelMask==0x1fff&&!reply->linkUp);
}
static void step(Ath9kPCIDevice &d){nowMs+=20;if(d._integratedAsyncPending||d._resetReinitPending||d.passiveRXActive())d.continueIntegratedIQ();d.controlTick();}
static void dispose(Ath9kPCIDevice &d){d.stopControl();d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);d.releasePassiveRX();d.releaseControl();d.stopDevicePower();assert(!dmaBytes&&!txTestBytes);}
static Ath9kControlRequest profile(){auto q=request();q.flags=3;q.channel=13;q.security=Ath9kWPA2PSK;q.powerLimitTwiceDb=20;
 q.country[0]='B';q.country[1]='R';q.ssidLength=3;memcpy(q.ssid,"AP1",3);memcpy(q.bssid,v_ap,6);memcpy(q.pmk,v_pmk,32);return q;}
static R *live(Ath9kPCIDevice &d){setup(d);assert(call(d,Ath9kConnect,profile())==0);
 for(unsigned i=0;i<400&&!d._passiveRX->active;++i)step(d);
 auto *r=d._passiveRX;assert(r->active);
 d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;r->iqStarted=true;r->nextIQMs=nowMs+1200000;
 assert(d.configureStationTX());r->station.phase=W::Phase::Associated;r->station.aid=3;r->station.lastBeacon=nowMs;
 r->security->authorized=true;d.stationLinkUpdate();step(d);assert(r->stationLink&&d._control->phase==Ath9kConnected);return r;
}
static size_t advertisement(uint8_t *p,unsigned ch,const uint8_t *bssid,unsigned next=0){
 memset(p,0,128);p[0]=0x80;p[34]=0x11;p[32]=100;memcpy(p+10,bssid,6);memcpy(p+16,bssid,6);
 const uint8_t ie[]={0,3,'A','P','1',3,1,uint8_t(ch),48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
 memcpy(p+36,ie,sizeof(ie));size_t n=36+sizeof(ie);
 if(next){p[n++]=37;p[n++]=3;p[n++]=1;p[n++]=uint8_t(next);p[n++]=0;}return n;
}
static void forceStopQuirk(){stuckDMA=true;mmio[0x00fc/4]=0x281c0;mmio[0x806c/4]=0x2880;}
static R *observedResetOwner=nullptr;
static std::vector<uint8_t> preResetRX,preResetTX;
static unsigned preResetSync=0;
static void noReuseBeforeResetProof(){
 if(!observedResetOwner->dmaResetProofVerified){
  assert(syncOut==preResetSync&&!memcmp(dmaBytes,preResetRX.data(),preResetRX.size()));
  assert(!memcmp(txTestBytes,preResetTX.data(),preResetTX.size()));
 }
}
static void disposeQuarantined(Ath9kPCIDevice &d,R *r){
 d.stopControl();d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);
 d.releasePassiveRX();assert(!d._passiveRX&&dmaBytes&&txTestBytes&&!frees&&!unmaps);
 // Test-only physical power removal. Production retains both mappings.
 stuckDMA=stuckTX=stuckBME=false;pciCommand=2;mmio[0x0008/4]=mmio[0x0840/4]=0;
 r->txCommand->release();r->txMemory->release();r->command->release();r->mapper->release();r->memory->release();delete r;
 d.releaseControl();d.stopDevicePower();assert(!dmaBytes&&!txTestBytes);
}

enum class IQRetryResult { Complete, Exhausted, Cancelled };

static void initialIQRetry(IQRetryResult result) {
 Ath9kPCIDevice d;
 setup(d);
 auto q=profile();q.channel=1;
 assert(call(d,Ath9kConnect,q)==0);
 auto *rx=d._passiveRX;
 auto &cal=d._iqIntegratedReport.asyncIQ;
 for(unsigned i=0;i<400&&!rx->active;++i)step(d);
 assert(rx->active&&!rx->stationConfigured);
 fillBeacon(rx,rx->cursor);
 step(d);
 assert(cal.pending&&rx->iqAttempts==1&&!d.stationTXOperational()&&!rx->txInFlight);
 assert(d._control->phase==Ath9kPreparing&&d._control->waiting);

 nowMs=cal.deadlineMs;
 d.servicePassiveRX(false);
 d.controlTick();
 assert(rx->active&&cal.report.iqTimeouts==1&&cal.report.iqRetryPending&&!cal.report.iqValid);

 nowMs=rx->nextIQMs;
 d.servicePassiveRX(false);
 d.controlTick();
 assert(rx->active&&cal.pending&&rx->iqAttempts==2);
 nowMs=rx->startedMs+50000;
 d.servicePassiveRX(false);
 d.controlTick();
 assert(rx->active&&cal.pending&&cal.report.iqTimeouts==1&&!d.stationTXOperational());
 assert(call(d,Ath9kGetStatus)==0&&reply->phase==Ath9kPreparing&&!reply->iqValid&&!reply->linkUp&&!reply->scanning);

 if(result==IQRetryResult::Cancelled){
  assert(call(d,Ath9kDisconnect)==0);
  d.controlTick();
  assert(d._control->phase==Ath9kIdle&&!d._control->initialRadioDeadline&&!rx->active&&!cal.pending);
  dispose(d);
  return;
 }
 if(result==IQRetryResult::Exhausted){
  nowMs=cal.deadlineMs;
  d.servicePassiveRX(false);
  d.controlTick();
  assert(cal.report.iqTimeouts==2&&!cal.pending&&!cal.report.iqValid&&!rx->active);
  assert(!rx->retainedForSafety&&!d._recoveryUncertain&&!(pciCommand&4U));
  const auto *detail=OSDynamicCast(OSString,d.getProperty("Ath9kControlInitialRadioFailure"));
  assert(detail&&std::string(detail->getCStringNoCopy())=="iq-retry-exhausted");
  assert(call(d,Ath9kGetStatus)==0&&reply->phase==Ath9kRadioError&&!reply->scanning);
  assert(std::string(reply->lastError)=="station-not-ready-timed-out"&&!d._control->profileValid);
  const uint8_t empty[32]={};assert(!memcmp(rx->security->pmk,empty,32));
  assert(call(d,Ath9kConnect,q)==0&&reply->phase==Ath9kPreparing);
  assert(!d.getProperty("Ath9kControlInitialRadioFailure"));
  dispose(d);
  return;
 }

 mmio[C::kTiming4/4]&=~C::kDoCal;
 for(unsigned chain=0;chain<2;++chain){
  const uint32_t offset=chain*C::kTiming4ChainStride;
  mmio[(C::kMeas0+offset)/4]=16384;mmio[(C::kMeas1+offset)/4]=16384;
  mmio[(C::kMeas2+offset)/4]=128;
 }
 step(d);
 assert(rx->active&&rx->stationConfigured&&d.stationTXOperational()&&cal.report.iqValid);
 assert(cal.report.iqCompletions==1&&cal.report.iqTimeouts==1);
 assert(call(d,Ath9kGetStatus)==0&&reply->phase==Ath9kConnecting&&reply->iqValid&&!reply->linkUp);
 assert(d._control->readyDeadline==nowMs+45000);
 dispose(d);
}

int main(){std::unique_ptr<Ath9kControlReply> buffer(new Ath9kControlReply);reply=buffer.get();
 for(auto result:{IQRetryResult::Complete,IQRetryResult::Exhausted,IQRetryResult::Cancelled})initialIQRetry(result);
 puts("Initial native IQ: retry completes past the old association deadline, TX gated until valid IQ, exhausted/cancelled retries stop safely");
 {
  Ath9kPCIDevice d;auto *r=live(d);IOUserClient *client=nullptr;
  assert(d.newUserClient(testTask,nullptr,ATH9K_CONTROL_TYPE,nullptr,&client)==0&&client);
  Ath9kLinkInfo info={};IOExternalMethodArguments method;
  method.structureOutput=&info;method.structureOutputSize=sizeof(info);
  assert(client->externalMethod(ATH9K_LINK_INFO_SELECTOR,&method)==0);
  assert(info.version==ATH9K_LINK_INFO_ABI&&info.size==sizeof(info)&&info.generation==d._resetGeneration);
  assert(info.channel==13&&info.channelWidthMHz==20&&!info.rxRateKbps&&!info.txRateKbps&&!memcmp(info.bssid,v_ap,6));
  r->station.htActive=r->station.ht40Active=d._iqIntegratedReport.asyncIQ.ht40=true;
  r->linkRXRateKbps=300000;r->linkTXRateKbps=270000;
  assert(client->externalMethod(ATH9K_LINK_INFO_SELECTOR,&method)==0);
  assert(info.channelWidthMHz==40&&info.rxRateKbps==300000&&info.txRateKbps==270000);
  --method.structureOutputSize;
  assert(client->externalMethod(ATH9K_LINK_INFO_SELECTOR,&method)==kIOReturnBadArgument);
  ++method.structureOutputSize;r->security->authorized=false;
  assert(client->externalMethod(ATH9K_LINK_INFO_SELECTOR,&method)==kIOReturnNotReady);
  assert(!info.version&&!info.channelWidthMHz&&!info.rxRateKbps&&!info.txRateKbps);
  r->station.htActive=r->station.ht40Active=d._iqIntegratedReport.asyncIQ.ht40=false;
  client->free();dispose(d);
 }
 for(bool both:{false,true})for(bool disconnect:{false,true}){
  Ath9kPCIDevice d;auto *r=live(d);const auto generation=d._resetGeneration;
  r->txInFlight=true;r->txBatchCount=1;r->txBatchDone=0;r->txStopVerified=false;
  mmio[0x0840/4]=0;mmio[0x0a00/4]=1;mmio[0x0880/4]=0;
  if(both)forceStopQuirk();
  if(disconnect)assert(call(d,Ath9kDisconnect)==0);
  else assert(call(d,Ath9kConnect,profile())==0);
  if(disconnect&&d._control->disconnectTXPending)nowMs=d._control->disconnectDeadline;
  d.controlTick();
  assert(r->dmaResetProofVerified&&!r->retainedForSafety&&!d._recoveryUncertain);
  assert(!r->active&&!r->stationLink&&!d._iqIntegratedReport.iqValid);
  assert(r->controlDMAResetAttempts==1&&r->controlDMAResetProofs==1);
  if(disconnect){assert(d._control->phase==Ath9kIdle&&!d._resetReinitPending&&!r->security);
   assert(call(d,Ath9kConnect,profile())==0);}
  for(unsigned i=0;i<400&&!r->active;++i)step(d);
  assert(r->active&&!r->stationConfigured&&!d._iqIntegratedReport.iqValid&&d._resetGeneration==generation+1);
  assert(d._control->phase!=Ath9kRadioError&&!d._recoveryUncertain&&!r->retainedForSafety);
  dispose(d);
 }
 for(unsigned fault=0;fault<6;++fault){
  // Defensive path: a late software rejection must retain the current report.
  // Keep the adapter reusable ONLY if fresh idle readback also passes.
  Ath9kPCIDevice d;setup(d);assert(call(d,Ath9kScan)==0);d.controlTick();
  auto *r=d._passiveRX;assert(d._resetReinitPending);
  const auto original=d._boardCalibration;
  for(unsigned i=0;i<3;++i)d._boardCalibration.ctl[i].edges[1][0].channelBin=0;
  d._iqIntegratedReport.iqValid=true; // Stale previous success must be replaced.
  if(fault==1)mmio[0x00fc/4]=0x281c0;
  if(fault==2)mmio[E::kPHYActive/4]=1;
  if(fault==3)mmio[0x806c/4]=0x00100000;
  if(fault==4)mmio[E::kIER/4]=1;
  if(fault==5)mmio[0x0008/4]=0xffffffffU;
  d.continueIntegratedIQ();if(fault)d.controlTick();
  assert(d._iqIntegratedReport.result==I::Result::InvalidBoard&&!d._iqIntegratedReport.anyWrite);
  assert(d._iqIntegratedReport.powerResult==Ath9k::AR9287PowerControl::Result::InvalidCTL&&!d._iqIntegratedReport.iqValid);
  assert(d._control->phase==Ath9kRadioError&&!r->active&&!r->lease&&!d._resetReinitPending&&!r->dmaResetAttempts);
  if(!fault){
   assert(!d._recoveryUncertain&&!r->retainedForSafety&&r->engine.stopped&&d._operationalRecoverable);
   assert(call(d,Ath9kGetStatus)==0&&std::string(reply->lastError)=="channel-plan-rejected"&&!reply->iqValid);
   assert(!timerDeadlines.count(d._iqTimer));
   d._boardCalibration=original;auto q=profile();q.channel=1;assert(call(d,Ath9kConnect,q)==0);
   for(unsigned i=0;i<400&&!r->active;++i)step(d);
   assert(r->active&&!r->stationConfigured);dispose(d);
  }else{assert(d._recoveryUncertain&&r->retainedForSafety);disposeQuarantined(d,r);}
 }
 {
  // Capabilities and rejected requests are computed without touching MMIO.
  Ath9kPCIDevice d;setup(d);const auto gen=d._resetGeneration;
  for(unsigned i=0;i<3;++i){auto *e=d._boardCalibration.ctl[i].edges[1];
   e[1].channelBin=162;e[2].channelBin=e[3].channelBin=0;}
  ioObserver=[](){assert(false&&"preflight touched hardware");};
  auto country=request();country.country[0]='B';country.country[1]='R';assert(call(d,Ath9kSetCountry,country)==0);
  assert(reply->rxChannelMask==0x7ff&&reply->txChannelMask==0x7ff);
  assert(d._control->channels.countryRX==0x1fff&&d._control->channels.rejectedRX==0x1800);
  assert(strings[static_cast<const OSString *>(properties["Ath9kControlChannel12PowerPlan"])]=="invalid-ctl-edges");
  assert(strings[static_cast<const OSString *>(properties["Ath9kControlCTL0TX2Edges"])]=="112:60,162:60,0:00,0:00");
  assert(call(d,Ath9kConnect,profile())==kIOReturnNotPermitted&&!d._control->profileValid);
  assert(d._resetGeneration==gen&&!d._resetReinitPending&&!(pciCommand&4U));
  for(unsigned i=0;i<3;++i)d._boardCalibration.ctl[i].edges[1][0].channelBin=0;
  assert(call(d,Ath9kScan)==kIOReturnNotPermitted&&!d._control->scan&&!d._recoveryUncertain);
  ioObserver=nullptr;dispose(d);
 }
 {
  // A CTL prefix valid through channel 11, rejected at 12/13 by the current
  // strict planner. A failed optional scan channel must not strand channel 1.
  Ath9kPCIDevice d;setup(d);
  for(unsigned i=0;i<3;++i){auto *e=d._boardCalibration.ctl[i].edges[1];
   e[1].channelBin=162;e[2].channelBin=e[3].channelBin=0;}
  assert(call(d,Ath9kScan)==0);unsigned visited=0;
  for(unsigned i=0;i<5000&&d._control->scan;++i){step(d);
   if(d._passiveRX->active)visited|=1U<<(d._control->channel-1);}
  if(d._control->phase==Ath9kRadioError)fprintf(stderr,"CTL scan: gen=%u channel=%u visited=%x INI=%s power=%s retain=%d\n",d._resetGeneration,d._control->channel,visited,
   strings[static_cast<const OSString *>(properties["Ath9kIntegratedINIStatus"])].c_str(),
   strings[static_cast<const OSString *>(properties["Ath9kIntegratedINIPowerPlanStatus"])].c_str(),d._passiveRX->retainedForSafety);
  assert(d._control->phase==Ath9kIdle&&d._control->scanSerial==1&&visited==0x7ff);
  assert(!d._recoveryUncertain&&!d._passiveRX->retainedForSafety);
  auto q=profile();q.channel=1;assert(call(d,Ath9kConnect,q)==0);
  for(unsigned i=0;i<400&&!d._passiveRX->active;++i)step(d);
  assert(d._passiveRX->active&&!d._passiveRX->stationConfigured);dispose(d);
 }
 for(unsigned stage=0;stage<2;++stage)for(unsigned action=0;action<3;++action){
  // Cancel between a clean/quirk reset and the first INI callback. No brief
  // RX restart is permitted after the explicit stop request reaches the gate.
  Ath9kPCIDevice d;setup(d);assert(call(d,Ath9kScan)==0);auto *r=d._passiveRX;d.controlTick();
  if(stage){for(unsigned i=0;i<400&&!r->active;++i)step(d);
   assert(r->active);forceStopQuirk();d._control->waiting=false;d._control->pending=true;d.controlTick();}
  assert(d._resetReinitPending&&!r->active&&!r->lease&&r->engine.stopped);
  const auto gen=d._resetGeneration,out=syncOut;
  assert(call(d,action==0?Ath9kCancelScan:action==1?Ath9kDisconnect:Ath9kForget)==0);
  assert(!d._resetReinitPending&&!r->dmaResetRestartPending&&!timerDeadlines.count(d._iqTimer));
  for(unsigned i=0;i<20;++i)step(d);
  assert(d._control->phase==Ath9kIdle&&!d._control->scan&&!r->active&&!(pciCommand&4U));
  assert(d._resetGeneration==gen&&syncOut==out&&!r->retainedForSafety&&!d._recoveryUncertain);dispose(d);
 }
 {
  // Every one of 13 channel stops hits the real signature, including the
  // final scan stop. Planned transitions must not exhaust fault recovery.
  Ath9kPCIDevice d;setup(d);assert(call(d,Ath9kScan)==0);auto *r=d._passiveRX;
  r->dmaResetBurst=3;r->dmaResetWindowMs=nowMs;const auto firstGen=d._resetGeneration;
  for(unsigned ch=1;ch<=13;++ch){
   for(unsigned i=0;i<400&&!(r->active&&d._control->channel==ch);++i)step(d);
   assert(r->active&&d._control->channel==ch&&!r->stationRequested&&!r->txInFlight);
   uint8_t p[128],bssid[6]={2,0,0,0,0,uint8_t(ch)};const auto n=advertisement(p,ch,bssid);
   d.controlObserve(p,n,41,nowMs);assert(d._control->cache.entries[ch-1].rssi==-54);
   r->dmaResetProofVerified=false;observedResetOwner=r;
   preResetRX.assign(dmaBytes,dmaBytes+R::totalBytes);preResetTX.assign(txTestBytes,txTestBytes+R::txMemoryBytes);preResetSync=syncOut;
   forceStopQuirk();ioObserver=noReuseBeforeResetProof;d._control->waiting=false;d._control->pending=true;d.controlTick();ioObserver=nullptr;
   assert(!d._recoveryUncertain&&!r->retainedForSafety&&r->controlDMAResetAttempts==ch&&r->controlDMAResetProofs==ch);
   assert(!r->controlDMAResetFailures&&r->dmaResetBurst==3&&allocations==2&&mappings==2&&!frees&&!unmaps);
   assert(d._resetGeneration==firstGen+ch); // Exactly one full INI per visited channel.
   assert(call(d,Ath9kGetStatus)==0&&!reply->iqValid);
  }
  assert(d._control->phase==Ath9kIdle&&d._control->scanSerial==1&&d._control->cache.count==13);
  assert(!r->active&&!r->lease&&!d._resetReinitPending&&!r->dmaResetRestartPending&&!(pciCommand&4U));
  const auto gen=d._resetGeneration;for(unsigned i=0;i<10;++i)step(d);assert(d._resetGeneration==gen&&!r->active);
  // A later explicit connection starts fresh; scan IQ cannot authorize TX.
  assert(call(d,Ath9kConnect,profile())==0);for(unsigned i=0;i<400&&!r->active;++i)step(d);
  assert(r->active&&r->stationRequested&&!r->stationConfigured&&!r->security->authorized);
  assert(d._resetGeneration==gen+1&&!d.configureStationTX());dispose(d);
 }
 for(unsigned operation=0;operation<3;++operation){
  // Cancel, disconnect and forget all use a verified idle reset, no restart.
  Ath9kPCIDevice d;setup(d);assert(call(d,Ath9kScan)==0);auto *r=d._passiveRX;
  for(unsigned i=0;i<400&&!r->active;++i)step(d);
  assert(r->active);
  forceStopQuirk();assert(call(d,operation==0?Ath9kCancelScan:operation==1?Ath9kDisconnect:Ath9kForget)==0);step(d);
  assert(d._control->phase==Ath9kIdle&&!d._control->scan&&!r->active&&!r->retainedForSafety&&!d._recoveryUncertain);
  assert(r->controlDMAResetProofs==1&&!d._resetReinitPending&&!r->dmaResetRestartPending&&!(pciCommand&4U));
  const auto gen=d._resetGeneration;for(unsigned i=0;i<20;++i)step(d);assert(!r->active&&d._resetGeneration==gen);dispose(d);
 }
 {
  // Scan from an authorized station restores the selected home profile,
  // but requires a new IQ generation AND a new WPA handshake.
  Ath9kPCIDevice d;auto *r=live(d);const auto gen=d._resetGeneration;
  assert(call(d,Ath9kScan)==0);forceStopQuirk();d.controlTick();
  assert(!r->security->authorized&&!r->stationLink&&r->controlDMAResetProofs==1);
  for(unsigned i=0;i<5000&&d._control->scan;++i){step(d);
   if(r->active&&d._control->channel==13){forceStopQuirk();d._control->waiting=false;d._control->pending=true;d.controlTick();}}
  for(unsigned i=0;i<400&&!r->active;++i)step(d);
  assert(!d._control->scan&&d._control->scanSerial==1&&r->active&&d._control->channel==13);
  assert(d._resetGeneration==gen+14&&r->controlDMAResetProofs==2&&!r->stationConfigured&&!r->security->authorized&&!r->stationLink);
  assert(!d.configureStationTX());
  forceStopQuirk();assert(call(d,Ath9kDisconnect)==0);step(d);
  assert(d._control->phase==Ath9kIdle&&!r->active&&!r->security&&!d._resetReinitPending&&r->controlDMAResetProofs==3);dispose(d);
 }
 for(unsigned fault=0;fault<10;++fault){
  Ath9kPCIDevice d;setup(d);assert(call(d,Ath9kScan)==0);auto *r=d._passiveRX;
  for(unsigned i=0;i<400&&!r->active;++i)step(d);
  assert(r->active);
  const auto out=syncOut;forceStopQuirk();
  if(fault==0)resetClearsDMA=false;
  if(fault==1)mmio[0x00fc/4]=0xffffffffU;
  if(fault==2)stuckBME=true;
  if(fault==3){stuckTX=true;mmio[0x0840/4]=1;r->txInFlight=true;r->txBatchCount=1;r->txBatchDone=0;}
  if(fault==4)mmio[0x00fc/4]=0x281b0;
  if(fault==5)mmio[0x4020/4]=0xdeadbeef;
  if(fault==6)failTimer=true;
  if(fault==7)mmio[0x806c/4]=0x00102880; // PCU not idle.
  if(fault==8)ioObserver=[](){mmio[E::kIER/4]=1;}; // IRQ mask cannot be proved.
  if(fault==9)d._iqIntegratedReport.cleanupFailed=true;
  d._control->waiting=false;d._control->pending=true;d.controlTick();ioObserver=nullptr;
  assert(d._control->phase==Ath9kRadioError&&!d._control->scan&&d._control->scanSerial==1);
  assert(r->retainedForSafety&&d._recoveryUncertain&&!r->active&&!d._resetReinitPending&&syncOut==out&&!frees&&!unmaps);
  assert(!d._resumeResetAuthorized&&!d._dmaResetAuthorized);
  assert(r->controlDMAResetAttempts==(fault==0||fault==5||fault==6?1U:0U));
  if(fault==0||fault==5||fault==6)assert(r->controlDMAResetFailures==1);
  // A historical IQ success and a later disconnect cannot hide the fault.
  d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
  assert(call(d,Ath9kGetStatus)==0&&!reply->iqValid);const std::string first=reply->lastError;
  assert(!first.empty());
  assert(call(d,Ath9kDisconnect)==(fault==6?kIOReturnError:kIOReturnSuccess));d.controlTick();
  assert(call(d,Ath9kGetStatus)==0&&reply->lastError==first&&!reply->iqValid);
  disposeQuarantined(d,r);
 }
 for(unsigned fault=0;fault<5;++fault){
  // AR9287 0.0.79 disconnect: DMA RXE and PCU stay busy after RXD.
  Ath9kPCIDevice d;auto *r=live(d);
  assert(call(d,Ath9kDisconnect)==0);
  if(d._control->disconnectTXPending)nowMs=d._control->disconnectDeadline;
  forceStopQuirk();mmio[0x806c/4]=fault==1?0x00102400:0x00902400;
  if(fault==2)stuckBME=true;
  if(fault==3)resetClearsDMA=false;
  observedResetOwner=r;preResetSync=syncOut;
  preResetRX.assign(dmaBytes,dmaBytes+R::totalBytes);
  preResetTX.assign(txTestBytes,txTestBytes+R::txMemoryBytes);
  ioObserver=fault!=4?noReuseBeforeResetProof:+[]{
   noReuseBeforeResetProof();
   if(mmio[0x0008/4]==0x24)
    mmio[0x8048/4]&=~E::kRXGuard;
  };
  d.controlTick();ioObserver=nullptr;
  assert(r->controlDMAResetAttempts==(fault==0||fault==3?1U:0U));
  assert(syncOut==preResetSync&&!d._resetReinitPending&&!r->active);
  if(!fault){
   assert(d._control->phase==Ath9kIdle&&r->controlDMAResetProofs==1&&r->dmaResetProofVerified);
   assert(!r->retainedForSafety&&!r->lease&&!d._recoveryUncertain&&!(pciCommand&4U));
   assert(!mmio[0x981c/4]&&!mmio[E::kIER/4]);
   assert(call(d,Ath9kScan)==0);
   for(unsigned i=0;i<400&&!r->active;++i)step(d);
   assert(r->active&&d._control->scan&&!d._recoveryUncertain);
   dispose(d);
  }else{
   assert(d._control->phase==Ath9kRadioError&&r->retainedForSafety&&d._recoveryUncertain);
   assert(r->controlDMAResetFailures==(fault==3?1U:0U));disposeQuarantined(d,r);
  }
 }
 {
  // If profile preparation fails after a proved reset, cancel queued INI.
  Ath9kPCIDevice d;auto *r=live(d);forceStopQuirk();
  failHeapBytes=sizeof(Ath9kSecuritySession);
  assert(!d.controlRetune(12,true)&&d._resetReinitPending);d.controlFailure("profile-allocation-failed");
  assert(!d._resetReinitPending&&!d._recoveryPending&&!r->active&&!(pciCommand&4U));
  failHeapBytes=0;dispose(d);
 }
 {
  // Physical 0.0.65 scan: channel 6, RXE remains set, DMADBG_7=0x281c0.
  Ath9kPCIDevice d;setup(d);assert(call(d,Ath9kScan)==0);auto *r=d._passiveRX;
  for(unsigned i=0;i<3000&&!(r->active&&d._control->channel==6);++i)step(d);
  assert(r->active&&d._control->channel==6);
  stuckDMA=true;mmio[0x00fc/4]=0x281c0;mmio[0x806c/4]=0x2880;
  for(unsigned i=0;i<400&&d._control->channel==6&&d._control->scan;++i)step(d);
  assert(d._control->scan&&d._control->channel==7&&!d._recoveryUncertain&&!r->retainedForSafety);
  assert(r->dmaResetAttempts==1&&r->dmaResetProofVerified&&allocations==2&&mappings==2);
  assert(call(d,Ath9kDisconnect)==0);
  for(unsigned i=0;i<400&&d._control->cancel;++i)step(d);
  dispose(d);
 }
 {
  Ath9kPCIDevice d;setup(d);auto q=profile();q.channel=14;assert(call(d,Ath9kConnect,q)==kIOReturnBadArgument);
  q=profile();q.country[0]='U';q.country[1]='S';assert(call(d,Ath9kConnect,q)==kIOReturnNotPermitted);
  assert(!(pciCommand&4U)&&!d._control->profileValid);
  assert(call(d,Ath9kScan)==0);assert(call(d,Ath9kConnect,profile())==kIOReturnBusy);
  unsigned visited=0,last=0;
  for(unsigned t=0;t<5000&&d._control->scan;++t){step(d);auto *r=d._passiveRX;
   if(r->active&&d._control->channel!=last){last=d._control->channel;visited|=1U<<(last-1);
    uint8_t p[64]={0x80};p[16]=2;p[21]=uint8_t(last);p[36]=0;p[37]=3;memcpy(p+38,"AP1",3);p[41]=3;p[42]=1;p[43]=uint8_t(last);
    d.controlObserve(p,44,55,nowMs);
    assert(!r->stationRequested&&!r->stationConfigured&&!r->txInFlight&&(mmio[0x8048/4]&E::kNoACKCTS));
   }
  }
  if(d._control->phase==Ath9kRadioError)fprintf(stderr,"scan failed: %s channel %u status %s INI %s\n",d._control->error,d._control->channel,d._passiveRX->status,I::resultName(d._iqIntegratedReport.result));
  if(d._control->phase==Ath9kRadioError)fprintf(stderr,"proof op=%s off=%x cleanup=%d cleanupoff=%x failure=%d off=%x retain=%d recoverable=%d uncertain=%d stopped=%d phyOff=%d gen=%u csa=%u\n",d._passiveRX->engine.failedOperation,d._passiveRX->engine.failedOffset,d._iqIntegratedReport.cleanupFailed,d._iqIntegratedReport.cleanupFailedOffset,d._iqIntegratedReport.failureValid,d._iqIntegratedReport.failedOffset,d._passiveRX->retainedForSafety,d._operationalRecoverable,d._recoveryUncertain,d._passiveRX->engine.stopped,d._iqIntegratedReport.phyOffConfirmed,d._resetGeneration,d._control->channel);
  assert(visited==0x1fff&&!d._control->scan&&d._control->scanSerial==1&&d._control->phase==Ath9kIdle);
  assert(!d._passiveRX->active&&!(pciCommand&4U)&&d._control->cache.count==13&&allocations==2&&mappings==2);
  assert(call(d,Ath9kGetStatus)==0&&reply->networkCount==13&&!reply->secure);
  assert(call(d,Ath9kConnect,profile())==0);
  for(unsigned i=0;i<400&&!d._passiveRX->active;++i)step(d);
  auto *r=d._passiveRX;assert(r->active&&r->stationRequested&&r->security&&!r->stationConfigured);
  assert(!memcmp(r->security->pmk,v_pmk,32)&&!d.getProperty("Ath9kStationPSK"));
  assert(call(d,Ath9kGetStatus)==0&&!reply->linkUp&&reply->channel==13&&reply->secure);
  assert(!d.configureStationTX()); // IQ is still invalid.
  d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;r->iqStarted=true;r->nextIQMs=nowMs+1200000;
  assert(d.configureStationTX());r->station.phase=W::Phase::Associated;r->station.aid=3;
  d.stationLinkUpdate();step(d);assert(!r->stationLink); // No WPA authorization, no link.
  r->security->authorized=true;d.stationLinkUpdate();step(d);assert(r->stationLink&&call(d,Ath9kGetStatus)==0&&reply->linkUp);
  auto country=request();country.country[0]='B';country.country[1]='R';assert(call(d,Ath9kSetCountry,country)==kIOReturnBusy);
  assert(call(d,Ath9kDisconnect)==0);
  for(unsigned i=0;i<20&&d._control->cancel;++i)step(d);
  assert(d._control->phase==Ath9kIdle&&!d._control->profileValid&&!r->security&&!r->active&&!(pciCommand&4U));dispose(d);
 }
 {
  Ath9kPCIDevice d;setup(d);assert(call(d,Ath9kScan)==0);step(d);
  assert(call(d,Ath9kCancelScan)==0);
  for(unsigned i=0;i<400&&d._control->scan;++i)step(d);
  assert(!d._control->scan&&d._control->phase==Ath9kIdle&&!d._passiveRX->active);dispose(d);
 }
 {
  Ath9kPCIDevice d;setup(d);IOUserClient *client=nullptr;testConsole=false;testRoot=false;
  assert(d.newUserClient(testTask,nullptr,ATH9K_CONTROL_TYPE,nullptr,&client)==kIOReturnNotPrivileged&&!client);
  testConsole=true;testForeground=false;
  assert(d.newUserClient(testTask,nullptr,ATH9K_CONTROL_TYPE,nullptr,&client)==kIOReturnNotPrivileged);
  testForeground=true;assert(d.newUserClient(testTask,nullptr,ATH9K_CONTROL_TYPE,nullptr,&client)==0&&client);
  Ath9kControlRequest q=request();IOExternalMethodArguments a;a.structureInput=&q;a.structureInputSize=sizeof(q);a.structureOutput=reply;a.structureOutputSize=sizeof(*reply);
  assert(client->externalMethod(Ath9kGetStatus,&a)==0);
  --a.structureOutputSize;assert(client->externalMethod(Ath9kGetStatus,&a)==kIOReturnBadArgument);++a.structureOutputSize;
  a.scalarInputCount=1;assert(client->externalMethod(Ath9kGetStatus,&a)==kIOReturnBadArgument);a.scalarInputCount=0;
  testConsole=false;assert(client->externalMethod(Ath9kGetStatus,&a)==kIOReturnNotPrivileged);testConsole=true;
  testTask=reinterpret_cast<task_t>(2);assert(client->externalMethod(Ath9kGetStatus,&a)==kIOReturnNotPrivileged);testTask=reinterpret_cast<task_t>(1);
  d._serviceStopping=true;assert(client->externalMethod(Ath9kGetStatus,&a)==kIOReturnNotAttached);client->free();d._serviceStopping=false;dispose(d);
 }
 {
  // The dedicated AR9287 adapter must honor DTPC and cancellation even
  // when Power Constraint lacks a Country element.
  Ath9kPCIDevice d;auto *r=live(d);auto *c=d._control;
  assert(c->requestedPower==20);
  uint8_t p[128];auto n=advertisement(p,13,v_ap,12);p[n-1]=4;
  d.controlObserve(p,n,55,nowMs);assert(c->csaQuiet&&c->csaChannel==12);
  n=advertisement(p,13,v_ap);p[35]=1;
  const uint8_t partial[]={32,1,1,150,6,0,0x40,0x96,0,5,0};
  memcpy(p+n,partial,sizeof partial);d.controlObserve(p,n+sizeof partial,55,nowMs);
  assert(c->csaPending&&c->csaChannel==13&&c->csaAt==nowMs&&r->txBlocked);
  assert(c->profile.powerLimitTwiceDb==10&&c->requestedPower==20);
  step(d);assert(!c->csaCount&&c->profile.channel==13);
  dispose(d);
 }
 {
  Ath9kPCIDevice d;auto *r=live(d);auto *c=d._control;
  // Model an already applied 5 dBm limit after tuning and an explicit
  // replacement. A missing element alone may not raise it.
  c->powerSources=Ath9k::RadioDiscovery::PowerHint::DTPC;
  c->profile.powerLimitTwiceDb=10;
  uint8_t p[128];auto n=advertisement(p,13,v_ap);d.controlObserve(p,n,55,nowMs);
  assert(!c->csaPending&&c->profile.powerLimitTwiceDb==10);
  const uint8_t dtpc[]={150,6,0,0x40,0x96,0,15,0};
  memcpy(p+n,dtpc,sizeof dtpc);d.controlObserve(p,n+sizeof dtpc,55,nowMs);
  assert(c->profile.powerLimitTwiceDb==20&&c->csaPending&&c->csaQuiet&&r->txBlocked);
  dispose(d);
 }
 {
  Ath9kPCIDevice d;auto *r=live(d);const auto gen=d._resetGeneration;
  uint8_t p[128];auto n=advertisement(p,13,v_ap,12);p[n-1]=4;
  d.controlObserve(p,n,55,nowMs);
  assert(d._resetGeneration==gen&&d._control->csaAt==nowMs+308&&d._control->csaQuiet&&r->txBlocked);
  n=advertisement(p,13,v_ap);d.controlObserve(p,n,55,nowMs);
  assert(d._control->csaPending&&d._control->csaChannel==13&&d._control->csaAt==nowMs);
  assert(!d._control->csaCount&&r->txBlocked);dispose(d);
 }
 {
  Ath9kPCIDevice d;auto *r=live(d);const auto gen=d._resetGeneration;
  uint8_t p[128];auto n=advertisement(p,13,v_ap,12);d.controlObserve(p,n,55,nowMs);
  assert(d._control->csaPending&&d._control->csaQuiet&&r->txBlocked&&(mmio[0x8048/4]&E::kNoACKCTS));
  step(d);assert(d._control->csaCount==1&&d._control->profile.channel==12&&!r->active&&!r->security->authorized);
  for(unsigned i=0;i<400&&!r->active;++i)step(d);
  assert(r->active&&d._resetGeneration==gen+1&&d._control->channel==12&&!r->stationConfigured&&!r->security->authorized);
  d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;r->iqStarted=true;r->nextIQMs=nowMs+1200000;
  assert(d.configureStationTX());r->station.phase=W::Phase::Associated;r->station.aid=3;r->station.lastBeacon=nowMs;r->security->authorized=true;d.stationLinkUpdate();step(d);
  n=advertisement(p,12,v_ap,36);d.controlObserve(p,n,55,nowMs);step(d);
  assert(d._control->phase==Ath9kRadioError&&!r->active&&!(pciCommand&4U)&&d._control->channel==12);dispose(d);
 }
 {
  const char *timeout[]={"station-not-ready-timed-out","beacon-wait-timed-out","open-authentication-timed-out",
      "association-timed-out","wpa2-message-1-timed-out","wpa2-message-3-timed-out",
      "wpa2-message-4-ack-timed-out","network-interface-disabled"};
  for(unsigned stage=0;stage<sizeof(timeout)/sizeof(*timeout);++stage){
   Ath9kPCIDevice d;setup(d);assert(call(d,Ath9kConnect,profile())==0);
   for(unsigned i=0;i<400&&!d._passiveRX->active;++i)step(d);
   auto *r=d._passiveRX;auto *c=d._control;
   assert(c->phase==Ath9kPreparing&&r->active&&!c->connectedOnce&&c->initialRadioDeadline);
   if(stage==7)assert(d.networkEnable(false));
   else if(stage){
    d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
    r->iqStarted=true;r->nextIQMs=nowMs+1200000;assert(d.configureStationTX());
    d.controlTick();assert(c->phase==Ath9kConnecting&&!c->waiting);
    r->station.phase=stage==1?W::Phase::Searching:stage==2?W::Phase::Authenticating:
        stage==3?W::Phase::Associating:W::Phase::Associated;
    if(stage>=4){r->station.aid=3;r->station.lastBeacon=nowMs;}
    if(stage>=5){
     auto &sec=*r->security;
     assert(sec.supplicant.begin(v_pmk,v_snonce,v_sta,v_ap,v_rsn,sizeof(v_rsn)));
     sec.begun=true;assert(d.processEAPOL(v_m1,sizeof(v_m1)));
     if(stage==6)assert(d.processEAPOL(v_m3,sizeof(v_m3))&&sec.waitingM4ACK&&!sec.authorized);
    }
    d.stationLinkUpdate();
    // The radio may return to searching before the overall deadline.
    r->station.lost(nowMs,15);d.stationLinkUpdate();
   }
   nowMs=c->waiting?c->initialRadioDeadline:c->readyDeadline;d.controlTick();
   assert(call(d,Ath9kGetStatus)==0&&reply->phase==Ath9kRadioError&&!reply->linkUp&&!reply->scanning);
   assert(std::string(reply->lastError)==timeout[stage]&&!c->scan&&!c->profileValid&&!c->roamAttempts&&!r->active);
   const uint8_t empty[32]={};assert(!memcmp(c->profile.pmk,empty,32)&&!memcmp(r->security->pmk,empty,32));
   assert(call(d,Ath9kConnect,profile())==0&&reply->phase==Ath9kPreparing);
   assert(!reply->lastError[0]&&c->connectionStage==Ath9kConnectionStage::Radio);
   dispose(d);
  }
 }
 {
  Ath9kPCIDevice d;auto *r=live(d);assert(d._control->connectedOnce);
  r->station.lost(nowMs,4);d.stationLinkUpdate();step(d);
  for(unsigned i=0;i<1200&&!d._control->scan;++i)step(d);
  assert(d._control->scan&&d._control->roaming);
  uint8_t p[128],other[6];memcpy(other,v_ap,6);++other[5];bool observed=false;
  for(unsigned i=0;i<5000&&(d._control->scan||d._control->waiting||d._control->pending);++i){step(d);
   if(d._control->scan&&r->active&&d._control->channel==6&&!observed){auto n=advertisement(p,6,other);d.controlObserve(p,n,60,nowMs);observed=true;}}
  if(d._control->phase==Ath9kRadioError)fprintf(stderr,"roam error %s\n",d._control->error);
  assert(observed&&d._control->roamCount==1&&d._control->profile.channel==6&&!memcmp(d._control->profile.bssid,other,6));
  assert(r->active&&!r->stationLink&&!r->stationConfigured&&!r->security->authorized&&!memcmp(r->security->pmk,v_pmk,32));dispose(d);
 }
 {
  Ath9kPCIDevice d;auto *r=live(d);assert(call(d,Ath9kScan)==0);
  for(unsigned i=0;i<400&&(!r->active||!d._control->scan||d._control->channel==13);++i)step(d);
  assert(d._control->scan&&r->active&&d._control->channel!=13);
  Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);
  assert(d._control->phase==Ath9kSleeping&&!d._control->scan&&d._control->wakeReconnect&&!r->active);
  d.setPowerState(0,&d);Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemHasPoweredOn,nullptr,nullptr,0);
  assert(!r->active);d.setPowerState(1,&d);
  for(unsigned i=0;i<400&&(!r->active||d._control->waiting||d._control->pending);++i)step(d);
  assert(r->active&&d._control->channel==13&&!d._control->scan&&!r->security->authorized&&!r->stationConfigured);dispose(d);
 }
 {
  Ath9kPCIDevice d;auto *r=live(d);
  Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);d.setPowerState(0,&d);
  ioObserver=[](){assert(false&&"control touched MMIO in D3");};
  assert(call(d,Ath9kForget)==0&&!d._control->profileValid&&!d._control->wakeReconnect);
  for(auto b:r->security->pmk)assert(!b);
  assert(call(d,Ath9kGetStatus)==0&&!reply->pmOn&&!reply->linkUp);ioObserver=nullptr;
  d.setPowerState(1,&d);Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemHasPoweredOn,nullptr,nullptr,0);
  assert(!r->active&&!d._control->pending&&d._control->phase==Ath9kIdle);dispose(d);
 }
 {
  // Idle sleep before the first app operation invalidates the boot PLL.
  Ath9kPCIDevice d;setup(d);auto *r=d._passiveRX;
  Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);d.setPowerState(0,&d);
  mmio[Ath9k::AR9002Reset::kRTCPLLControl/4]=0;
  d.setPowerState(1,&d);Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemHasPoweredOn,nullptr,nullptr,0);
  assert(call(d,Ath9kScan)==0);for(unsigned i=0;i<400&&!r->active;++i)step(d);
  assert(r->active&&d._resetGeneration==2&&mmio[Ath9k::AR9002Reset::kRTCPLLControl/4]==Ath9k::AR9002Reset::kPll2G20);
  assert(call(d,Ath9kDisconnect)==0);step(d);dispose(d);
 }
 puts("Control adapter: CTL prefix rejection at channel12 skips unpreparable channels and permits channel1; CPU-only coverage, rejected requests, late pure-plan failure with fresh idle proof and 5 unsafe proofs; physical channel-6 stop regression, 13 known-quirk transitions without mapping reuse before proof, cancel/forget/disconnect idle, restored WPA profile with new IQ/handshake, 10 unsafe stops quarantined, first-error/IQ status and queued-INI cancellation, 13-channel passive scan/reset, no TX while scanning, WPA2 PMK in volatile memory, IQ/authorization gates, cancel/disconnect, CSA quiet/invalid targets, same-SSID controlled roam, scan interrupted by sleep, local/foreground/task authorization and exact ABI bounds passed");
}
