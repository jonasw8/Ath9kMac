#define ATH9K_TEST_STARTUP 1
static unsigned startupFault=0,registered=0,closed=0;
static unsigned startupDevice=0x002e,probeMappings=0;
#include "MacOSRXFixture.hpp"
#include "../Ath9kMac/macOS/Ath9kPCIDevice.cpp"
#include "../Ath9kMac/macOS/Ath9kPCIProbe.cpp"
#include "../Ath9kMac/Hardware/FamilyOps.cpp"
#include "../Ath9kMac/Core/ChipCatalog.cpp"
IOWorkLoop *IOWorkLoop::workLoop(){return startupFault==1?nullptr:new IOWorkLoop;}
bool IOPCIDevice::open(IOService *){return true;}
void IOPCIDevice::close(IOService *){++closed;}
UInt8 IOPCIDevice::configRead8(UInt32){return 2;}
UInt32 IOPCIDevice::configRead32(UInt32 offset){return offset==kIOPCIConfigBaseAddress0?0xf0000000U:0;}
IOMemoryMap *IOPCIDevice::mapDeviceMemoryWithRegister(UInt8 offset,IOOptionBits options){
 static IOMemoryMap mapping;
 assert(offset==kIOPCIConfigBaseAddress0&&options==kIOMapReadOnly&&(pciCommand&6U)==2U);
 ++probeMappings;return &mapping;
}
void IODelay(unsigned){}
void IOService::registerService(){++registered;}
void Ath9kPCIDevice::inspectBAR0(){
 if(startupFault==4)return;
 _powerMap=new IOMemoryMap;_passiveRX=new Ath9kPassiveRXResources;
}
void Ath9kPCIDevice::releasePowerOn(){_powerMap=nullptr;}
bool Ath9kPCIDevice::createNetworkInterface(){return startupFault!=6;}
void Ath9kPCIDevice::releaseNetworkInterface(){}

static void testFamilyPersonalities(){
 IOPCIDevice provider;
 for(const unsigned id:{0x0023,0x0024,0x0027,0x0029,0x002a,0x002b,0x002c,0x002d,0x002e,
                       0x0030,0x0032,0x0033,0x0034,0x0036,0x0037}){
  properties.clear();
  startupDevice=id;
  const auto *chip=Ath9k::findChip(0x168c,id);
  Ath9kPCIDevice station;
  SInt32 score=100;
  station.setProperty("Ath9kMatchFamily","wrong-family");
  assert(!station.probe(&provider,&score));
  station.setProperty("Ath9kMatchFamily",Ath9k::familyName(chip->family));
  station.setProperty("Ath9kEnableReadOnlyProbe",false);
  assert(station.probe(&provider,&score)==&station);
  assert(score==((id==0x002d||id==0x002e)?1000:100));
  station.setProperty("IOUserClientClass","Ath9kUserClient");
  station.setProperty("Ath9kEnableReadOnlyProbe",true);
  station.setProperty("AR9287",OSDictionary::withCapacity(1));
  auto *diagnostic=station.probe(&provider,&score);
  assert(diagnostic&&diagnostic!=&station&&score==2000&&!station.start(&provider));
  assert(!diagnostic->getProperty("IOUserClientClass")&&!diagnostic->getProperty("AR9287"));
  assert(static_cast<OSString *>(diagnostic->getProperty("IOClass"))->isEqualTo("Ath9kPCIProbe"));
  // The provider retains the replacement before releasing the original.
  diagnostic->retain();
  station.free();
  assert(probeReferences.at(diagnostic)==1);
  pciCommand=4;
  assert(diagnostic->start(&provider)&&!probeMappings&&pciCommand==4);
  assert(static_cast<OSNumber *>(diagnostic->getProperty("Ath9kProbePCIDevice"))->unsigned32BitValue()==id);
  diagnostic->release();
  assert(probeReferences.empty());
 }
 properties.clear();
 Ath9kPCIDevice fail;
 fail.setProperty("Ath9kEnableReadOnlyProbe",true);
 SInt32 score=100;
 startupDevice=0xffff;
 assert(!fail.probe(&provider,&score));
 startupDevice=0x0036;
 startupFault=7;
 assert(!fail.probe(&provider,&score)&&!fail.start(&provider));
 fail.free();
 assert(probeReferences.empty());
 startupFault=0;
 properties.clear();
}

static void testAR9002Options(){
 pciCommand=2;
 for(const unsigned id:{0x0029,0x002a,0x002b,0x002c,0x002d,0x002e}){
  properties.clear();
  startupDevice=id;
  Ath9kPCIDevice station;
  IOPCIDevice provider;
  auto *pci=OSDictionary::withCapacity(3);
  auto *pcie=OSDictionary::withCapacity(3);
  pci->setObject("Ath9kAR9287DiagnosticChannel",OSNumber::withNumber(2,8));
  pcie->setObject("Ath9kAR9287DiagnosticChannel",OSNumber::withNumber(11,8));
  pci->setObject("Ath9kStationPSK",OSString::withCString("fixture-pci"));
  pcie->setObject("Ath9kStationPSK",OSString::withCString("fixture-pcie"));
  pci->setObject("IOClass",OSString::withCString("untrusted"));
  station.setProperty("AR9287PCI",pci);
  station.setProperty("AR9287",pcie);
  station.setProperty("Ath9kMatchFamily","AR9002");
  SInt32 score=100;
  assert(station.probe(&provider,&score)==&station);
  if(id==0x002d||id==0x002e){
   assert(station.start(&provider));
   const auto *channel=static_cast<OSNumber *>(station.getProperty("Ath9kAR9287DiagnosticChannel"));
   assert(channel&&channel->unsigned32BitValue()==(id==0x002d?2:11));
   assert(static_cast<OSString *>(station.getProperty("Ath9kStationPSK"))->isEqualTo(
          id==0x002d?"fixture-pci":"fixture-pcie"));
   station.stop(&provider);
  }else{
   assert(selectOptions(station,*Ath9k::findChip(0x168c,id)));
   assert(!station.getProperty("Ath9kStationPSK")&&!station.getProperty("Ath9kAR9287DiagnosticChannel"));
  }
  assert(!station.getProperty("AR9287PCI")&&!station.getProperty("AR9287")&&!station.getProperty("IOClass"));
 }
 properties.clear();
}
int main(){
 for(unsigned fault=0;fault<=6;++fault){
  Ath9kPCIDevice d;IOPCIDevice provider;startupFault=fault;registered=closed=0;
  if(fault==3)failHeapBytes=sizeof(Ath9kControlState);else failHeapBytes=0;
  const bool started=d.start(&provider);
  const auto *startup=OSDynamicCast(OSString,provider.getProperty("Ath9kStartResult"));
  assert(startup&&startup->isEqualTo(fault?"failed":"started"));
  assert(bool(provider.getProperty("Ath9kStartFailure"))==bool(fault));
  if(fault){assert(!started&&!registered&&closed==1&&!d._providerOpened&&!d._pci&&!d._control&&!d._iqTimer);}
  else{assert(started&&registered==1&&d._control&&d._devicePMRegistered);d.stop(&provider);assert(closed==1&&!d._providerOpened&&!d._pci);}
 }
 testFamilyPersonalities();
 testAR9002Options();
 {
  IOPCIDevice provider;Ath9kPCIProbe probe;SInt32 score=0;
  assert(!probe.probe(&provider,&score));probe.setProperty("Ath9kEnableReadOnlyProbe",true);
  assert(probe.probe(&provider,&score)==&probe);
  closed=0;pciCommand=4;
  assert(probe.start(&provider)&&!probeMappings&&pciCommand==4&&closed==1);
  assert(static_cast<OSString *>(properties["Ath9kProbeStatus"])->isEqualTo("unsafe-pci-command"));
  pciCommand=0;startupDevice=0x002b;
  mmio[Ath9k::kAR9287SREVOffset/4]=0xc012ff;
  assert(probe.start(&provider)&&probeMappings==1&&pciCommand==0&&closed==2);
  assert(properties["Ath9kProbeSiliconVerified"]==kOSBooleanFalse);
  mmio[Ath9k::kAR9287SREVOffset/4]=0xc02ff;mmio[Ath9k::AR9287NVRAM::kStatusData/4]=0x00080000;
  assert(probe.start(&provider)&&probeMappings==2&&pciCommand==0&&closed==3);
  assert(properties["Ath9kProbeSiliconVerified"]==kOSBooleanTrue);
  assert(static_cast<OSString *>(properties["Ath9kProbeStatus"])->isEqualTo("controller-error"));
 }
 puts("Startup and unwind, 15 station/read-only matches, isolated PCI/PCIe profiles, BME guard and map/restore passed");
}
