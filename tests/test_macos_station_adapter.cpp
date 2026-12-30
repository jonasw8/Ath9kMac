#include "MacOSRXFixture.hpp"
static bool linked=false;
static size_t received=0;
static void linkSink(void *,bool up){linked=up;}
static void rxSink(void *,const uint8_t *,size_t n){received+=n;}
static void doneTX(Ath9kPCIDevice &d,bool ack=true){
 auto *desc=reinterpret_cast<T::Descriptor *>(txTestBytes);desc->status[9]=1;desc->status[1]=ack?1:2;
 mmio[0x0840/4]=0;nowMs+=20;d.servicePassiveRX(false);
}
int main(){
 Ath9kPCIDevice d;prepare(d);
 const uint8_t mac[]={2,1,2,3,4,5};memcpy(d._macAddress,mac,6);
 d.setProperty("Ath9kExperimentalAR9287Station",true);
 d.setProperty("Ath9kStationSSID","AP1");d.setProperty("Ath9kStationBSSID","02:09:08:07:06:05");
 d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
 d.setProperty("Ath9kAR9287DiagnosticChannel",UInt64(1),32);
 const Ath9kNetworkSink sink{nullptr,rxSink,linkSink,nullptr};d.networkSink(sink);
 assert(d.networkEnable(true)&&d.preparePassiveRX()&&d._passiveRX->txMapped);
 auto *r=d._passiveRX;assert(d.startPassiveRX()&&!r->stationConfigured);
 d._iqIntegratedReport.asyncIQ.report.nfFiltered[0]=-113;d._iqIntegratedReport.asyncIQ.report.nfFiltered[1]=-112;
 assert(!d.configureStationTX());
 // No TX before the two-chain IQ validity proof.
 d.servicePassiveRX(false);assert(r->txSubmitted==0);
 d._iqIntegratedReport.asyncIQ.report.iqValid=d._iqIntegratedReport.iqValid=true;
 r->iqStarted=true;r->nextIQMs=nowMs+1200000;emulateNF=true;
 assert(d.recyclePassiveRX(false)&&r->stationConfigured&&r->engine.station);
 assert(mmio[0x803c/4]==0x17&&(mmio[0x8048/4]&E::kNoACKCTS)==0);
 assert((mmio[E::kIMR/4]&E::kTXInterrupts)==E::kTXInterrupts);
 uint8_t beacon[64]={0x80};memcpy(beacon+10,r->station.config.bssid,6);memcpy(beacon+16,r->station.config.bssid,6);beacon[34]=1;
 const uint8_t ie[]={0,3,'A','P','1',1,4,0x82,0x84,0x8b,0x96,3,1,1};memcpy(beacon+36,ie,sizeof(ie));
 assert(r->station.beacon(beacon,36+sizeof(ie),nowMs));
 assert(d.serviceStationTX(nowMs)&&r->txInFlight&&r->txSubmitted==1);
 assert(mmio[0x1070/4]==20U*44U&&(mmio[0x1040/4]&0x3ffU)==31);
 assert(txTestBytes[2048]==0xb0&&mmio[0x0800/4]==r->txDescriptorDMA);
 doneTX(d);assert(r->txACKed==1);
 uint8_t response[30]={0xb0};memcpy(response+4,mac,6);memcpy(response+10,r->station.config.bssid,6);
 memcpy(response+16,r->station.config.bssid,6);response[26]=2;
 assert(r->station.managementFrame(response,30,nowMs));assert(d.serviceStationTX(nowMs));
 doneTX(d);response[0]=0x10;response[26]=0;response[28]=7;response[29]=0xc0;
 assert(r->station.managementFrame(response,30,nowMs));d.stationLinkUpdate();assert(linked&&r->stationLink);
 uint8_t ether[64]={};memcpy(ether,mac,6);memcpy(ether+6,mac,6);ether[12]=8;
 assert(d.networkOutput(ether,sizeof(ether)));assert(d.serviceStationTX(nowMs)&&r->txInFlight);
 // NF pause coordinates both engines before global BME-off; queued packets
 // survive, an aborted in-flight packet is counted, no mapped memory freed.
 const auto lost=r->txFailed;assert(d.recyclePassiveRX(true));assert(r->txFailed==lost+1&&!r->txInFlight);
 assert(r->active&&r->engine.station&&(pciCommand&6U)==6U&&r->txStopVerified);
 assert(d.networkEnable(false)&&!linked&&r->station.phase==W::Phase::Disabled);
 assert((mmio[0x8048/4]&E::kNoACKCTS)==E::kNoACKCTS);
 assert(d.networkEnable(true)&&r->station.phase==W::Phase::Searching);
 assert(!(mmio[0x8048/4]&E::kNoACKCTS));
 // Suspend has a verified stop; wake performs power/warm reset/full INI
 // under a distinct lease, invalidating the prior IQ/NF generation.
 Ath9kPCIDevice::passivePowerNotice(&d,nullptr,kIOMessageSystemWillSleep,nullptr,nullptr,0);
 assert(!r->retainedForSafety&&d._operationalRecoverable&&!d._recoveryUncertain&&d._passivePowerBlocked);
 emulateAGC=true;mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;
 d.setProperty("Ath9kExperimentalAR9287PHYAfterINI",true);d.setProperty("Ath9kExperimentalAR9287CalibrateAfterINI",true);
 assert(Ath9kPCIDevice::resumePowerAction(&d,nullptr,nullptr,nullptr,nullptr)==kIOReturnSuccess);assert(d._resetGeneration==2&&!d._passivePowerBlocked);
 assert(d._iqIntegratedReport.asyncIQ.nfHistory.resetGeneration==2&&!d._iqIntegratedReport.iqValid);
 d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);
 assert(!r->retainedForSafety);d.releasePassiveRX();
 assert(!dmaBytes&&!txTestBytes&&allocations==2&&mappings==2);
 // An unverified TX stop retains BOTH DMA mappings, even if RX stop
 // and physical BME-off succeed. Only the fixture's simulated power cycle
 // below permits manually releasing these otherwise quarantined resources.
 Ath9kPCIDevice unsafe;prepare(unsafe);memcpy(unsafe._macAddress,mac,6);
 unsafe.setProperty("Ath9kExperimentalAR9287Station",true);unsafe.setProperty("Ath9kStationSSID","AP1");
 unsafe.setProperty("Ath9kStationBSSID","02:09:08:07:06:05");
 unsafe.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
 assert(unsafe.preparePassiveRX()&&unsafe.startPassiveRX());auto *held=unsafe._passiveRX;
 held->txInFlight=true;held->txBatchCount=1;held->txBatchDone=0;mmio[0x0840/4]=1;stuckTX=true;
 unsafe.stopPassiveRX("injected-tx-stop-failure");
 assert(held->retainedForSafety&&!held->txStopVerified&&unsafe._iqIntegratedReport.cleanupFailed);
 assert(unsafe._iqIntegratedReport.cleanupFailedOffset==0x0880);
 unsafe.releasePassiveRX();assert(!unsafe._passiveRX&&!frees&&!unmaps&&dmaBytes&&txTestBytes);
 stuckTX=false;mmio[0x0840/4]=0;pciCommand=2; // simulated physical power cycle
 held->txCommand->release();held->txMemory->release();held->command->release();held->mapper->release();held->memory->release();delete held;
 std::puts("Actual macOS station adapter: dual DMA mapping, IQ/power TX gates, auth/assoc, link, Ethernet queue, coordinated NF pause, down/up and cleanup passed");
}
