#pragma once
// Execute the ACTUAL macOS RX adapter against declaration shims and a fake
// PCI/DMA provider. This checks integration/ownership, not the SDK or hardware.
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "AR9287Fixtures.hpp"
#include "iokit_shims/IOKitShims.hpp"
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wkeyword-macro"
#endif
#define private public
#ifdef __clang__
#pragma clang diagnostic pop
#endif
#include "../Ath9kMac/macOS/Ath9kPCIDevice.hpp"
#undef private
#include "../Ath9kMac/macOS/Ath9kPCIPassiveRX.cpp"
#include "../Ath9kMac/macOS/Ath9kPCIDiagnostics.cpp"
#include "../Ath9kMac/macOS/Ath9kPCITX.cpp"
#include "../Ath9kMac/macOS/Ath9kPCIStation.cpp"
#include "../Ath9kMac/macOS/Ath9kPCIRecovery.cpp"
#include "../Ath9kMac/macOS/Ath9kPCIControl.cpp"
#include "../Ath9kMac/macOS/Ath9kPCIDevicePower.cpp"
#include "../Ath9kMac/macOS/Ath9kPCIStationPower.cpp"
#include "../Ath9kMac/macOS/Ath9kUserClient.cpp"
#include "../Ath9kMac/macOS/Ath9kPCIIntegratedINI.cpp"
#include "../Ath9kMac/Hardware/Families/AR9002/AR9002Ops.cpp"

#ifndef ATH9K_TEST_MULTIFAMILY_ADAPTER
bool Ath9kPCIDevice::startFamilyStation(){return false;}
void Ath9kPCIDevice::stopFamilyStation(){}
IOReturn Ath9kPCIDevice::familyRequest(uint32_t,void *,void *){return kIOReturnUnsupported;}
IOReturn Ath9kPCIDevice::familyAdvancedRequest(void *,void *,void *){return kIOReturnUnsupported;}
IOReturn Ath9kPCIDevice::familyLinkInfo(Ath9kLinkInfo &) const{return kIOReturnUnsupported;}
void Ath9kPCIDevice::familyChannelPlan(Ath9kChannelPlan &) const{}
IOReturn Ath9kPCIDevice::familyNetwork(void *,void *,void *){return kIOReturnUnsupported;}
void Ath9kPCIDevice::familyPower(bool){}
#endif

static uint32_t mmio[16384];
static uint8_t *dmaBytes=nullptr;
static size_t dmaLength=0;
static IOBufferMemoryDescriptor *memoryObject=nullptr;
static IODMACommand *commandObject=nullptr;
static IOMapper *mapperObject=nullptr;
static std::map<const IOBufferMemoryDescriptor *,std::pair<uint8_t *,size_t>> buffers;
static std::map<const IODMACommand *,const IOBufferMemoryDescriptor *> dmaMappings;
static uint8_t *txTestBytes=nullptr;
static bool bounceTX=false;
static std::vector<uint8_t> bouncedTX;
static void (*txDMAReadObserver)(UInt64,UInt64)=nullptr;
static void (*txDMAWriteObserver)(UInt64,const void *,UInt64)=nullptr;
static unsigned txDMAReads=0,txDMAWrites=0,failTXReadAt=0,failTXWriteAt=0;
static bool failTXPayloadRead=false;
[[maybe_unused]] static uint8_t *deviceTXBytes(){return bounceTX?bouncedTX.data():txTestBytes;}
static bool stuckTX=false,emulateAGC=false,quietClearsTX=false;
static UInt16 pciCommand=2;
static constexpr UInt8 msiCapabilityOffset=0x50;
static UInt16 pciMSIControl=0x80;
static unsigned busMasterEnables=0;
static uint64_t nowMs=1000;
static unsigned syncOut=0,syncIn=0,unmaps=0,frees=0;
static unsigned rxSyncOut=0,rxSyncIn=0;
static bool badSegment=false,stuckBME=false;
static size_t failHeapBytes=0;
static bool emulateNF=false,stuckNFLoad=false,stuckNFMeasure=false;
static bool stuckDMA=false,failRearmIER=false,failTimer=false;
static bool failTXTimerCreation=false,failTXTimerAttach=false,failTXTimerSchedule=false;
static std::map<const IOTimerEventSource *,IOTimerEventSource::Action> timerActions;
static std::map<const IOTimerEventSource *,OSObject *> timerOwners;
static std::map<const IOTimerEventSource *,uint64_t> timerDeadlines;
static std::map<const IOEventSource *,const IOWorkLoop *> sourceLoops;
static bool resetClearsDMA=true;
static bool bounceRX=false,partialDMAWrite=false;
static std::vector<uint8_t> bouncedRX;
static unsigned dmaReads=0,dmaWrites=0,failDMAReadAt=0,failDMAWriteAt=0;
static void (*dmaWriteObserver)(UInt64,const void *,UInt64)=nullptr;
static void (*dmaReadObserver)(UInt64,UInt64)=nullptr;
static void (*midDescriptorRead)()=nullptr;
static void (*ioObserver)()=nullptr;
static uint8_t *deviceRXBytes(){return bounceRX?bouncedRX.data():dmaBytes;}
static unsigned failSyncOutAt=0,failSyncInAt=0,allocations=0,mappings=0;
static bool preferMSI=false,automaticMSIBME=false,failIRQCreation=false,failIRQAttach=false;
static std::map<std::string,OSObject *> properties;
// Explicitly initialized alternate probe instances need private properties
// and their own lifetime, independent of the station fixture.
static std::map<const OSObject *,decltype(properties)> probeProperties;
static std::map<const OSObject *,unsigned> probeReferences;
static auto &propertyMap(const IOService *s){
    const auto i=probeProperties.find(s);
    return i==probeProperties.end()?properties:i->second;
}
static std::map<std::string,unsigned> propertySets;
static std::map<const OSString *,std::string> strings;
static std::map<const OSNumber *,UInt64> numbers;
static std::map<const OSDictionary *,std::map<std::string,const OSObject *>> dictionaries;
static std::map<const IOEventSource *,bool> enabledSources;
#ifdef ATH9K_TEST_MULTIFAMILY_ADAPTER
static IOFilterInterruptEventSource *lineSource=nullptr;
static IOFilterInterruptEventSource::Filter lineFilter=nullptr;
static IOInterruptEventSource::Action lineAction=nullptr;
#endif
task_t kernel_task=nullptr;
int random_buf(void *p,size_t n){
    auto *b=static_cast<uint8_t *>(p);
#if defined(ATH9K_TEST_MULTIFAMILY_ADAPTER) || defined(ATH9K_TEST_WPA2_VECTOR)
    constexpr unsigned start=0; // Published WPA2 test-vector nonce.
#else
    constexpr unsigned start=51;
#endif
    for(size_t i=0;i<n;++i)b[i]=uint8_t(i+start);
    return 0;
}
static OSBoolean yes,no;
OSBoolean *kOSBooleanTrue=&yes,*kOSBooleanFalse=&no;
void OSObject::free(){}
bool IOService::init(OSDictionary *options){
    assert(!options);
    probeReferences[this]=1;
    probeProperties[this].clear();
#ifdef ATH9K_TEST_STARTUP
    if(startupFault==7)return false;
#endif
    return true;
}
void OSObject::release() {
    if(probeReferences.count(this)){
        if(!--probeReferences[this]){
            probeReferences.erase(this);
            probeProperties.erase(this);
            delete this;
        }
        return;
    }
    auto *timer=reinterpret_cast<IOTimerEventSource *>(this);
    if(timerActions.count(timer)){
        assert(!sourceLoops.count(timer)&&!timerDeadlines.count(timer));
        timerActions.erase(timer);timerOwners.erase(timer);enabledSources.erase(timer);return;
    }
    auto *cmd=reinterpret_cast<IODMACommand *>(this);
    if(dmaMappings.count(cmd)&&this!=commandObject){assert(!(pciCommand&4));dmaMappings.erase(cmd);return;}
    auto *mem=reinterpret_cast<IOBufferMemoryDescriptor *>(this);
    if(buffers.count(mem)&&this!=memoryObject){assert(!(pciCommand&4));std::free(buffers[mem].first);buffers.erase(mem);txTestBytes=nullptr;return;}
    if (this==commandObject) {assert(!(pciCommand&4));++unmaps;}
    if (this==mapperObject) {assert(!(pciCommand&4) && unmaps==1);}
    if (this==memoryObject) {assert(!(pciCommand&4));std::free(dmaBytes);dmaBytes=nullptr;++frees;}
}
IOWorkLoop *IOService::getWorkLoop()const{return nullptr;}
IOService *IOService::probe(IOService *,SInt32 *) {return this;}
bool IOService::start(IOService *) {return true;}
void IOService::stop(IOService *) {}
#ifndef ATH9K_TEST_STARTUP
IOService *Ath9kPCIDevice::probe(IOService *,SInt32 *) {return this;}
void Ath9kPCIDevice::free(){IOService::free();}
bool Ath9kPCIDevice::start(IOService *) {return true;}
void Ath9kPCIDevice::stop(IOService *) {}
#endif
OSObject *IOService::getProperty(const char *key)const {
    const auto &props=propertyMap(this);
    auto i=props.find(key);return i==props.end()?nullptr:i->second;
}
bool IOService::setProperty(const char *key,bool v) {return setProperty(key,v?kOSBooleanTrue:kOSBooleanFalse);}
bool IOService::setProperty(const char *key,const char *v) {return setProperty(key,OSString::withCString(v));}
bool IOService::setProperty(const char *key,UInt64 v,unsigned bits) {return setProperty(key,OSNumber::withNumber(v,bits));}
bool IOService::setProperty(const char *key,OSObject *v) {++propertySets[key];propertyMap(this)[key]=v;return true;}
void IOService::removeProperty(const char *key) {propertyMap(this).erase(key);}
OSString *OSString::withCString(const char *v) {auto *s=new OSString;strings[s]=v;return s;}
bool OSString::isEqualTo(const char *v)const {return strings[this]==v;}
const char *OSString::getCStringNoCopy()const {return strings[this].c_str();}
OSNumber *OSNumber::withNumber(UInt64 v,unsigned) {auto *n=new OSNumber;numbers[n]=v;return n;}
UInt32 OSNumber::unsigned32BitValue()const {return static_cast<UInt32>(numbers[this]);}
OSArray *OSArray::withCapacity(unsigned) {return nullptr;}
bool OSArray::setObject(const OSObject *) {return true;}
OSDictionary *OSDictionary::withCapacity(unsigned) {return new OSDictionary;}
bool OSDictionary::setObject(const char *key,const OSObject *value) {dictionaries[this][key]=value;return true;}
OSObject *OSDictionary::getObject(const char *key)const {
    const auto &entries=dictionaries[this];
    const auto it=entries.find(key);
    return it==entries.end()?nullptr:const_cast<OSObject *>(it->second);
}
UInt64 IOMemoryMap::getLength()const {return sizeof(mmio);}
uintptr_t IOMemoryMap::getVirtualAddress()const {return reinterpret_cast<uintptr_t>(mmio);}
IOReturn IOMemoryDescriptor::prepare(unsigned) {return 0;}
IOReturn IOMemoryDescriptor::complete(unsigned) {return 0;}
IOBufferMemoryDescriptor *IOBufferMemoryDescriptor::inTaskWithOptions(task_t,IOOptionBits,size_t n,size_t) {
    ++allocations;auto *obj=new IOBufferMemoryDescriptor;auto *bytes=static_cast<uint8_t *>(std::calloc(1,n));
    buffers[obj]={bytes,n};
    if(n==R::txMemoryBytes)txTestBytes=bytes;
    else {dmaLength=n;dmaBytes=bytes;memoryObject=obj;}
    return obj;
}
void *IOBufferMemoryDescriptor::getBytesNoCopy() {return buffers[this].first;}
IOMapper *IOMapper::copyMapperForDevice(IOService *) {return mapperObject=new IOMapper;}
bool IODMACommand::OutputHost32(IODMACommand *,UInt64,UInt64,void *,UInt32) {return true;}
IODMACommand *IODMACommand::withSpecification(SegmentFunction,UInt8 bits,UInt64,
    MappingOptions options,UInt64,UInt32,IOMapper *mapper,void *) {
    assert(mapper==mapperObject);
    assert(bits==32 && options==kMapped);++mappings;auto *c=new IODMACommand;
    if(mappings==1)commandObject=c;
    return c;
}
IOReturn IODMACommand::setMemoryDescriptor(const IOMemoryDescriptor *m,bool automatic) {assert(!automatic);dmaMappings[this]=static_cast<const IOBufferMemoryDescriptor *>(m);return 0;}
IOReturn IODMACommand::prepare(UInt64,UInt64,bool,bool) {
    if(this==commandObject&&bounceRX)bouncedRX.resize(dmaLength);
    if(this!=commandObject&&bounceTX)bouncedTX.resize(R::txMemoryBytes);
    return 0;
}
IOReturn IODMACommand::complete(bool,bool) {assert(!(pciCommand&4));return 0;}
IOReturn IODMACommand::clearMemoryDescriptor(bool) {assert(!(pciCommand&4));return 0;}
IOReturn IODMACommand::synchronize(IOOptionBits direction) {
    if (direction==kIODirectionOut) {
        if(this==commandObject)++rxSyncOut;
        assert(!(pciCommand&4)||(this!=commandObject&&!(mmio[0x0840/4]&15U)));++syncOut;
        if (syncOut==failSyncOutAt) return -1;
        if(this==commandObject&&bounceRX)memcpy(bouncedRX.data(),dmaBytes,dmaLength);
        if(this!=commandObject&&bounceTX)memcpy(bouncedTX.data(),txTestBytes,R::txMemoryBytes);
    } else {++syncIn;if(this==commandObject)++rxSyncIn;if (syncIn==failSyncInAt) return -1;
        if(this==commandObject&&bounceRX)memcpy(dmaBytes,bouncedRX.data(),dmaLength);
        if(this!=commandObject&&bounceTX)memcpy(txTestBytes,bouncedTX.data(),R::txMemoryBytes);}
    return 0;
}
UInt64 IODMACommand::readBytes(UInt64 off,void *out,UInt64 length){
    ++dmaReads;const auto entry=buffers[dmaMappings[this]];
    if(this!=commandObject)++txDMAReads;
    if(this!=commandObject&&failTXPayloadRead&&off%R::txSlotStride>=2048)return 0;
    if(dmaReads==failDMAReadAt||(this!=commandObject&&txDMAReads==failTXReadAt)||off>entry.second||length>entry.second-off)return 0;
    const auto *bytes=this==commandObject?deviceRXBytes():(bounceTX?bouncedTX.data():entry.first);
    if(this==commandObject&&midDescriptorRead&&off==0&&length==sizeof(R::images[0])){
        const size_t last=offsetof(Ath9k::AR9002LegacyRX::DMADescriptor,hw)+8*sizeof(uint32_t);
        memcpy(out,bytes+off,last);auto hook=midDescriptorRead;midDescriptorRead=nullptr;hook();
        memcpy(static_cast<uint8_t *>(out)+last,bytes+off+last,size_t(length)-last);
    }else memcpy(out,bytes+off,size_t(length));
    if(this==commandObject&&dmaReadObserver)dmaReadObserver(off,length);
    if(this!=commandObject&&txDMAReadObserver)txDMAReadObserver(off,length);
    return length;
}
UInt64 IODMACommand::writeBytes(UInt64 off,const void *in,UInt64 length){
    ++dmaWrites;const auto entry=buffers[dmaMappings[this]];
    if(this!=commandObject)++txDMAWrites;
    if(off>entry.second||length>entry.second-off)return 0;
    const bool fail=dmaWrites==failDMAWriteAt||(this!=commandObject&&txDMAWrites==failTXWriteAt);
    if(fail&&!partialDMAWrite)return 0;
    if(this==commandObject&&dmaWriteObserver)dmaWriteObserver(off,in,length);
    if(this!=commandObject&&txDMAWriteObserver)txDMAWriteObserver(off,in,length);
    auto *bytes=this==commandObject?deviceRXBytes():(bounceTX?bouncedTX.data():entry.first);
    memcpy(bytes+off,in,size_t(length));return fail?length-1:length;
}
IOReturn IODMACommand::gen32IOVMSegments(UInt64 *off,Segment32 *seg,UInt32 *count) {
    assert(*count==1 && *off<buffers[dmaMappings[this]].second);
    seg->fIOVMAddr=badSegment?3:(this==commandObject?0x20000:0x600000)+static_cast<uint32_t>(*off);
    seg->fLength=4096-static_cast<uint32_t>(*off%4096);*off+=seg->fLength;return 0;
}
void IOEventSource::enable() {enabledSources[this]=true;}
void IOEventSource::disable() {enabledSources[this]=false;}
IOInterruptEventSource *IOInterruptEventSource::interruptEventSource(OSObject *,Action,IOService *,int) {
    if (preferMSI && automaticMSIBME) { // Apple enableDeviceMSI()
        pciMSIControl|=1U;
        pciCommand|=0x404U;
    }
    return failIRQCreation?nullptr:new IOInterruptEventSource;
}
IOFilterInterruptEventSource *IOFilterInterruptEventSource::filterInterruptEventSource(
    OSObject *,Action action,Filter filter,IOService *,int) {
    auto *source=failIRQCreation?nullptr:new IOFilterInterruptEventSource;
#ifdef ATH9K_TEST_MULTIFAMILY_ADAPTER
    lineSource=source;lineFilter=filter;lineAction=action;
#else
    (void)action;(void)filter;
#endif
    return source;
}
IOTimerEventSource *IOTimerEventSource::timerEventSource(OSObject *owner,Action action) {
    #ifdef ATH9K_TEST_STARTUP
    if(startupFault==2&&action==Ath9kPCIDevice::iqTimerCallback)return nullptr;
#endif
    if(failTXTimerCreation&&action==Ath9kPCIDevice::stationTXTimerCallback)return nullptr;
    auto *timer=new IOTimerEventSource;timerActions[timer]=action;timerOwners[timer]=owner;return timer;
}
IOReturn IOTimerEventSource::setTimeoutMS(UInt32 ms) {
    const bool tx=timerActions.count(this)&&timerActions[this]==Ath9kPCIDevice::stationTXTimerCallback;
    // Existing fault scenarios target the shared IQ/RX timer; the new
    // completion timer has an independent injection point.
    if((failTimer&&!tx)||(failTXTimerSchedule&&tx))return -1;
    timerDeadlines[this]=nowMs+ms;return 0;
}
void IOTimerEventSource::cancelTimeout() {timerDeadlines.erase(this);}
IOReturn IOWorkLoop::runAction(Action a,OSObject *o,void *x,void *y,void *z,void *w) {return a(o,x,y,z,w);}
IOReturn IOWorkLoop::addEventSource(IOEventSource *source) {
    const auto *timer=reinterpret_cast<IOTimerEventSource *>(source);
    if(failIRQAttach||(failTXTimerAttach&&timerActions.count(timer)&&timerActions[timer]==Ath9kPCIDevice::stationTXTimerCallback))return -1;
    sourceLoops[source]=this;return 0;
}
void IOWorkLoop::removeEventSource(IOEventSource *source) {sourceLoops.erase(source);}
UInt16 IOPCIDevice::configRead16(UInt32 offset) {
    if(offset==0xd0&&testASPM!=0xff)return UInt16(testASPM);
#ifdef ATH9K_TEST_STARTUP
    if(offset==kIOPCIConfigVendorID)return 0x168c;
    if(offset==kIOPCIConfigDeviceID)return startupDevice;
#endif
    if(offset==msiCapabilityOffset+2U)return pciMSIControl;
    return offset==kIOPCIConfigCommand?pciCommand:0x80;
}
bool IOPCIDevice::setMemoryEnable(bool on){if(on)pciCommand|=2;else pciCommand&=~2U;return true;}
bool IOPCIDevice::setBusMasterEnable(bool on) {
    if(on){++busMasterEnables;pciCommand|=4;}
    else if(!stuckBME)pciCommand&=~4U;
    return true;
}
IOReturn IOPCIDevice::getInterruptType(int i,int *type) {*type=preferMSI?kIOInterruptTypePCIMessaged:kIOInterruptTypeLevel;return i?-1:0;}
UInt32 IOPCIDevice::findPCICapability(UInt8 capability,UInt8 *offset) {
    if(capability==kIOPCIPCIExpressCapability&&testASPM!=0xff){if(offset)*offset=0xc0;return 0x10;}
    if(offset)*offset=msiCapabilityOffset;
    return preferMSI&&capability==kIOPCIMSICapability?5:0;
}
void *IOMalloc(size_t n) {return n==failHeapBytes?nullptr:std::calloc(1,n);}
void IOFree(void *p,size_t n) {
    // Software keys are ordinary heap memory, never a DMA target. They may
    // be wiped/freed even when a failed BME stop quarantines BOTH mappings.
    // DMA descriptor/buffer releases and the resource owner retain the guard.
    if(n==sizeof(Ath9kPassiveRXResources))assert(!(pciCommand&4));
    std::free(p);
}
void IOLog(const char *,...) {}
void OSSynchronizeIO() {
    // A modeled warm MAC reset clears DMA independently of stuck RXD.
    if(resetClearsDMA&&(mmio[0x7000/4]&1U)){
        mmio[0x0008/4]=0;mmio[0x00fc/4]=0;mmio[0x806c/4]=0;
        mmio[0x0840/4]=0;for(unsigned q=0;q<4;++q)mmio[(0x0a00+4*q)/4]=0;stuckDMA=stuckTX=false;
    }
    if(emulateAGC)mmio[C::kAGC/4]&=~1U;
    if(!stuckTX&&mmio[0x0880/4])mmio[0x0840/4]&=~mmio[0x0880/4];
    if(quietClearsTX&&(mmio[0x0880/4]&1U)&&
        (mmio[0x8120/4]&T::abortMask(0x8120))==T::abortMask(0x8120)&&
        (mmio[0x8048/4]&T::abortMask(0x8048))&&
        (mmio[0x10f0/4]&T::abortMask(0x10f0))){
        mmio[0x0840/4]&=~1U;mmio[0x0a00/4]&=~3U;
    }
    if (stuckDMA && mmio[0x0008/4]==0x20) mmio[0x0008/4]=0x24;
    if (failRearmIER && syncOut>1) mmio[E::kIER/4]=0;
    if (emulateNF && (mmio[N::kAGC/4]&N::kNF)) {
        const bool measurement=(mmio[N::kAGC/4]&N::kEnableNF)!=0;
        if (!(measurement?stuckNFMeasure:stuckNFLoad)) mmio[N::kAGC/4]&=~N::kNF;
    }
    // HIF MAC cause is gated by IER. The old mask-before-read adapter
    // loses the cause in this model; W1C semantics are tested by RXEngine.
    mmio[E::kAsyncCause/4]=(mmio[E::kIER/4]&1U) &&
        (mmio[E::kISR/4]&mmio[E::kIMR/4]) ? 2U : 0U;
    if(ioObserver)ioObserver();
}
void IONotifier::remove() {}
IONotifier *registerPrioritySleepWakeInterest(IOServiceInterestHandler,void *,void *) {return new IONotifier;}
void clock_get_uptime(UInt64 *out) {*out=nowMs*1000000ULL;}
void absolutetime_to_nanoseconds(UInt64 absolute,UInt64 *out) {*out=absolute;}
void Ath9kPCIDevice::powerDelay(void *,uint32_t) {}
bool Ath9kPCIDevice::fullBringupEnabled() {
    return getProperty("Ath9kExperimentalFullBringup")==kOSBooleanTrue;
}
[[maybe_unused]] static void prepare(Ath9kPCIDevice &d) {
    std::memset(mmio,0,sizeof(mmio));
    for (uint32_t r:{0x40c4U,0x40c8U,0x40ccU,0x40d4U}) mmio[r/4]=0xdead0000U|r;
    pciCommand=2;stuckTX=quietClearsTX=false;nowMs=1000;syncOut=syncIn=unmaps=frees=0;
    pciMSIControl=0x80;busMasterEnables=0;
    rxSyncOut=rxSyncIn=0;
    badSegment=stuckBME=false;failHeapBytes=0;
    emulateNF=stuckNFLoad=stuckNFMeasure=stuckDMA=failRearmIER=failTimer=false;
    failTXTimerCreation=failTXTimerAttach=failTXTimerSchedule=false;
    timerActions.clear();timerOwners.clear();timerDeadlines.clear();sourceLoops.clear();
    resetClearsDMA=true;
    bounceRX=partialDMAWrite=false;bouncedRX.clear();
    bounceTX=false;bouncedTX.clear();txDMAReadObserver=nullptr;txDMAWriteObserver=nullptr;
    txDMAReads=txDMAWrites=failTXReadAt=failTXWriteAt=0;
    failTXPayloadRead=false;
    dmaReads=dmaWrites=failDMAReadAt=failDMAWriteAt=0;
    dmaWriteObserver=nullptr;dmaReadObserver=nullptr;midDescriptorRead=nullptr;ioObserver=nullptr;
    failSyncOutAt=failSyncInAt=allocations=mappings=0;
    preferMSI=automaticMSIBME=failIRQCreation=failIRQAttach=false;
#ifdef ATH9K_TEST_MULTIFAMILY_ADAPTER
    lineSource=nullptr;lineFilter=nullptr;lineAction=nullptr;
#endif
    properties.clear();
    propertySets.clear();
    d.setProperty("Ath9kExperimentalAR9287PassiveRX",true);
    d.setProperty("Ath9kExperimentalAR9287INI",true);
    d.setProperty("Ath9kEEPROMStatus","validated");
    d.setProperty("Ath9kAR9002WarmResetStatus","warm-reset-complete");
    d.setProperty("Ath9kAR9002PLLStatus","pll-registers-verified");
    d._boardCalibration=calibratedBoard();
    static const Ath9k::ChipProfile chip{0x168c,0x002e,"AR9287",Ath9k::Family::AR9002,
        Ath9k::EepromLayout::AR9287,{2,true,false,true},true};
    d._chip=&chip;
    d._pci=new IOPCIDevice;d._powerMap=new IOMemoryMap;
    d._iqWorkLoop=new IOWorkLoop;d._iqTimer=new IOTimerEventSource;
    d._boardCalibrationValid=d._integratedRunning=d._integratedCalAuthorized=true;
    d._integratedAsyncPending=true;
    auto &a=d._iqIntegratedReport;a.preRXPreparationPassed=true;a.anyWrite=true;
    a.phyActiveConfirmed=a.rfChannelPrepared=a.powerApplied=true;
    a.digitalBoardWrites=16;a.analogWrites=4;a.channelFrequencyMHz=2412;
    a.macClockMHz=44;
    auto &s=a.asyncIQ;s.report.agcCompleted=s.report.nfComplete=s.report.iqDeferredUntilRX=true;
    s.nfHistory.reset(2412,1);const int16_t noise[2]={-113,-112};
    for (unsigned i=0;i<5;++i) assert(s.nfHistory.append(noise));
    mmio[0x981c/4]=1;mmio[0x8048/4]=0x42000020U;
}
[[maybe_unused]] static void fillBeacon(R *r,size_t i) {
    auto *b=r->buffer(i);b[0]=0x80;b[16]=2;b[21]=static_cast<uint8_t>(i%2);
    b[36]=0;b[37]=3;std::memcpy(b+38,"AP1",3);b[41]=3;b[42]=1;b[43]=1;
    auto *ds=r->descriptor(i);ds->hw[0]=0x0b000000;ds->hw[1]=48;ds->hw[4]=45U<<24;ds->hw[8]=3;
}

IOReturn IOService::setPowerState(unsigned long,IOService*){return 0;}
IOReturn IOService::newUserClient(task_t,void*,UInt32,OSDictionary*,IOUserClient**){return kIOReturnUnsupported;}
void IOService::PMinit(){}void IOService::PMstop(){}void IOService::joinPMtree(IOService*){}
IOReturn IOService::registerPowerDriver(IOService*,IOPMPowerState*,unsigned long){
#ifdef ATH9K_TEST_STARTUP
    if(startupFault==5)return -1;
#endif
    return 0;
}
IOReturn IOService::changePowerStateTo(unsigned long){return 0;}bool IOService::terminate(unsigned){return true;}
bool IOPCIDevice::hasPCIPowerManagement(IOOptionBits){return true;}
IOReturn IOPCIDevice::enablePCIPowerManagement(IOOptionBits){return 0;}
static task_t testTask=reinterpret_cast<task_t>(1);
static bool testRoot=false,testConsole=true,testForeground=true;
task_t current_task(){return testTask;}
bool IOUserClient::initWithTask(task_t,void*,UInt32){return true;}
IOReturn IOUserClient::clientClose(){return 0;}
IOReturn IOUserClient::externalMethod(uint32_t,IOExternalMethodArguments*,IOExternalMethodDispatch*,OSObject*,void*){return kIOReturnUnsupported;}
IOReturn IOUserClient::clientHasPrivilege(void*,const char *name){return (!strcmp(name,"root")?testRoot:!strcmp(name,"local")?testConsole:testForeground)?0:kIOReturnNotPrivileged;}

void OSObject::retain(){if(probeReferences.count(this))++probeReferences[this];}
bool IOService::attach(IOService *){return true;}void IOService::detach(IOService *){}

#include "../Ath9kMac/macOS/Ath9kPCIAdvanced.cpp"

#include "../Ath9kMac/macOS/Ath9kPCIBackground.cpp"
