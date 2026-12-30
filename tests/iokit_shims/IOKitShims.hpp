#pragma once
// Declarations for Linux syntax checking only, based on Apple public headers.
// This is not the macOS SDK, an ABI check, or a kernel/hardware test.
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
using UInt8=uint8_t; using UInt16=uint16_t; using UInt32=uint32_t; using UInt64=uint64_t;
using vm_size_t=uintptr_t;
using SInt32=int32_t;using IOReturn=int;using IOOptionBits=unsigned;using task_t=void*;
constexpr int kIOReturnSuccess=0,kIOReturnBadArgument=-1;
constexpr int kIOReturnError=-2,kIOReturnNoResources=-3;
constexpr int kIOReturnNotReady=-4,kIOReturnUnsupported=-5,kIOReturnNotPermitted=-6;
constexpr int kIOReturnNotAttached=-7,kIOReturnNotPrivileged=-8,kIOReturnNoMemory=-9,kIOReturnBusy=-10;
constexpr int kIOPCIConfigCommand=4,kIOPCIMSICapability=5,kIOPCIConfigVendorID=0,kIOPCIConfigDeviceID=2,kIOPCIConfigRevisionID=8;
constexpr int kIOPCIConfigBaseAddress0=0x10,kIOPCIConfigSubSystemVendorID=0x2c,kIOPCIConfigSubSystemID=0x2e;
constexpr int kIOPCIPCIExpressCapability=0x10,kIOMapReadOnly=0x1000,kIOMapAnywhere=0;
constexpr int kIOInterruptTypeLevel=2,kIOInterruptTypePCIMessaged=0x10000;
constexpr int kIODirectionIn=1,kIODirectionOut=2,kIODirectionInOut=3;
extern task_t kernel_task;
class OSObject {public:virtual ~OSObject()=default;virtual void free();void release();void retain();bool init();};
#define OSDefineMetaClassAndStructors(T,B)
#define OSDeclareDefaultStructors(T)
#define OSDynamicCast(T,obj) ((T*)(obj))
class OSBoolean:public OSObject {};
extern OSBoolean *kOSBooleanTrue,*kOSBooleanFalse;
class OSString:public OSObject {public:static OSString *withCString(const char*);bool isEqualTo(const char*)const;const char *getCStringNoCopy()const;};
class OSNumber:public OSObject {public:static OSNumber *withNumber(UInt64,unsigned);UInt32 unsigned32BitValue()const;};
class OSArray:public OSObject {public:static OSArray *withCapacity(unsigned);bool setObject(const OSObject*);};
class OSDictionary:public OSObject {public:static OSDictionary *withCapacity(unsigned);bool setObject(const char*,const OSObject*);OSObject *getObject(const char*)const;};
class IOWorkLoop;
class IOUserClient;
struct IOPMPowerState;
class IOService:public OSObject {public:
 IOService *testProvider=nullptr;
 IOService *getProvider()const{return testProvider;}
 bool init(OSDictionary * =nullptr);
 virtual IOReturn setPowerState(unsigned long,IOService*);
 virtual IOReturn newUserClient(task_t,void*,UInt32,OSDictionary*,IOUserClient**);
 virtual void PMinit();virtual void PMstop();virtual void joinPMtree(IOService*);
 virtual IOReturn registerPowerDriver(IOService*,IOPMPowerState*,unsigned long);
 IOReturn changePowerStateTo(unsigned long);bool terminate(unsigned=0);

 bool attach(IOService*);void detach(IOService*);void registerService();
 virtual IOWorkLoop *getWorkLoop()const;
 virtual IOService *probe(IOService*,SInt32*);virtual bool start(IOService*);virtual void stop(IOService*);
 OSObject *getProperty(const char*)const;
 bool setProperty(const char*,bool);bool setProperty(const char*,const char*);
 // Model both three-argument IORegistryEntry overloads. Literal 0U is
 // also a null pointer constant and must not silently select OSNumber.
 bool setProperty(const char*,UInt64,unsigned);
 bool setProperty(const char*,void*,unsigned);
 bool setProperty(const char*,OSObject*);void removeProperty(const char*);
};
class IOMemoryMap:public OSObject {public:UInt64 getLength()const;uintptr_t getVirtualAddress()const;};
class IOMemoryDescriptor:public OSObject {public:virtual IOReturn prepare(unsigned=0);virtual IOReturn complete(unsigned=0);};
class IOBufferMemoryDescriptor:public IOMemoryDescriptor {public:
 static IOBufferMemoryDescriptor *inTaskWithOptions(task_t,IOOptionBits,size_t,size_t=1);void *getBytesNoCopy();};
class IOMapper:public OSObject {public:static IOMapper *copyMapperForDevice(IOService*);};
class IODMACommand:public OSObject {public:
 struct Segment32 {UInt32 fIOVMAddr,fLength;};
 using SegmentFunction=bool(*)(IODMACommand*,UInt64,UInt64,void*,UInt32);
 enum MappingOptions {kMapped=1};
 static bool OutputHost32(IODMACommand*,UInt64,UInt64,void*,UInt32);
 static IODMACommand *withSpecification(SegmentFunction,UInt8,UInt64,MappingOptions=kMapped,UInt64=0,UInt32=1,IOMapper * =nullptr,void * =nullptr);
 IOReturn setMemoryDescriptor(const IOMemoryDescriptor*,bool=true);
 IOReturn prepare(UInt64=0,UInt64=0,bool=true,bool=true);
 IOReturn complete(bool=true,bool=true);IOReturn clearMemoryDescriptor(bool=true);
 IOReturn gen32IOVMSegments(UInt64*,Segment32*,UInt32*);IOReturn synchronize(IOOptionBits);
 UInt64 readBytes(UInt64,void*,UInt64);UInt64 writeBytes(UInt64,const void*,UInt64);
};
#define kIODMACommandOutputHost32 IODMACommand::OutputHost32
class IOEventSource:public OSObject {public:void enable();void disable();};
class IOInterruptEventSource:public IOEventSource {public:
 using Action=void(*)(OSObject*,IOInterruptEventSource*,int);
 static IOInterruptEventSource *interruptEventSource(OSObject*,Action,IOService * =nullptr,int=0);
};
class IOFilterInterruptEventSource:public IOInterruptEventSource {public:
 using Filter=bool(*)(OSObject*,IOFilterInterruptEventSource*);
 static IOFilterInterruptEventSource *filterInterruptEventSource(OSObject*,Action,Filter,IOService*,int);
};
class IOTimerEventSource:public IOEventSource {public:
 using Action=void(*)(OSObject*,IOTimerEventSource*);
 static IOTimerEventSource *timerEventSource(OSObject*,Action);
 IOReturn setTimeoutMS(UInt32);
 IOReturn setTimeoutUS(UInt32 us){return setTimeoutMS((us+999U)/1000U);}
 void cancelTimeout();
};
class IOWorkLoop:public OSObject {public:
 static IOWorkLoop *workLoop();
 using Action=IOReturn(*)(OSObject*,void*,void*,void*,void*);
 IOReturn runAction(Action,OSObject*,void * =nullptr,void * =nullptr,void * =nullptr,void * =nullptr);
 IOReturn addEventSource(IOEventSource*);void removeEventSource(IOEventSource*);
};
class IOPCIDevice:public IOService {public:
 unsigned testASPM=0xff;
 bool open(IOService*);void close(IOService*);UInt8 configRead8(UInt32);
 bool hasPCIPowerManagement(IOOptionBits=0);IOReturn enablePCIPowerManagement(IOOptionBits=0xffffffff);
 UInt16 configRead16(UInt32);bool setBusMasterEnable(bool);bool setMemoryEnable(bool);IOReturn getInterruptType(int,int*);
 UInt32 configRead32(UInt32);IOMemoryMap *mapDeviceMemoryWithRegister(UInt8,IOOptionBits=0);
 UInt32 findPCICapability(UInt8,UInt8 * =nullptr);
};
void *IOMalloc(size_t);void IOFree(void*,size_t);void IOLog(const char*,...);void IODelay(unsigned);
void OSSynchronizeIO();void clock_get_uptime(UInt64*);void absolutetime_to_nanoseconds(UInt64,UInt64*);

class IONotifier:public OSObject {public:void remove();};
using IOServiceInterestHandler=IOReturn(*)(void*,void*,UInt32,IOService*,void*,vm_size_t);
IONotifier *registerPrioritySleepWakeInterest(IOServiceInterestHandler,void*,void * =nullptr);
struct IOPowerStateChangeNotification {void *powerRef;unsigned long returnValue,stateNumber,stateFlags;};
constexpr UInt32 kIOMessageSystemWillSleep=0x280,kIOMessageSystemWillPowerOff=0x250,kIOMessageSystemWillRestart=0x310;

using mbuf_t=void*;using ifnet_t=void*;
struct ifnet_stat_increment_param {UInt32 packets_in,bytes_in,errors_in,packets_out,bytes_out,errors_out,collisions,dropped;};
struct ifnet_stats_param {UInt64 packets_in,bytes_in,multicasts_in,errors_in,packets_out,bytes_out,multicasts_out,errors_out,collisions,dropped,no_protocol;};
int ifnet_stat_increment_in(ifnet_t,UInt32,UInt32,UInt32);
int ifnet_reference(ifnet_t);int ifnet_release(ifnet_t);int ifnet_input(ifnet_t,mbuf_t,const ifnet_stat_increment_param *);int ifnet_stat(ifnet_t,ifnet_stats_param *);
extern "C" void bpf_tap_in(ifnet_t,UInt32,mbuf_t,void *,size_t);
constexpr unsigned DLT_EN10MB=1;
UInt32 ifnet_index(ifnet_t);mbuf_t mbuf_next(mbuf_t);void mbuf_setlen(mbuf_t,size_t);
void *mbuf_data(mbuf_t);size_t mbuf_len(mbuf_t);int mbuf_setdata(mbuf_t,void *,size_t);
void mbuf_pkthdr_setlen(mbuf_t,size_t);int mbuf_pkthdr_setrcvif(mbuf_t,ifnet_t);void mbuf_pkthdr_setheader(mbuf_t,void *);void mbuf_setnextpkt(mbuf_t,mbuf_t);mbuf_t mbuf_nextpkt(mbuf_t);
struct IOEthernetAddress {UInt8 bytes[6];};
class IONetworkData:public OSObject {public:const void *getBuffer()const;};
struct IONetworkStats{UInt32 inputPackets,inputErrors,outputPackets,outputErrors,collisions;};
constexpr const char *kIONetworkStatsKey="IONetworkStatsKey";
class IONetworkInterface:public IOService {public:ifnet_t getIfnet()const;enum{kInputOptionQueuePacket=1};UInt32 flushInputQueue();IONetworkData *getNetworkData(const char*)const;UInt32 inputPacket(mbuf_t,UInt32,unsigned=0,void * =nullptr);};
class IONetworkController;
class IOOutputQueue:public OSObject {public:bool start();bool stop();bool service(IOOptionBits=0);UInt32 flush();};
class IOGatedOutputQueue:public IOOutputQueue {public:static IOGatedOutputQueue *withTarget(IONetworkController *,IOWorkLoop *,UInt32=0);};
class IONetworkMedium:public OSObject {public:static IONetworkMedium *medium(UInt32,UInt64,UInt32=0,UInt32=0,const char * =nullptr);static bool addMedium(OSDictionary *,const IONetworkMedium *);};
class IONetworkController:public IOService {public:bool init(OSDictionary *);
 virtual bool configureInterface(IONetworkInterface *);virtual IOOutputQueue *createOutputQueue();IOOutputQueue *getOutputQueue()const;
 virtual UInt32 outputPacket(mbuf_t,void *);virtual IOReturn enable(IONetworkInterface *);virtual IOReturn disable(IONetworkInterface *);
 virtual IOReturn selectMedium(const IONetworkMedium *);
 virtual const OSString *newVendorString()const;virtual const OSString *newModelString()const;
 bool publishMediumDictionary(const OSDictionary *);bool attachInterface(IONetworkInterface **,bool=true);void detachInterface(IONetworkInterface *);
 bool setCurrentMedium(const IONetworkMedium *);bool setLinkStatus(UInt32,const IONetworkMedium * =nullptr,UInt64=0,OSObject * =nullptr);
 mbuf_t allocatePacket(UInt32);void freePacket(mbuf_t,IOOptionBits=0);
};
class IOEthernetController:public IONetworkController {public:
 virtual IOReturn getHardwareAddress(IOEthernetAddress *)=0;
 virtual IOReturn setMulticastMode(bool);virtual IOReturn setPromiscuousMode(bool);
 virtual IOReturn setMulticastList(IOEthernetAddress *,UInt32);
};
constexpr UInt32 kIOMediumEthernetAuto=0,kIONetworkLinkValid=1,kIONetworkLinkActive=2;

constexpr UInt32 kIOReturnOutputSuccess=0,kIOReturnOutputDropped=1,kIOReturnOutputStall=2;
constexpr int MBUF_DONTWAIT=0;
size_t mbuf_pkthdr_len(mbuf_t);int mbuf_copydata(mbuf_t,size_t,size_t,void *);int mbuf_copyback(mbuf_t,size_t,size_t,const void *,int);

constexpr UInt32 kIOMessageSystemHasPoweredOn=0x300;
