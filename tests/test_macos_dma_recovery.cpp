#include "MacOSRXFixture.hpp"
static const uint8_t address[]={2,1,2,3,4,5};
static R *station(Ath9kPCIDevice &d){
 prepare(d);memcpy(d._macAddress,address,6);
 d.setProperty("Ath9kExperimentalAR9287Station",true);
 d.setProperty("Ath9kStationSSID","AP1");d.setProperty("Ath9kStationBSSID","02:09:08:07:06:05");
 d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
 d.setProperty("Ath9kExperimentalAR9287PHYAfterINI",true);
 d.setProperty("Ath9kExperimentalAR9287CalibrateAfterINI",true);
 assert(d.networkEnable(true)&&d.preparePassiveRX()&&d.startPassiveRX());
 auto *r=d._passiveRX;d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
 r->iqStarted=true;r->nextIQMs=nowMs+1200000;emulateNF=true;
 assert(d.recyclePassiveRX(false)&&r->stationConfigured);
 r->station.phase=W::Phase::Associated;r->station.aid=4;d.stationLinkUpdate();
 mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;emulateAGC=true;
 return r;
}
static void freeQuarantined(Ath9kPCIDevice &d,R *held){
 d.releasePassiveRX();assert(!d._passiveRX&&dmaBytes&&txTestBytes&&!frees&&!unmaps);
 // Fixture-only physical power-cycle simulation, not a driver recovery path.
 stuckTX=stuckDMA=stuckBME=false;pciCommand=2;mmio[0x0840/4]=mmio[0x0008/4]=0;
 held->txCommand->release();held->txMemory->release();held->command->release();
 held->mapper->release();held->memory->release();delete held;
}
int main(){
 {
  Ath9kPCIDevice d;auto *r=station(d);const auto banks=r->bankRecycles;
  // Longcal now changes only AGC/CCA: it does not stop DMA, abort an in-flight
  // frame, touch RX descriptor memory or drop the association.
  r->txInFlight=true;r->txBatchCount=1;r->txBatchDone=0;mmio[0x0840/4]=1;const auto out=syncOut;
  for(unsigned n=0;n<3;++n){nowMs+=30000;r->nextNFMs=nowMs;
   assert(d.maintainPassiveRX(nowMs,true)&&r->active&&r->stationLink&&r->txInFlight);
   assert(r->bankRecycles==banks&&syncOut==out&&(pciCommand&6U)==6U);
  }
  assert(r->liveNFRefreshes==3&&r->nfRefreshes==3);
  r->txInFlight=false;mmio[0x0840/4]=0;
  // Exact physical signature from the 0.0.50 report, followed by a proven
  // reset and a fresh full INI/RF/NF generation on the SAME two mappings.
  stuckDMA=true;mmio[0x00fc/4]=0x281c0;
  assert(!d.recyclePassiveRX(false));
  assert(r->dmaResetAttempts==1&&r->dmaResetQuiescences==1&&r->dmaResetProofVerified);
  assert(r->dmaResetLastCommand==36&&r->dmaResetLastDMA==0x281c0);
  assert(!r->dmaResetProofCommand&&!r->dmaResetProofDMA);
  assert(d._resetGeneration==1&&d._resetReinitPending&&!d._recoveryUncertain&&!r->retainedForSafety&&!r->stationLink);
  nowMs+=20;d.continueIntegratedIQ();
  assert(!d._iqIntegratedReport.iqValid&&d._iqIntegratedReport.asyncIQ.nfHistory.resetGeneration==2);
  for(unsigned i=0;i<500&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
  assert(r->active&&r->dmaResetRestarts==1&&allocations==2&&mappings==2&&!frees&&!unmaps);
  assert(d._resetGeneration==2&&enabledSources[r->interrupt]);
  assert(!d._resumeResetAuthorized&&!d._dmaResetAuthorized);
  d.stopPassiveRX("recovery-test-complete");assert(!r->retainedForSafety);d.releasePassiveRX();
  assert(!dmaBytes&&!txTestBytes);
 }
 {
  Ath9kPCIDevice d;auto *r=station(d);stuckDMA=true;mmio[0x00fc/4]=0x281c0;
  assert(!d.recyclePassiveRX(false)&&d._resetReinitPending);
  // A system sleep between proof and deferred INI must cancel the queued
  // continuation. Wake uses the normal full-reset path with fresh state.
  Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);
  assert(!d._resetReinitPending&&d._passivePowerBlocked&&d._operationalRecoverable);
  Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemHasPoweredOn,nullptr,nullptr,0);
  for(unsigned i=0;i<500&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
  assert(r->active&&!r->retainedForSafety&&!d._recoveryUncertain&&d._resetGeneration==2);
  d.stopPassiveRX("sleep-during-recovery-test");d.releasePassiveRX();assert(!dmaBytes&&!txTestBytes);
 }
 for(unsigned mode=0;mode<8;++mode){
  Ath9kPCIDevice d;auto *r=station(d);stuckDMA=true;mmio[0x00fc/4]=0x281c0;
  if(mode==0)resetClearsDMA=false; // post-reset RXE/DMADBG proof fails
  if(mode==1)mmio[0x00fc/4]=0xffffffff; // access poison is never a reset exception
  if(mode==2)stuckBME=true;
  if(mode==3){stuckTX=true;mmio[0x0840/4]=1;r->txInFlight=true;r->txBatchCount=1;r->txBatchDone=0;}
  if(mode==4){r->dmaResetBurst=3;r->dmaResetWindowMs=nowMs;}
  if(mode==5)mmio[0x4020/4]=0xdeadbeef; // reset identity verification fails
  if(mode==6)failTimer=true; // proved idle, but deferred INI cannot be scheduled
  if(mode==7)mmio[0x00fc/4]=0x281b0; // a different DMA failure is not eligible
  assert(!d.recyclePassiveRX(false));
  assert(r->retainedForSafety&&d._recoveryUncertain&&!r->active&&!r->dmaResetRestarts);
  if(mode==0||mode==5)assert(r->dmaResetAttempts==1&&!r->dmaResetProofVerified);
  else if(mode==6)assert(r->dmaResetAttempts==1&&r->dmaResetProofVerified);
  else assert(!r->dmaResetAttempts);
  assert(!d._resumeResetAuthorized&&!d._dmaResetAuthorized);
  freeQuarantined(d,r);
 }
 std::puts("Actual DMA recovery: live NF with in-flight TX, exact 0x1c0, verified reset/deferred INI/new generation/restart, sleep during recovery, 8 unsafe cases retain BOTH mappings passed");
}
