#include "StationAdapterFixture.hpp"
#include <memory>
[[maybe_unused]] static Ath9kControlRequest request(){Ath9kControlRequest q={};q.version=1;q.size=sizeof(q);return q;}
[[maybe_unused]] static Ath9kControlReply *reply=nullptr;
[[maybe_unused]] static IOReturn call(Ath9kPCIDevice &d,unsigned s,Ath9kControlRequest q=request()){return d.controlRequest(s,q,*reply);}
[[maybe_unused]] static void setup(Ath9kPCIDevice &d){prepare(d);memcpy(d._macAddress,v_sta,6);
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
[[maybe_unused]] static void step(Ath9kPCIDevice &d){nowMs+=20;if(d._integratedAsyncPending||d._resetReinitPending||d.passiveRXActive())d.continueIntegratedIQ();d.controlTick();}
[[maybe_unused]] static void dispose(Ath9kPCIDevice &d){d.stopControl();d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);d.releasePassiveRX();d.releaseControl();d.stopDevicePower();assert(!dmaBytes&&!txTestBytes);}
[[maybe_unused]] static Ath9kControlRequest profile(){auto q=request();q.flags=3;q.channel=13;q.security=Ath9kWPA2PSK;q.powerLimitTwiceDb=20;
 q.country[0]='B';q.country[1]='R';q.ssidLength=3;memcpy(q.ssid,"AP1",3);memcpy(q.bssid,v_ap,6);memcpy(q.pmk,v_pmk,32);return q;}
[[maybe_unused]] static R *live(Ath9kPCIDevice &d){setup(d);assert(call(d,Ath9kConnect,profile())==0);
 for(unsigned i=0;i<400&&!d._passiveRX->active;++i)step(d);
 auto *r=d._passiveRX;assert(r->active);
 d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;r->iqStarted=true;r->nextIQMs=nowMs+1200000;
 assert(d.configureStationTX());r->station.phase=W::Phase::Associated;r->station.aid=3;r->station.lastBeacon=nowMs;
 r->security->authorized=true;d.stationLinkUpdate();step(d);assert(r->stationLink&&d._control->phase==Ath9kConnected);return r;
}
[[maybe_unused]] static size_t advertisement(uint8_t *p,unsigned ch,const uint8_t *bssid,unsigned next=0){
 memset(p,0,128);p[0]=0x80;p[34]=0x11;p[32]=100;memcpy(p+10,bssid,6);memcpy(p+16,bssid,6);
 const uint8_t ie[]={0,3,'A','P','1',3,1,uint8_t(ch),48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
 memcpy(p+36,ie,sizeof(ie));size_t n=36+sizeof(ie);
 if(next){p[n++]=37;p[n++]=3;p[n++]=1;p[n++]=uint8_t(next);p[n++]=0;}return n;
}
[[maybe_unused]] static void forceStopQuirk(){stuckDMA=true;mmio[0x00fc/4]=0x281c0;mmio[0x806c/4]=0x2880;}
[[maybe_unused]] static R *observedResetOwner=nullptr;
static std::vector<uint8_t> preResetRX,preResetTX;
static unsigned preResetSync=0;
[[maybe_unused]] static void noReuseBeforeResetProof(){
 if(!observedResetOwner->dmaResetProofVerified){
  assert(syncOut==preResetSync&&!memcmp(dmaBytes,preResetRX.data(),preResetRX.size()));
  assert(!memcmp(txTestBytes,preResetTX.data(),preResetTX.size()));
 }
}
[[maybe_unused]] static void disposeQuarantined(Ath9kPCIDevice &d,R *r){
 d.stopControl();d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);
 d.releasePassiveRX();assert(!d._passiveRX&&dmaBytes&&txTestBytes&&!frees&&!unmaps);
 // Test-only physical power removal. Production retains both mappings.
 stuckDMA=stuckTX=stuckBME=false;pciCommand=2;mmio[0x0008/4]=mmio[0x0840/4]=0;
 r->txCommand->release();r->txMemory->release();r->command->release();r->mapper->release();r->memory->release();delete r;
 d.releaseControl();d.stopDevicePower();assert(!dmaBytes&&!txTestBytes);
}
int main(){std::unique_ptr<Ath9kControlReply> buffer(new Ath9kControlReply);reply=buffer.get();
 for(bool rootFirst:{false,true}){
  Ath9kPCIDevice d;auto *r=live(d);forceStopQuirk();
  observedResetOwner=r;preResetRX.assign(dmaBytes,dmaBytes+R::totalBytes);
  preResetTX.assign(txTestBytes,txTestBytes+R::txMemoryBytes);preResetSync=syncOut;
  ioObserver=noReuseBeforeResetProof;
  if(rootFirst)Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);
  d.setPowerState(0,&d);
  if(!rootFirst)Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);
  ioObserver=nullptr;
  assert(r->powerDMAResetAttempts==1&&r->powerDMAResetProofs==1&&!r->powerDMAResetFailures);
  assert(!r->retainedForSafety&&!d._recoveryUncertain&&!r->active&&!r->lease);
  assert(!d._resetReinitPending&&!r->dmaResetRestartPending&&!frees&&!unmaps&&!timerDeadlines.count(d._iqTimer));
  const auto gen=d._resetGeneration;uint32_t unused=0;
  assert(!Ath9kPCIDevice::passiveRead32(&d,0x4020,&unused));
  if(rootFirst){Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemHasPoweredOn,nullptr,nullptr,0);d.setPowerState(1,&d);}
  else{d.setPowerState(1,&d);Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemHasPoweredOn,nullptr,nullptr,0);}
  for(unsigned i=0;i<400&&!r->active;++i)step(d);
  assert(r->active&&!r->stationLink&&!r->security->authorized&&!d._recoveryUncertain);
  assert(d._resetGeneration==gen+1&&!d._iqIntegratedReport.iqValid&&allocations==2&&mappings==2);
  dispose(d);
 }
 for(unsigned fault=0;fault<4;++fault){
  Ath9kPCIDevice d;auto *r=live(d);forceStopQuirk();
  if(fault==0)resetClearsDMA=false;
  if(fault==1)mmio[0x00fc/4]=0x281d0;
  if(fault==2)stuckBME=true;
  if(fault==3){stuckTX=true;mmio[0x0840/4]=1;mmio[0x0a00/4]=1;r->txInFlight=true;r->txBatchCount=1;r->txBatchDone=0;}
  d.setPowerState(0,&d);assert(r->retainedForSafety&&!r->active&&!frees&&!unmaps);
  d.setPowerState(1,&d);step(d);assert(!r->active&&!frees&&!unmaps);
  disposeQuarantined(d,r);
 }
 for(unsigned selector:{Ath9kForget,Ath9kDisconnect}){
  Ath9kPCIDevice d;auto *r=live(d);forceStopQuirk();resetClearsDMA=false;
  d.stopPassiveRX("audit-force-unverified-stop");
  assert(d._recoveryUncertain&&r->retainedForSafety&&r->security);
  assert(call(d,selector)==0);
  // Assert CPU-only revocation immediately, before the quarantined tick.
  for(auto byte:r->security->pmk)assert(!byte);
  assert(!r->security->begun&&!r->security->authorized&&!r->security->waitingM4ACK);
  step(d);assert(!d._control->profileValid&&!r->active&&r->retainedForSafety&&!frees&&!unmaps);
  disposeQuarantined(d,r);
 }
 {
  Ath9kPCIDevice d;setup(d);IOUserClient *client=nullptr;
  assert(d.newUserClient(testTask,nullptr,ATH9K_CONTROL_TYPE,nullptr,&client)==0);
  d._serviceStopping=true;d.stopControl();
  Ath9kControlRequest q=request();IOExternalMethodArguments a;a.structureInput=&q;a.structureInputSize=sizeof(q);
  a.structureOutput=reply;a.structureOutputSize=sizeof(*reply);
  for(bool released:{false,true}){
   if(released)d.releaseControl();
   memset(reply,0xa5,sizeof(*reply));
   assert(client->externalMethod(Ath9kGetStatus,&a)==kIOReturnNotAttached);
   const auto *bytes=reinterpret_cast<const uint8_t *>(reply);
   for(size_t i=0;i<sizeof(*reply);++i)assert(!bytes[i]);
  }
  client->free();d._serviceStopping=false;dispose(d);
 }
 puts("Lifecycle regressions: both PM orders recover exact RX quirk without DMA reuse before proof; unsafe stops retain mappings; Forget/Disconnect revoke PMK immediately; old clients return terminal zeroed replies");
}
