#include "StationAdapterFixture.hpp"
static R *observed=nullptr;
static std::vector<uint8_t> originalRX,originalTX;
static unsigned originalSync=0;
static void immutableUntilProof(){
 if(observed&&!observed->dmaResetProofVerified){
  assert(syncOut==originalSync);
  assert(!memcmp(dmaBytes,originalRX.data(),originalRX.size()));
  assert(!memcmp(txTestBytes,originalTX.data(),originalTX.size()));
 }
}
static R *setup(Ath9kPCIDevice &d,bool rxStuck){
 auto *r=ready(d,true);assert(d.initializeControl());d._control->owned=true;
 r->security->authorized=true;r->stationLink=true;
 r->txInFlight=true;r->txBatchCount=1;r->txBatchDone=0;r->txStopVerified=false;
 mmio[0x0840/4]=0;mmio[0x0a00/4]=1;mmio[0x0880/4]=0;
 mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;
 if(rxStuck){stuckDMA=true;mmio[0x00fc/4]=0x281c0;mmio[0x806c/4]=0x2880;}
 observed=r;r->dmaResetProofVerified=false;originalSync=syncOut;
 originalRX.assign(dmaBytes,dmaBytes+R::totalBytes);originalTX.assign(txTestBytes,txTestBytes+R::txMemoryBytes);
 return r;
}
static void dispose(Ath9kPCIDevice &d,R *r){
 ioObserver=nullptr;observed=nullptr;d.stopControl();
 d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);
 const bool retained=r->retainedForSafety;d.releasePassiveRX();
 if(retained){
  assert(!frees&&!unmaps&&dmaBytes&&txTestBytes);
  // Fixture-only power removal; never used by the driver.
  stuckDMA=stuckTX=stuckBME=false;pciCommand=2;mmio[0x0840/4]=mmio[0x0008/4]=0;
  r->txCommand->release();r->txMemory->release();r->command->release();r->mapper->release();r->memory->release();delete r;
 }
 d.releaseControl();assert(!dmaBytes&&!txTestBytes);
}
int main(){
 for(bool both:{false,true})for(bool idle:{false,true}){
  Ath9kPCIDevice d;auto *r=setup(d,both);const auto generation=d._resetGeneration;
  // Planned stops do not consume the runtime-fault budget.
  r->dmaResetBurst=3;r->dmaResetWindowMs=nowMs;ioObserver=immutableUntilProof;
  d.stopPassiveRX("controlled-tx-pending",idle?Ath9kPCIDevice::PassiveStopMode::ControlIdle:Ath9kPCIDevice::PassiveStopMode::ControlRetune);
  ioObserver=nullptr;
  if(!r->dmaResetProofVerified){fprintf(stderr,"REPRO: controlled pending=1 rxStuck=%d idle=%d retained=%d attempts=%llu operation=%s\n",both,idle,r->retainedForSafety,(unsigned long long)r->dmaResetAttempts,r->engine.failedOperation);return 1;}
  assert(r->controlDMAResetAttempts==1&&r->controlDMAResetProofs==1&&!r->controlDMAResetFailures);
  assert(!r->retainedForSafety&&!d._recoveryUncertain&&!r->lease&&!r->active&&r->txStopVerified);
  assert(!r->dmaResetProofTXEnabled&&!r->dmaResetProofTXPending&&r->engine.stopped&&r->engine.pcuIdle&&r->engine.interruptsOff&&(pciCommand&6U)==2U);
  assert(!frees&&!unmaps&&allocations==2&&mappings==2&&r->dmaResetBurst==3&&d._resetGeneration==generation);
  assert(d._resetReinitPending==!idle);
  if(idle)assert(!timerDeadlines.count(d._iqTimer));
  dispose(d,r);
 }
 for(unsigned fault=0;fault<10;++fault){
  Ath9kPCIDevice d;auto *r=setup(d,true);const auto writes=syncOut;
  if(fault==0)mmio[0x0a00/4]=2;
  if(fault==1){stuckTX=true;mmio[0x0840/4]=1;}
  if(fault==2)mmio[0x00fc/4]=0x281b0;
  if(fault==3)stuckBME=true;
  if(fault==4)mmio[0x806c/4]=0x102880;
  if(fault==5)resetClearsDMA=false;
  if(fault==6)mmio[0x8120/4]=0xffffffff;
  if(fault==7)r->stationConfigured=false;
  if(fault==8)d._control->owned=false;
  if(fault==9)failTimer=true;
  d.stopPassiveRX("faulted-controlled-stop",Ath9kPCIDevice::PassiveStopMode::ControlRetune);
  assert(r->retainedForSafety&&!r->active&&!r->dmaResetRestarts&&syncOut==writes&&!frees&&!unmaps);
  if(fault!=5&&fault!=9)assert(!r->dmaResetAttempts);
  else assert(r->dmaResetAttempts==1);
  if(fault==5)assert(!r->dmaResetProofVerified);
  if(fault==9)assert(r->dmaResetProofVerified&&!d._resetReinitPending);
  dispose(d,r);
 }
 // Provider teardown and power suspend do not gain a TX-reset exception.
 for(bool power:{false,true}){Ath9kPCIDevice d;auto *r=setup(d,true);
  d.stopPassiveRX("strict-stop",power?Ath9kPCIDevice::PassiveStopMode::PowerSuspend:Ath9kPCIDevice::PassiveStopMode::Quarantine);
  assert(r->retainedForSafety&&!r->dmaResetAttempts&&!r->dmaResetProofVerified);dispose(d,r);}
 puts("Controlled TX recovery: exact Q0 pending=1 and joint RX 0x1c0, idle/retune proof, immutable mappings and 12 rejected/strict cases passed");
}
