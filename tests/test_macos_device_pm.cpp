#include "StationAdapterFixture.hpp"
static void finish(Ath9kPCIDevice &d){d._systemSleeping=false;d._devicePowerOn=true;d._passivePowerBlocked=false;
 d.stopPassiveRX("pm-test-end");d.stopDevicePower();d.releasePassiveRX();}
int main(){
 for(bool rootFirst:{false,true}){
  Ath9kPCIDevice d;auto *r=ready(d);assert(d.initializeDevicePower());
  d.setProperty("Ath9kExperimentalAR9287PHYAfterINI",true);d.setProperty("Ath9kExperimentalAR9287CalibrateAfterINI",true);
  emulateAGC=true;mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;
  unsigned long off=0,on=1;
  if(rootFirst)Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);
  assert(d.setPowerState(off,&d)==0);
  if(!rootFirst)Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);
  assert(!r->active&&!r->lease&&r->engine.stopped&&!r->retainedForSafety&&d._operationalRecoverable);
  assert(!d._devicePowerOn&&d._systemSleeping&&!(pciCommand&4)&&!frees&&!unmaps);
  uint32_t value=0;assert(!Ath9kPCIDevice::passiveRead32(&d,0x4020,&value));
  const unsigned generation=d._resetGeneration;
  if(rootFirst){Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemHasPoweredOn,nullptr,nullptr,0);
   assert(d._resetGeneration==generation);assert(d.setPowerState(on,&d)==0);}
  else{assert(d.setPowerState(on,&d)==0);assert(d._resetGeneration==generation);
   Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemHasPoweredOn,nullptr,nullptr,0);}
  if(d._resetGeneration!=generation+1||!d._integratedAsyncPending)fprintf(stderr,"PM rootfirst=%d gen=%u uncertain=%d recoverable=%d report=%s PCI=%x state=%s status=%s\n",rootFirst,d._resetGeneration,d._recoveryUncertain,d._operationalRecoverable,I::resultName(d._iqIntegratedReport.result),pciCommand,strings[static_cast<const OSString *>(properties["Ath9kRecoveryState"])].c_str(),strings[static_cast<const OSString *>(properties["Ath9kIntegratedINIStatus"])].c_str());
  assert(d._resetGeneration==generation+1&&d._integratedAsyncPending&&!d._iqIntegratedReport.iqValid);
  assert(d.setPowerState(on,&d)==0&&d._resetGeneration==generation+1&&d._devicePowerTransitions==2);
  for(unsigned i=0;i<400&&!r->active;++i){nowMs+=20;d.continueIntegratedIQ();}
  assert(r->active&&!r->stationLink&&!r->stationConfigured&&allocations==2&&mappings==2);
  assert(mmio[0x4004/4]==0x004a05cb&&(mmio[0x4014/4]&0x80000U));finish(d);
 }
 {
  Ath9kPCIDevice d;auto *r=ready(d);assert(d.initializeDevicePower());
  r->txInFlight=true;r->txBatchCount=1;r->txBatchDone=0;mmio[0x0840/4]=1;mmio[0x0a00/4]=1;
  stuckTX=true;resetClearsDMA=false;const auto generation=d._resetGeneration;
  d.setPowerState(0,&d);assert(r->retainedForSafety&&!d._operationalRecoverable&&!r->active&&!frees&&!unmaps);
  d.setPowerState(1,&d);assert(d._resetGeneration==generation&&!r->active&&!frees&&!unmaps);
  // Fixture-only physical power cycle, never a permission in the driver.
  stuckTX=false;pciCommand=2;mmio[0x0840/4]=mmio[0x0a00/4]=0;
  r->retainedForSafety=false;d._recoveryUncertain=false;d._passivePowerBlocked=false;finish(d);
 }
 puts("Device PM: root/PCI notification orders, no MMIO in D3, single fresh reset/INI/IQ generation and retained DMA mappings passed");
}
