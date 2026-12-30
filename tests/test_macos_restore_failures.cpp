#include "MacOSRXFixture.hpp"
#include "../Ath9kMac/macOS/Ath9kPCIPower.cpp"
static std::vector<uint32_t> restores;
static unsigned failWrite=0,failRead=0,readCount=0;
static bool restoreRead(void *,uint32_t offset,uint32_t *value){
 ++readCount;if(readCount==failRead)return false;*value=mmio[offset/4];return true;
}
static bool restoreWrite(void *,uint32_t offset,uint32_t value){
 restores.push_back(offset);if(restores.size()==failWrite)return false;mmio[offset/4]=value;
 if(offset==Ath9k::AR9002Reset::kRTCReset&&value==0)mmio[Ath9k::AR9002Reset::kRTCStatus/4]=Ath9k::AR9002Reset::kRTCStatusShutdown;
 return true;
}
#define RESTORE_READ(name) bool Ath9kPCIDevice::name(void *o,uint32_t r,uint32_t *v){return restoreRead(o,r,v);}
#define RESTORE_WRITE(name) bool Ath9kPCIDevice::name(void *o,uint32_t r,uint32_t v){return restoreWrite(o,r,v);}
RESTORE_READ(fullRead32) RESTORE_READ(chainRead32) RESTORE_READ(iniModeRead32) RESTORE_READ(addacRead32) RESTORE_READ(phyRead32) RESTORE_READ(powerRead32)
RESTORE_WRITE(fullWrite32) RESTORE_WRITE(fullRestore32) RESTORE_WRITE(chainRestore32) RESTORE_WRITE(iniModeRestore32) RESTORE_WRITE(addacRestore32) RESTORE_WRITE(phyRestore32) RESTORE_WRITE(pllRestore32) RESTORE_WRITE(powerWrite32)
bool Ath9kPCIDevice::fullArm(void *,size_t){return true;}
static void arm(Ath9kPCIDevice &d){
 prepare(d);d._chainRestoreArmed=d._iniModeRestoreArmed=d._addacRestoreArmed=d._phyRestoreArmed=d._pllRestoreArmed=true;
 d._powerOnTouched=true;d._iniModeRestoreCount=Ath9k::AR9287INIModeWrite::kSampleCount;
 restores.clear();failWrite=failRead=readCount=0;
}
int main(){
 Ath9kPCIDevice good;arm(good);good.releasePowerOn();
 assert(!good._recoveryUncertain&&!good._powerMap&&good.getProperty("Ath9kDiagnosticRestoreVerified")==kOSBooleanTrue);
 const unsigned writes=unsigned(restores.size()),reads=readCount;assert(writes>10&&reads>10);
 // Inject every write/read failure in every restore group. Once the proof
 // fails no later group, PLL or RTC sequence may run.
 for(unsigned i=1;i<=writes;++i){
  Ath9kPCIDevice d;arm(d);failWrite=i;d.releasePowerOn();
  assert(d._recoveryUncertain&&!d._powerMap&&!d._powerOnTouched);
  assert(d.getProperty("Ath9kDiagnosticRestoreFailedStage"));
  // Shutdown itself intentionally attempts its three isolation writes.
  assert(restores.size()<=i+2);
  const auto count=restores.size();d.releasePowerOn();assert(restores.size()==count);
 }
 for(unsigned i=1;i<=reads;++i){
  Ath9kPCIDevice d;arm(d);failRead=i;d.releasePowerOn();
  assert(d._recoveryUncertain&&!d._powerMap&&d.getProperty("Ath9kDiagnosticRestoreVerified")==kOSBooleanFalse);
 }
 Ath9kPCIDevice unavailable;arm(unavailable);pciCommand=0;unavailable.releasePowerOn();
 assert(unavailable._recoveryUncertain&&restores.empty()&&!unavailable._powerMap);
 std::printf("Actual restore owner: %u write + %u read failure points, all five diagnostic groups, RTC shutdown, missing PCI decode and no-retry quarantine passed\n",writes,reads);
}
