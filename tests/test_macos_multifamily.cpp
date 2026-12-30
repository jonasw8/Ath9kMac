// Both production legacy/EDMA adapters with the production HAL and fake registers.
#define ATH9K_TEST_STARTUP 1
#define ATH9K_TEST_MULTIFAMILY_ADAPTER 1
static unsigned startupFault=0,startupDevice=0x002b;
#include "MacOSRXFixture.hpp"
#include "security_vectors.inc"
#include "mixed_rsn_vectors.inc"
#include <memory>
#include <string>
#include "../Ath9kMac/macOS/Ath9kPCIDevice.cpp"
#include "../Ath9kMac/macOS/Ath9kPCIProbe.cpp"
#include "../Ath9kMac/Hardware/FamilyOps.cpp"
#include "../Ath9kMac/Core/ChipCatalog.cpp"

extern "C" {
void familyFixturePrepare(uint16_t,int,int);
bool familyFixtureRead(bool,uint32_t,uint32_t *);
bool familyFixtureWrite(bool,uint32_t,uint32_t);
void familyFixtureRX(void *,uint16_t,bool,bool);
void familyFixtureRXMore(void *);
void familyFixtureRXCCMP(void *,unsigned,bool);
void familyFixtureTX(void *,bool);
void familyFixtureTXOutcome(void *,uint32_t,unsigned);
unsigned familyFixtureTXDepth(unsigned);
void familyFixtureTXBA(void *,unsigned,uint16_t,uint64_t,unsigned tid=0);
bool familyFixtureAggregate(const void *,bool);
bool familyFixtureCCMP(const void *,unsigned);
uint8_t familyFixtureTXRate(const void *);
bool familyFixtureTXCTS(const void *,uint8_t rate,uint8_t series);
void familyFixtureKeepTrigger(void);
void familyFixtureWatch9287(bool);
unsigned familyFixtureTriggers9287(void);
void familyFixtureStall(bool,bool);
void familyFixtureTimeoutIRQ(unsigned);
void familyFixtureIRQRise(uint32_t);
void familyFixtureIRQReadInvalid(unsigned);
unsigned familyFixtureHostResetsWithBME(void);
void familyFixtureHoldNFLoad(bool);
unsigned familyFixtureNFLoadReads(void);
void familyFixtureHoldNFMeasurement(void);
}
namespace Ath9k {
struct FamilyFixtureMMIO {
    static bool read32(IOMemoryMap *,uint32_t reg,uint32_t *val) {
        return familyFixtureRead((pciCommand&4)!=0,reg,val);
    }
    static bool write32(IOMemoryMap *,uint32_t reg,uint32_t val) {
        return familyFixtureWrite((pciCommand&4)!=0,reg,val);
    }
};
}
#define Ath9kKernelMMIO FamilyFixtureMMIO
#include "../Ath9kMac/macOS/Ath9kPCIFamilies.cpp"
#undef Ath9kKernelMMIO

static unsigned attached=0,closed=0;
IOWorkLoop *IOWorkLoop::workLoop(){return new IOWorkLoop;}
bool IOPCIDevice::open(IOService *){return true;}
void IOPCIDevice::close(IOService *){++closed;}
UInt8 IOPCIDevice::configRead8(UInt32){return 1;}
UInt32 IOPCIDevice::configRead32(UInt32 offset){if(offset==0xcc&&testASPM!=0xff)return 3U<<10;return offset==kIOPCIConfigBaseAddress0?0xf0000000U:0;}
IOMemoryMap *IOPCIDevice::mapDeviceMemoryWithRegister(UInt8 reg,IOOptionBits opt){
    static IOMemoryMap map;
    assert(reg==kIOPCIConfigBaseAddress0&&opt==kIOMapAnywhere&&(pciCommand&6U)==2);
    return &map;
}
void IODelay(unsigned){}
void IOService::registerService(){++attached;}
void Ath9kPCIDevice::inspectBAR0(){assert(false);}
void Ath9kPCIDevice::releasePowerOn(){}
bool Ath9kPCIDevice::createNetworkInterface(){return true;}
void Ath9kPCIDevice::releaseNetworkInterface(){}

struct Peer {
    enum class Interrupt { Default, SharedLine, Polling, OptInMSI, ForcePolling };
    Ath9kPCIDevice device;
    IOPCIDevice provider;
    Ath9kControlRequest req={};
    Ath9kControlReply reply={};
    unsigned rxIndex=0,txStatus=0,delivered=0,flushed=0;
    uint8_t deliveredOrder[192]={};
    uint16_t peerMCS=0xffff,peerBETxop=0;
    uint8_t peerAMPDU=0,primary=1;
    bool edma=false,link=false,announceWide=false,powerAP=false,peerRXSTBC=false;
    void start(uint16_t id,unsigned ar9485AggregateDepth=1,bool hardwareTX=false,
               bool hardwareRX=false,Interrupt policy=Interrupt::Default,bool band5=false,bool indirect=false,bool bt=false,bool dynAck=false,bool wiring=false,
               int mode2=40,int mode5=40) {
        Ath9kPCIDevice unused;
        prepare(unused);
        bounceRX=indirect;
        startupDevice=id;edma=id>=0x0030;
        familyFixturePrepare(id,mode2,band5?mode5:-1);
        const bool sharedLine=policy==Interrupt::SharedLine;
        preferMSI=edma&&!sharedLine&&policy!=Interrupt::ForcePolling;automaticMSIBME=edma;
        const auto *chip=Ath9k::findChip(0x168c,id);
        assert(chip);
        if(dynAck)device.setProperty("Ath9kDynAck",true);
        if(wiring)device.setProperty("Ath9kBluetoothWiringConfirmed",true);
        if(bt)device.setProperty("Ath9kBluetoothCoexistence",true);
        device.setProperty("Ath9kMatchFamily",Ath9k::familyName(chip->family));
        device.setProperty("Ath9kEnableReadOnlyProbe",false);
        device.setProperty("Ath9kDFSClient",band5);
        device.setProperty("Ath9kFamilyHardwareCCMPRX",hardwareRX);
        const bool ar9485=id==0x0032||id==0x0037;
        if(Ath9k::ar9287Station(chip)){
            auto *options=OSDictionary::withCapacity(1);
            options->setObject("Ath9kAR9287SharedHAL",kOSBooleanTrue);
            device.setProperty(chip->pcie?"AR9287":"AR9287PCI",options);
        }
        if(chip->family==Ath9k::Family::AR9004){
            auto *a=OSDictionary::withCapacity(4);
            auto *b=OSDictionary::withCapacity(3);
            a->setObject("Ath9kAR9485TXAggregateDepth",OSNumber::withNumber(ar9485AggregateDepth,32));
            a->setObject("Ath9kAR9485HardwareCCMPTX",hardwareTX?kOSBooleanTrue:kOSBooleanFalse);
            a->setObject("Ath9kAR9485HardwareCCMPRX",hardwareRX?kOSBooleanTrue:kOSBooleanFalse);
            if(policy==Interrupt::OptInMSI)a->setObject("Ath9kAR9485AllowMSI",kOSBooleanTrue);
            if(policy==Interrupt::ForcePolling)a->setObject("Ath9kAR9485ForcePolling",kOSBooleanTrue);
            b->setObject("Ath9kAR9565DisableMSI",policy!=Interrupt::Default?kOSBooleanTrue:kOSBooleanFalse);
            b->setObject("Ath9kAR9565HardwareCCMPTX",hardwareTX?kOSBooleanTrue:kOSBooleanFalse);
            b->setObject("Ath9kAR9565HardwareCCMPRX",hardwareRX?kOSBooleanTrue:kOSBooleanFalse);
            device.setProperty("AR9485",a);
            device.setProperty("AR9565",b);
        }
        SInt32 score=100;
        assert(device.probe(&provider,&score)==&device&&device.start(&provider));
        assert(score==(Ath9k::ar9287Station(chip)?1000:100)&&!device.getProperty("AR9485")&&!device.getProperty("AR9565"));
        assert(bool(device.getProperty("Ath9kAR9485TXAggregateDepth"))==ar9485);
        assert(bool(device.getProperty("Ath9kAR9565DisableMSI"))==(id==0x0036));
        assert(!(pciCommand&4)&&device._familyStation&&device._devicePMRegistered);
        if(Ath9k::ar9287Station(chip)){
            assert(device.getProperty("Ath9kAR9287SharedHALActive")==kOSBooleanTrue);
            assert(stateIs("Ath9kRadioBackend","linux-hardware-station"));
        }
        assert(device._chip->deviceID==id&&std::memcmp(device._macAddress,v_sta,6)==0);
        Ath9kNetworkSink sink;
        sink.context=this;
        sink.link=[](void *p,bool on){static_cast<Peer *>(p)->link=on;};
        sink.flush=[](void *p){++static_cast<Peer *>(p)->flushed;};
        sink.accept=[](void *p,const uint8_t *b,size_t n){
            assert(n==64&&b[12]==8);
            auto &peer=*static_cast<Peer *>(p);
            assert(peer.delivered<sizeof(peer.deliveredOrder));
            peer.deliveredOrder[peer.delivered++]=b[14];return true;
        };
        device.networkSink(sink);
        assert(device.networkEnable(true));
        req.version=ATH9K_CONTROL_ABI;req.size=sizeof(req);
        req.country[0]='B';req.country[1]='R';
        status();
        const uint32_t optional=Ath9kCapFTOverDS|Ath9kCapActiveVisits|Ath9kCapHT20|Ath9kCapHT40|Ath9kCapHardwareCCMP|Ath9kCapHardwareRXCCMP|Ath9kCapBackgroundScan|
            Ath9kCapExternalSecurity|Ath9kCapTXAMSDU|Ath9kCap5GHz;
        assert(reply.phase==Ath9kIdle&&(reply.capabilities&~optional)==
            (Ath9kCapRegulatoryPower|Ath9kCapScan|Ath9kCapConnect|Ath9kCapWPA2|Ath9kCapActiveScan|Ath9kCapCSA|Ath9kCapControlledRoam));
        assert(bool(reply.capabilities&Ath9kCap5GHz)==band5);
        assert(bool(reply.capabilities&Ath9kCapHardwareRXCCMP)==bool(reply.capabilities&Ath9kCapHardwareCCMP));
        const char *irqMode=!device._chip->pcie?"polling-serialized-pci":policy==Interrupt::OptInMSI?"msi":policy==Interrupt::ForcePolling?"polling-forced":sharedLine?"intx":ar9485?"polling-ar9485":
            policy==Interrupt::Polling?"polling-ar9565":edma?"msi":"intx";
        assert(stateIs("Ath9kFamilyIRQMode",irqMode));
        if(ar9485){
            assert(bool(pciCommand&0x400U)==(policy==Interrupt::OptInMSI));
            assert(bool(pciMSIControl&1U)==(policy==Interrupt::OptInMSI));
        }
        if(id==0x0036){
            assert(stateIs("Ath9kFamilyCalibrationStorage","otp")&&stateIs("Ath9kAR9565RXIQStatus","pending"));
            assert(count("Ath9kFamilyRXChainMask")==1&&count("Ath9kFamilyTXChainMask")==1);
            assert(bool(reply.capabilities&Ath9kCapHT20)==(mode2>0));
            assert(bool(reply.capabilities&Ath9kCapHT40)==(mode2==40));
            assert(bool(pciMSIControl&1U)==(policy==Interrupt::Default));
        }
    }
    void status() {
        assert(device.controlRequest(Ath9kGetStatus,req,reply)==kIOReturnSuccess);
    }
    uint32_t count(const char *key) {
        const auto *value=OSDynamicCast(OSNumber,device.getProperty(key));
        assert(value);
        return value->unsigned32BitValue();
    }
    bool stateIs(const char *key,const char *expected) {
        const auto *value=OSDynamicCast(OSString,device.getProperty(key));
        return value&&value->isEqualTo(expected);
    }
    void tick(unsigned advance=20) {
        nowMs+=advance;
        assert(!timerDeadlines.empty());
        auto *source=const_cast<IOTimerEventSource *>(timerDeadlines.begin()->first);
        timerDeadlines.erase(source);
        assert(enabledSources[source]);
        timerActions[source](&device,source);
        status();
        if(startupDevice==0x0032&&(pciCommand&4U)){
            constexpr uint32_t iniMSIRegister=0x40a4,globalInterruptEnable=0x24;
            uint32_t ini=0,ier=0;
            assert(familyFixtureRead(true,iniMSIRegister,&ini)&&(ini&1U));
            assert(familyFixtureRead(true,globalInterruptEnable,&ier)&&
                (ier!=0)==((lineSource&&enabledSources[lineSource])||
                ((pciMSIControl&1U)&&stateIs("Ath9kFamilyIRQMode","msi"))));
            assert(stateIs("Ath9kFamilyPCIMSIStatus",(pciMSIControl&1U)?"enabled":preferMSI?"disabled":"not-present"));
            if(preferMSI)assert(count("Ath9kFamilyPCIMSIControl")==pciMSIControl);
        }
    }
    void postRX(const uint8_t *data,size_t n,bool aggregate=false,bool moreAggregate=false,bool continuation=false) {
        const auto slot=edma?rxIndex%128+16:rxIndex;
        auto *buffer=deviceRXBytes()+kRXBuffers+slot*kBufferBytes;
        std::memcpy(buffer+(edma?48:0),data,n);
        familyFixtureRX(edma?buffer:deviceRXBytes()+slot*kDescriptorBytes,uint16_t(n+(continuation?0:4)),aggregate,moreAggregate);
        if(continuation)familyFixtureRXMore(edma?buffer:deviceRXBytes()+slot*kDescriptorBytes);
        ++rxIndex;
    }
    void receive(const uint8_t *data,size_t n,bool aggregate=false,bool moreAggregate=false) {
        postRX(data,n,aggregate,moreAggregate);
        tick();
    }
    void finishTX(bool ack=true,unsigned advance=20) {
        auto *state=deviceRXBytes()+(edma?kStatusRing+txStatus*AthFamilyTxStatusBytes:kTXDescriptor);
        familyFixtureTX(state,ack);
        if(edma)txStatus=(txStatus+1)%AthFamilyTxStatusCount;
        tick(advance);
    }
    size_t htElements(uint8_t *out,uint8_t protection=0) const {
        uint8_t parameters[]={221,24,0,0x50,0xf2,2,1,1,0,0,
            3,0xa4,0,0, 0x23,0xa4,0,0, 0x43,0xa4,0,0, 0x63,0xa4,0,0};
        if(powerAP)parameters[8]|=0x80;
        Station::put16(parameters+12,peerBETxop);
        std::memcpy(out,parameters,sizeof(parameters));
        auto *ht=out+sizeof(parameters);
        std::memset(ht,0,52);
        ht[0]=45;ht[1]=26;ht[2]=0x0c;ht[3]=peerRXSTBC?1:0;ht[4]=peerAMPDU;
        Station::put16(ht+5,peerMCS);
        ht[28]=61;ht[29]=22;ht[30]=uint8_t(reply.channel);ht[32]=protection;
        if(announceWide){ht[2]|=0x62;ht[31]=5;}
        return sizeof(parameters)+52;
    }
    uint8_t testDbm=0;
    void postBeacon(bool secure,bool ht=false,bool mixed=false,uint8_t protection=0,bool erp=false,
                    uint8_t switchTo=0,uint8_t advertisedChannel=0,const uint8_t *source=v_ap) {
        uint8_t frame[192]={0x80,0};
        std::memset(frame+4,255,6);std::memcpy(frame+10,source,6);std::memcpy(frame+16,source,6);
        frame[32]=100;frame[34]=secure?0x31:0x21;frame[35]=4;
        const uint8_t ies[]={0,3,'A','P','1',1,2,0x82,0x8c,3,1,1};
        const uint8_t ies5[]={0,3,'A','P','1',1,3,0x8c,0x98,0xb0};
        const bool band5=reply.channel>13;
        const size_t count=band5?sizeof(ies5):sizeof(ies);
        std::memcpy(frame+36,band5?ies5:ies,count);
        size_t bytes=36+count;
        if(!band5)frame[bytes-1]=advertisedChannel?advertisedChannel:uint8_t(reply.channel);
        if(secure){
            const auto length=mixed?sizeof(mixed_rsn):sizeof(v_rsn);
            std::memcpy(frame+bytes,mixed?mixed_rsn:v_rsn,length);
            bytes+=length;
        }
        if(ht)bytes+=htElements(frame+bytes,protection);
        if(testDbm){
            const uint8_t limits[]={7,6,'B','R',' ',1,11,testDbm};
            std::memcpy(frame+bytes,limits,sizeof(limits));bytes+=sizeof(limits);
        }
        if(powerAP){
            const uint8_t tim[]={5,4,1,2,0,0};
            std::memcpy(frame+bytes,tim,6);bytes+=6;
        }
        if(erp){frame[bytes++]=42;frame[bytes++]=1;frame[bytes++]=2;}
        if(switchTo){
            const uint8_t csa[]={37,3,1,switchTo,0};
            std::memcpy(frame+bytes,csa,sizeof(csa));bytes+=sizeof(csa);
        }
        postRX(frame,bytes);
    }
    void beacon(bool secure,bool ht=false,bool mixed=false,uint8_t protection=0,bool erp=false,
                uint8_t switchTo=0,uint8_t advertisedChannel=0) {
        postBeacon(secure,ht,mixed,protection,erp,switchTo,advertisedChannel);
        tick();
    }
    void scanToCompletion(bool active) {
        req.channel=0;
        req.flags=active?uint32_t(Ath9kScanActive):0U;
        req.ssidLength=0;
        assert(device.controlRequest(Ath9kScan,req,reply)==kIOReturnSuccess);
        const auto channels=reply.rxChannelMask;
        const auto serial=reply.scanSerial;
        assert(channels&&(channels&(channels-1)));
        tick();
        unsigned found=0;
        for(unsigned channel=1;channel<=13;++channel){
            const auto bit=1U<<(channel-1);
            if(!(channels&bit))continue;
            assert(reply.scanning&&reply.channel==channel);
            rxIndex=txStatus=0;
            const bool probed=active&&(reply.txChannelMask&bit);
            if(probed){
                for(unsigned i=0;i<10&&!deviceRXBytes()[kTXBuffer];++i)tick();
                assert(deviceRXBytes()[kTXBuffer]==0x40);
                finishTX(false);
            }
            const uint8_t ies[]={0,3,'A','P','1',1,2,0x82,0x8c,3,1,uint8_t(channel)};
            uint8_t frame[36+sizeof(ies)]={0x80,0};
            std::memset(frame+4,255,6);
            std::memcpy(frame+16,v_ap,6);
            frame[21]=uint8_t(channel);
            frame[32]=100;frame[34]=0x21;frame[35]=4;
            std::memcpy(frame+36,ies,sizeof(ies));
            // Deliver the DMA completions just before the dwell timer, above the normal RX budget.
            for(unsigned i=0;i<32;++i)postRX(frame,sizeof(frame));
            frame[20]^=1;
            if(probed){frame[0]=0x50;std::memcpy(frame+4,v_sta,6);}
            std::memcpy(frame+10,frame+16,6);
            postRX(frame,sizeof(frame));
            tick(kDwellMs);
            found+=2;
            assert(reply.networkCount==found);
            assert(reply.networks[found-2].channel==channel&&reply.networks[found-1].channel==channel);
        }
        assert(reply.phase==Ath9kIdle&&!reply.scanning&&reply.scanSerial==serial+1&&!(pciCommand&4));
        const auto *requested=OSDynamicCast(OSNumber,device.getProperty("Ath9kFamilyScanRequestedMask"));
        const auto *completed=OSDynamicCast(OSNumber,device.getProperty("Ath9kFamilyScanCompletedMask"));
        const auto *networks=OSDynamicCast(OSNumber,device.getProperty("Ath9kFamilyBSSCount"));
        assert(requested&&requested->unsigned32BitValue()==channels);
        assert(completed&&completed->unsigned32BitValue()==channels);
        assert(networks&&networks->unsigned32BitValue()==found);
    }
    void connect(bool secure,bool ht=false,bool mixed=false,bool wide=false,bool fallback=false,unsigned extra=0) {
        req.channel=primary;req.powerLimitTwiceDb=20;
        req.security=secure?Ath9kWPA2PSK:Ath9kOpen;
        req.ssidLength=3;std::memcpy(req.ssid,"AP1",3);std::memcpy(req.bssid,v_ap,6);
        std::memset(req.pmk,0,sizeof(req.pmk));
        if(secure)std::memcpy(req.pmk,v_pmk,sizeof(v_pmk));
        req.flags=Ath9kPowerSave|Ath9kHT20;
        if(!powerAP)assert(device.controlRequest(Ath9kConnect,req,reply)==kIOReturnUnsupported&&!(pciCommand&4));
        req.flags=Ath9kAutoReconnect|(ht?uint32_t(Ath9kHT20):0U)|(wide?uint32_t(Ath9kHT40Plus):0U);
        req.flags|=extra;
        announceWide=wide&&!fallback;
        assert(device.controlRequest(Ath9kConnect,req,reply)==kIOReturnSuccess);
        completeAssociation(secure,ht,mixed,fallback);
        if(fallback){tick();completeAssociation(secure,ht,mixed);}
    }
    void prime9287RX(){
        if(!Ath9k::ar9287Station(device._chip))return;
        tick();
        assert(!reply.iqValid&&reply.phase==Ath9kConnecting);
        rxIndex=txStatus=0;
        beacon(true,true);
        assert(!reply.iqValid&&deviceRXBytes()[kTXBuffer]==0);
    }
    void completeAssociation(bool secure,bool ht,bool mixed,bool fallback=false,bool held=false) {
        prime9287RX();
        for(unsigned i=0;i<240&&!reply.iqValid&&reply.phase!=Ath9kRadioError;++i)tick();
        if(!reply.iqValid||reply.phase!=Ath9kConnecting||link!=held||!(pciCommand&4))
            fprintf(stderr,"PCI 168c:%04x channel %u association: phase %s, error %s, reset errno %llu\n",
                device._chip->deviceID,req.channel,reply.phaseName,reply.lastError,
                (unsigned long long)count("Ath9kFamilyHALResetErrno"));
        assert(reply.iqValid&&reply.phase==Ath9kConnecting&&link==held&&(pciCommand&4));
        if(!Ath9k::ar9287Station(device._chip))rxIndex=txStatus=0;
        exchangeAssociation(secure,ht,mixed,fallback,held);
    }
    void exchangeAssociation(bool secure,bool ht,bool mixed=false,bool fallback=false,bool held=false) {
        beacon(secure,ht,mixed);
        if(Ath9kChannelIsDFS(primary))tick();
        finishAssociation(secure,ht,mixed,fallback,held);
    }
    void finishAssociation(bool secure,bool ht,bool mixed=false,bool fallback=false,bool held=false) {
        assert(deviceRXBytes()[kTXBuffer]==0xb0);
        finishTX();
        uint8_t response[108]={0xb0,0};
        std::memcpy(response+4,v_sta,6);std::memcpy(response+10,v_ap,6);std::memcpy(response+16,v_ap,6);
        response[26]=2;
        receive(response,30);
        assert(deviceRXBytes()[kTXBuffer]==0);
        if(ht&&device._chip->deviceID==0x0023&&count("Ath9kFamilyRXChainMask")==7){
            const uint8_t *frame=deviceRXBytes()+kTXBuffer;
            bool asymHT=false;
            for(unsigned pos=28;pos+28<=160;pos+=2U+frame[pos+1]){
                if(frame[pos]==45&&frame[pos+1]==26){
                    assert(frame[pos+5]==255&&frame[pos+6]==255&&frame[pos+17]==3);
                    asymHT=true;break;
                }
            }
            assert(asymHT);
        }
        if(mixed){
            const auto *assoc=deviceRXBytes()+kTXBuffer;
            const size_t rsnOffset=28+2+req.ssidLength+4;
            assert(assoc[rsnOffset]==48&&assoc[rsnOffset+7]==2&&assoc[rsnOffset+13]==4&&assoc[rsnOffset+19]==2);
        }
        finishTX();
        response[0]=0x10;response[24]=1;response[26]=0;response[28]=7;response[29]=0xc0;
        receive(response,30+(ht?htElements(response+30):0U));
        assert(bool(reply.linkUp)==(!secure&&!fallback)&&link==(held||(!secure&&!fallback)));
    }
    static size_t wrap(const uint8_t *ether,size_t n,uint8_t *raw,uint16_t seq) {
        std::memset(raw,0,2048);raw[0]=8;raw[1]=2;
        std::memcpy(raw+4,v_sta,6);std::memcpy(raw+10,v_ap,6);std::memcpy(raw+16,ether+6,6);
        Ath9k::Station::put16(raw+22,seq<<4);
        const uint8_t llc[]={0xaa,0xaa,3,0,0,0};
        std::memcpy(raw+24,llc,6);std::memcpy(raw+30,ether+12,n-12);return n+18;
    }
    void authorizeWPA2(bool mixed=false) {
        uint8_t raw[2048];
        size_t n=wrap(v_m1,sizeof(v_m1),raw,1);
        receive(raw,n);
        assert(!link);
        if(mixed)assert(std::memcmp(deviceRXBytes()+kTXBuffer+32,mixed_m2+14,sizeof(mixed_m2)-14)==0);
        n=mixed?wrap(mixed_m3,sizeof(mixed_m3),raw,2):wrap(v_m3,sizeof(v_m3),raw,2);
        receive(raw,n);
        assert(!link);
        finishTX(); // M2 ACK cannot authorize.
        assert(!link&&std::memcmp(deviceRXBytes()+kTXBuffer+32,v_m4+14,sizeof(v_m4)-14)==0);
        finishTX(false);
        assert(!link);
        n=mixed?wrap(mixed_m3,sizeof(mixed_m3),raw,3):wrap(v_retry,sizeof(v_retry),raw,3);
        receive(raw,n);
        finishTX();
        assert(link&&reply.linkUp&&reply.phase==Ath9kConnected);
    }
    void mixedWPA2() {
        assert(device.controlRequest(Ath9kScan,req,reply)==kIOReturnSuccess);
        tick();
        beacon(true,true,true);
        assert(reply.networkCount==1&&reply.networks[0].security==Ath9kWPA2PSK);
        assert((reply.networks[0].flags&Ath9kBSSRSNGroupTKIP)&&(reply.networks[0].flags&Ath9kBSSRSNPairwiseCCMP));
        assert(device.controlRequest(Ath9kCancelScan,req,reply)==kIOReturnSuccess);
        connect(true,true,true);
        receive(mixed_group_data,sizeof(mixed_group_data));
        assert(!link&&delivered==0);
        authorizeWPA2(true);
        receive(mixed_before_rsc,sizeof(mixed_before_rsc));
        assert(delivered==0);
        receive(mixed_group_data,sizeof(mixed_group_data));
        assert(delivered==1&&deliveredOrder[0]==0x31);
        receive(mixed_group_data,sizeof(mixed_group_data));
        assert(delivered==1);
        tick(1000);
        assert(static_cast<OSString *>(properties["Ath9kFamilyGroupCipher"])->isEqualTo("tkip"));

        Ath9k::CCMP::State ap;ap.pairwise.install(v_ptk+32);
        uint8_t packet[64]={},raw[2048],encrypted[2048];
        std::memcpy(packet,v_sta,6);std::memcpy(packet+6,v_ap,6);packet[12]=8;packet[14]=0x41;
        auto n=wrap(packet,sizeof(packet),raw,4);
        const auto secured=Ath9k::CCMP::encrypt(ap,raw,n,encrypted,sizeof(encrypted));
        assert(secured);
        receive(encrypted,secured);
        assert(delivered==2&&deliveredOrder[1]==0x41);
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);
        assert(device.networkOutput(packet,sizeof(packet))&&(deviceRXBytes()[kTXBuffer+1]&0x40U));
        finishTX();

        n=wrap(mixed_group1,sizeof(mixed_group1),raw,5);
        receive(raw,n);
        assert(link&&std::memcmp(deviceRXBytes()+kTXBuffer+32,mixed_group2+14,sizeof(mixed_group2)-14)==0);
        finishTX();
        uint8_t padded[sizeof(mixed_rekey_data)+2]={};
        std::memcpy(padded,mixed_rekey_data,26);
        std::memcpy(padded+28,mixed_rekey_data+26,sizeof(mixed_rekey_data)-26);
        receive(padded,sizeof(padded));
        assert(delivered==3&&deliveredOrder[2]==0x32);
        n=wrap(mixed_group_retry,sizeof(mixed_group_retry),raw,6);
        receive(raw,n);
        finishTX();
        receive(padded,sizeof(padded));
        assert(delivered==3&&link);

        receive(mixed_bad_mic1,sizeof(mixed_bad_mic1));
        assert(link&&delivered==3);
        const size_t reportLength=24+8+99+16;
        n=Ath9k::CCMP::decrypt(ap,deviceRXBytes()+kTXBuffer,reportLength,raw,sizeof(raw));
        assert(n==24+8+99&&AthSecurity::be16(raw+37)==0x0f02);
        finishTX();
        receive(mixed_bad_mic1,sizeof(mixed_bad_mic1));
        assert(link); // The repeated DMA frame cannot count as a second MIC failure.
        receive(mixed_bad_mic2,sizeof(mixed_bad_mic2));
        assert(!link);
        n=Ath9k::CCMP::decrypt(ap,deviceRXBytes()+kTXBuffer,reportLength,raw,sizeof(raw));
        assert(n==24+8+99&&AthSecurity::be16(raw+37)==0x0f02&&AthSecurity::be64(raw+41)==1);
        finishTX();
        assert(deviceRXBytes()[kTXBuffer]==0xc0&&deviceRXBytes()[kTXBuffer+24]==14);
        finishTX();
        assert(reply.phase==Ath9kIdle&&!(pciCommand&4));
        const auto *frames=OSDynamicCast(OSNumber,device.getProperty("Ath9kFamilyTKIPGroupRX"));
        const auto *errors=OSDynamicCast(OSNumber,device.getProperty("Ath9kFamilyTKIPMICFailures"));
        assert(frames&&frames->unsigned32BitValue()==2&&errors&&errors->unsigned32BitValue()==2);

        assert(device.controlRequest(Ath9kConnect,req,reply)==kIOReturnSuccess);
        for(unsigned i=0;i<20&&!reply.iqValid;++i)tick();
        assert(reply.iqValid);
        rxIndex=txStatus=0;
        beacon(true,true,true);
        assert(reply.phase==Ath9kRadioError&&!std::strcmp(reply.lastError,"family-tkip-countermeasures")&&!(pciCommand&4));
        nowMs+=kTKIPWindowMs;
        connect(true,true,true);
        authorizeWPA2(true);
        disconnect();
    }
    void recoverPolledIRQ() {
        const bool ar9485=startupDevice==0x0032;
        const char *mode=ar9485?"polling-ar9485":"polling-after-no-interrupts";
        connect(true,true,true);
        authorizeWPA2(true);
        receive(mixed_group_data,sizeof(mixed_group_data));
        assert(link&&delivered==1);
        tick(1000);
        assert(stateIs("Ath9kFamilyIRQMode",mode));
        const auto generation=reply.generation;
        auto *const mapped=deviceRXBytes();

        familyFixtureIRQReadInvalid(1);
        tick(1000);
        assert(link&&reply.generation==generation&&deviceRXBytes()==mapped&&(pciCommand&4));
        assert(count("Ath9kFamilyIRQReadRetries")==1&&count("Ath9kFamilyIRQFaults")==0);
        assert(!familyFixtureHostResetsWithBME());

        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        assert(device.networkOutput(packet,sizeof(packet))&&(deviceRXBytes()[kTXBuffer+1]&0x40U));
        const uint32_t syncCause=ar9485?0x40U:0x1000U;
        familyFixtureIRQRise(syncCause);
        tick();
        assert(!link&&reply.phase==Ath9kPreparing&&reply.ssidLength==3&&!(pciCommand&4));
        assert(stateIs("Ath9kRecoveryState","family-irq-reconnecting"));
        assert(stateIs("Ath9kFamilyIRQLastFault",ar9485?"family-pci-parity":"family-pcie-completion-timeout"));
        assert(count("Ath9kFamilyIRQLastSyncCause")==syncCause&&count("Ath9kFamilyIRQRecoveryAttempts")==1);
        assert(properties["Ath9kFamilyIRQLastFaultPolling"]==kOSBooleanTrue);
        assert(properties["Ath9kFamilyIRQLastFaultIRQEnabled"]==kOSBooleanFalse);
        assert(deviceRXBytes()==mapped&&!unmaps&&!frees&&!familyFixtureHostResetsWithBME());
        assert(!device.networkOutput(packet,sizeof(packet)));

        completeAssociation(true,true,true);
        assert(!link&&reply.generation>generation&&deviceRXBytes()==mapped);
        authorizeWPA2(true);
        receive(mixed_group_data,sizeof(mixed_group_data));
        assert(link&&delivered==2);
        assert(stateIs("Ath9kRecoveryState","family-irq-recovered")&&count("Ath9kFamilyIRQRecoveries")==1);
        assert(stateIs("Ath9kFamilyIRQMode",mode));
        assert(properties["Ath9kFamilyIRQEnabled"]==kOSBooleanFalse);
        assert(count("Ath9kFamilyIRQLastSyncCause")==syncCause);

        constexpr uint32_t hostFatal=0x20;
        familyFixtureIRQRise(hostFatal);
        tick();
        assert(!link&&reply.phase==Ath9kRadioError&&!std::strcmp(reply.lastError,"family-pci-host-fatal"));
        assert(!(pciCommand&4)&&timerDeadlines.empty());
        assert(stateIs("Ath9kRecoveryState","family-stopped-after-error"));
        assert(count("Ath9kFamilyIRQLastSyncCause")==hostFatal&&count("Ath9kFamilyIRQRecoveryAttempts")==1);
        connect(false);
        disconnect();
    }
    void exercisePCIMSIGuard() {
        const auto attempts=busMasterEnables;
        pciMSIControl=0x0081;
        assert(device.controlRequest(Ath9kScan,req,reply)==kIOReturnSuccess);
        tick();
        assert(reply.phase==Ath9kRadioError&&!std::strcmp(reply.lastError,"family-pci-msi-enabled"));
        assert(stateIs("Ath9kFamilyPCIMSIStatus","enabled")&&count("Ath9kFamilyPCIMSIControl")==0x0081);
        assert(count("Ath9kFamilyHALResetErrno")==0&&count("Ath9kFamilyHALResetChannel")==1);
        assert(busMasterEnables==attempts&&!(pciCommand&4)&&timerDeadlines.empty());

        pciMSIControl=0xffff;
        assert(device.controlRequest(Ath9kScan,req,reply)==kIOReturnSuccess);
        tick();
        assert(reply.phase==Ath9kRadioError&&!std::strcmp(reply.lastError,"family-pci-msi-unreadable"));
        assert(stateIs("Ath9kFamilyPCIMSIStatus","unreadable"));
        assert(busMasterEnables==attempts&&!(pciCommand&4)&&timerDeadlines.empty());

        pciMSIControl=0x0080;
        scanToCompletion(true);
        assert(count("Ath9kFamilyIRQFaults")==0);
    }
    void runtimeNoiseFloor() {
        connect(true,true,true);
        authorizeWPA2(true);
        const auto generation=reply.generation;
        auto *const mapped=deviceRXBytes();
        auto beginHeldLoad=[&]{
            const auto currentGeneration=reply.generation;
            const auto before=familyFixtureNFLoadReads();
            familyFixtureHoldNFLoad(true);
            for(unsigned i=0;i<1600&&familyFixtureNFLoadReads()==before;++i){
                if(i%50==0)beacon(true,true,true);
                else tick();
                assert(link&&reply.iqValid&&reply.generation==currentGeneration&&deviceRXBytes()==mapped&&(pciCommand&4));
            }
            assert(familyFixtureNFLoadReads()>before&&familyFixtureNFLoadReads()<before+10);
        };
        beginHeldLoad();
        receive(mixed_group_data,sizeof(mixed_group_data));
        assert(link&&delivered==1);
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        assert(device.networkOutput(packet,sizeof(packet)));
        finishTX(true,1);
        tick(620);  // One slow load gets a grace period with DMA and association intact.
        assert(link&&reply.iqValid&&reply.generation==generation);
        familyFixtureHoldNFLoad(false);
        tick(5);
        tick(1000);
        assert(link&&reply.generation==generation&&stateIs("Ath9kFamilyNFState","completed"));
        assert(count("Ath9kFamilyNFLoadStarts")==1&&count("Ath9kFamilyNFLoadCompletions")==1);
        assert(count("Ath9kFamilyNFLoadDeferrals")==1&&count("Ath9kFamilyNFLoadLateCompletions")==1);
        assert(count("Ath9kFamilyNFLastLoadDurationMs")>=620);
        assert(count("Ath9kFamilyNFLoadTimeouts")==0&&count("Ath9kFamilyCalibrationRecoveryAttempts")==0);
        assert(count("Ath9kStationEthernetRXBytes")==sizeof(packet)&&count("Ath9kStationEthernetTXBytes")==sizeof(packet));

        beginHeldLoad();
        assert(device.networkOutput(packet,sizeof(packet)));
        tick(501);
        assert(link&&reply.iqValid&&reply.generation==generation&&(pciCommand&4U));
        tick(1500);
        assert(!link&&!reply.iqValid&&reply.phase==Ath9kPreparing&&reply.ssidLength==3&&!(pciCommand&4));
        assert(stateIs("Ath9kFamilyNFLastFailure","load-timeout"));
        assert(stateIs("Ath9kRecoveryState","family-calibration-reconnecting"));
        assert(count("Ath9kFamilyNFLoadStarts")==2&&count("Ath9kFamilyNFLoadTimeouts")==1);
        assert(count("Ath9kFamilyNFLastTimeoutGeneration")==generation&&count("Ath9kFamilyNFLastTimeoutDurationMs")>=2000);
        assert(count("Ath9kFamilyNFLastTimeoutUptimeMs")==nowMs&&count("Ath9kFamilyNFLastTimeoutAGC"));
        assert(count("Ath9kFamilyCalibrationRecoveryAttempts")==1&&count("Ath9kFamilyIRQFaults")==0);
        assert(deviceRXBytes()==mapped&&!unmaps&&!frees&&!familyFixtureHostResetsWithBME());
        assert(!device.networkOutput(packet,sizeof(packet)));
        familyFixtureHoldNFLoad(false);
        completeAssociation(true,true,true);
        assert(!link&&reply.generation>generation&&deviceRXBytes()==mapped);
        authorizeWPA2(true);
        receive(mixed_group_data,sizeof(mixed_group_data));
        assert(link&&delivered==2&&count("Ath9kFamilyCalibrationRecoveries")==1);
        assert(count("Ath9kFamilyCalibrationLastRecoveryDurationMs")>0);
        assert(stateIs("Ath9kRecoveryState","family-calibration-recovered"));

        beginHeldLoad();
        tick(2001);
        assert(!link&&reply.phase==Ath9kRadioError&&!std::strcmp(reply.lastError,"family-nf-load-timeout"));
        assert(count("Ath9kFamilyNFLoadTimeouts")==2&&count("Ath9kFamilyCalibrationRecoveryAttempts")==1);
        assert(!(pciCommand&4)&&timerDeadlines.empty()&&stateIs("Ath9kRecoveryState","family-stopped-after-error"));
        assert(!familyFixtureHostResetsWithBME()&&!unmaps&&!frees);
    }
    void protectedHTTraffic() {
        connect(true,true,true);
        authorizeWPA2(true);
        beacon(true,true,true,3,true);
        assert(timerDeadlines.size()==1&&timerDeadlines.begin()->second==nowMs+20);
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        assert(device.networkOutput(packet,sizeof(packet)));
        const auto *descriptor=deviceRXBytes()+kTXDescriptor;
        assert(familyFixtureTXRate(descriptor)==0x80&&familyFixtureTXCTS(descriptor,0x1b,1));
        assert(timerDeadlines.begin()->second==nowMs+1);
        const auto deadline=timerDeadlines.begin()->second;
        assert(device.networkOutput(packet,sizeof(packet)));
        assert(timerDeadlines.begin()->second==deadline);
        finishTX(true,1);
        assert(familyFixtureTXRate(descriptor)==0x80&&familyFixtureTXCTS(descriptor,0x1b,1));
        finishTX(true,1);
        assert(timerDeadlines.begin()->second==nowMs+1);
        tick(120);
        assert(timerDeadlines.begin()->second==nowMs+20);

        beacon(true,true,true,2);
        assert(device.networkOutput(packet,sizeof(packet)));
        assert((familyFixtureTXRate(descriptor)&0x80U)&&familyFixtureTXCTS(descriptor,0,0));
        finishTX(true,1);
        tick(120);
        receive(mixed_group_data,sizeof(mixed_group_data));
        assert(timerDeadlines.begin()->second==nowMs+1);
        tick(1000);
        assert(count("Ath9kFamilyHTTXFrames")==3&&count("Ath9kFamilyTXCTSFrames")==2);
        assert(count("Ath9kFamilyTrafficPollArms")>=5&&count("Ath9kFamilyTXRateKbps")>=6500);
        assert(count("Ath9kFamilyIRQFaults")==0&&
            stateIs("Ath9kFamilyIRQMode",startupDevice==0x0036?"polling-ar9565":"polling-ar9485"));
        disconnect();
    }
    void edmaQueuesAndStall() {
        const auto *path=device.getProperty("Ath9kNativeRX");
        assert(path==kOSBooleanFalse);
        connect(false,true);
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        for(unsigned i=0;i<4;++i)assert(device.networkOutput(packet,sizeof(packet)));
        assert(familyFixtureTXDepth(0)==4);
        packet[14]=0x45;packet[15]=46U<<2;
        assert(device.networkOutput(packet,sizeof(packet)));
        assert(familyFixtureTXDepth(3)==1);
        const auto voiceCompleted=count("Ath9kFamilyTXCompletedVO");
        auto *status=deviceRXBytes()+kStatusRing+txStatus*AthFamilyTxStatusBytes;
        familyFixtureTXOutcome(status,1U,3);
        txStatus=(txStatus+1)%AthFamilyTxStatusCount;
        finishTX();
        assert(familyFixtureTXDepth(0)==3&&!familyFixtureTXDepth(3));
        status=deviceRXBytes()+kStatusRing+txStatus*AthFamilyTxStatusBytes;
        familyFixtureTXOutcome(status,4U,0); // FIFO underrun without a radio miss.
        txStatus=(txStatus+1)%AthFamilyTxStatusCount;
        tick(1000);
        assert(link&&count("Ath9kFamilyTXCompletedVO")==voiceCompleted+1);
        assert(count("Ath9kFamilyTXInFlightPeak")>=5&&count("Ath9kFamilyTXUnderruns")==1);
        assert(!count("Ath9kFamilyTXNoACKs")&&count("Ath9kFamilyTXTransportErrors")==1);
        for(unsigned i=0;i<2;++i)finishTX();
        packet[14]=packet[15]=0;
        for(unsigned i=0;i<66;++i){
            assert(device.networkOutput(packet,sizeof(packet)));
            finishTX(true,1);
        }
        beacon(false,true);
        const auto generation=reply.generation;
        assert(device.networkOutput(packet,sizeof(packet))&&familyFixtureTXDepth(0)==1);
        tick(unsigned(kTXStallMs)+1);
        assert(!link&&count("Ath9kFamilyTXTimeouts")==1&&count("Ath9kFamilyTXRecoveryAttempts")==1);
        assert(count("Ath9kFamilyTraceCaptures")==1&&stateIs("Ath9kFamilyTraceReason","family-tx-no-progress"));
        assert(device.getProperty("Ath9kFamilyTraceFrozen"));
        assert(!(pciCommand&4)&&!familyFixtureHostResetsWithBME());
        completeAssociation(false,true,false);
        assert(link&&reply.generation!=generation&&count("Ath9kFamilyTXRecoveries")==1);
        disconnect();
    }
    void acquireTXStatus()
    {
        connect(false,true);
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        assert(device.networkOutput(packet,sizeof(packet))&&familyFixtureTXDepth(0)==1);
        const auto generation=reply.generation;
        static UInt64 entry;
        static uint32_t savedWord;
        entry=kStatusRing+txStatus*AthFamilyTxStatusBytes;
        auto *record=deviceRXBytes()+entry;

        // Complete TX just after the poll read an unpublished DONE word.
        // That poll must leave both the entry and the TX buffer untouched.
        dmaReadObserver=[](UInt64 at,UInt64 length){
            assert(at!=entry);
            if(at!=entry+AthFamilyTxDoneOffset)return;
            assert(length==sizeof(uint32_t));
            familyFixtureTX(deviceRXBytes()+entry,true);
            dmaReadObserver=nullptr;
        };
        tick(1000);
        assert(!dmaReadObserver&&link&&reply.generation==generation);
        assert(count("Ath9kFamilyTXInFlight")==1&&!familyFixtureTXDepth(0));
        txStatus=(txStatus+1)%AthFamilyTxStatusCount;
        tick(1000);
        assert(!count("Ath9kFamilyTXInFlight")&&!count("Ath9kFamilyTXStatusReadRetries"));

        beacon(false,true); // Keep the radio active during the long synthetic TX-only test.
        // A single stale header after DONE must be reread at this index.
        assert(device.networkOutput(packet,sizeof(packet)));
        entry=kStatusRing+txStatus*AthFamilyTxStatusBytes;
        record=deviceRXBytes()+entry;
        familyFixtureTX(record,true);
        std::memcpy(&savedWord,record,sizeof(savedWord));
        std::memset(record,0,sizeof(savedWord));
        dmaReadObserver=[](UInt64 at,UInt64 length){
            if(at!=entry||length!=AthFamilyTxStatusBytes)return;
            std::memcpy(deviceRXBytes()+entry,&savedWord,sizeof(savedWord));
            dmaReadObserver=nullptr;
        };
        txStatus=(txStatus+1)%AthFamilyTxStatusCount;
        tick(1000);
        assert(!dmaReadObserver&&link&&reply.generation==generation&&!count("Ath9kFamilyTXInFlight"));
        assert(count("Ath9kFamilyTXStatusReadRetries")==1);

        // Change the status word between the DONE read and the body copy.
        // The invalid snapshot must never supply the Block Ack or rate data.
        assert(device.networkOutput(packet,sizeof(packet)));
        entry=kStatusRing+txStatus*AthFamilyTxStatusBytes;
        record=deviceRXBytes()+entry;
        familyFixtureTX(record,true);
        std::memcpy(&savedWord,record+AthFamilyTxDoneOffset,sizeof(savedWord));
        savedWord^=2U;
        dmaReadObserver=[](UInt64 at,UInt64 length){
            if(at!=entry+AthFamilyTxDoneOffset||length!=sizeof(savedWord))return;
            std::memcpy(deviceRXBytes()+at,&savedWord,sizeof(savedWord));
            dmaReadObserver=nullptr;
        };
        txStatus=(txStatus+1)%AthFamilyTxStatusCount;
        tick(1000);
        assert(!dmaReadObserver&&link&&reply.generation==generation&&!count("Ath9kFamilyTXInFlight"));
        assert(count("Ath9kFamilyTXStatusReadRetries")==2&&!count("Ath9kFamilyTXStatusInvalidRecords"));
        assert(!count("Ath9kFamilyDMARecoveryAttempts"));
        disconnect();
    }
    void recoverInvalidTXStatus()
    {
        connect(false,true);
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        assert(device.networkOutput(packet,sizeof(packet))&&familyFixtureTXDepth(0)==1);
        const auto generation=reply.generation;
        // A poisoned TX status discovered from the synchronous output path
        // must stop DMA before the same association is retried.
        auto corrupt=[&](bool poison){
            auto *p=deviceRXBytes()+kStatusRing+txStatus*AthFamilyTxStatusBytes;
            if(poison)std::memset(p,0xff,AthFamilyTxStatusBytes);
            else{
                familyFixtureTX(p,true);
                std::memset(p,0,sizeof(uint32_t));
            }
            assert(device.networkOutput(packet,sizeof(packet)));
            status();
            assert(stateIs("Ath9kFamilyLastDMAServiceFailure","family-tx-status-invalid"));
            assert(stateIs("Ath9kFamilyTXStatusFault",poison?"invalid-done-word":"invalid-vendor"));
            assert(count("Ath9kFamilyTXStatusFaultDone")== (poison?UINT32_MAX:1U));
            assert(count("Ath9kFamilyTXStatusFaultIndex")==txStatus);
            assert(properties["Ath9kFamilyTXStatusFaultRecordRead"]==(poison?kOSBooleanFalse:kOSBooleanTrue));
            assert(p[AthFamilyTxDoneOffset]==(poison?0xffU:1U));
            assert(!link&&!(pciCommand&4)&&!familyFixtureHostResetsWithBME());
            assert(properties["Ath9kStationLink"]==kOSBooleanFalse&&
                   properties["Ath9kFamilyDMAActive"]==kOSBooleanFalse);
        };
        corrupt(false);
        assert(stateIs("Ath9kRecoveryState","family-dma-reconnecting"));
        assert(count("Ath9kFamilyTXAggregateDepth")==1&&count("Ath9kFamilyTXAggregateDepthFallbacks")==1);
        assert(count("Ath9kFamilyTXStatusFaultGeneration")==generation);
        assert(count("Ath9kFamilyTXStatusInvalidRecords")==1);
        assert(count("Ath9kFamilyDMARecoveryAttempts")==1);
        completeAssociation(false,true,false);
        assert(link&&reply.generation!=generation&&count("Ath9kFamilyDMARecoveries")==1);
        assert(stateIs("Ath9kFamilyTXStatusFault","invalid-vendor"));
        assert(device.networkOutput(packet,sizeof(packet))&&familyFixtureTXDepth(0)==1);
        finishTX();
        assert(device.networkOutput(packet,sizeof(packet))&&familyFixtureTXDepth(0)==1);
        corrupt(true);
        assert(reply.phase==Ath9kRadioError&&stateIs("Ath9kRecoveryState","family-stopped-after-error"));
        assert(stateIs("Ath9kControlLastError","family-tx-status-invalid"));
        assert(count("Ath9kFamilyDMARecoveryAttempts")==1&&!count("Ath9kFamilyTXInFlight"));
        assert(count("Ath9kFamilyTXStatusInvalidRecords")==2);
        assert(count("Ath9kFamilyTXStatusReadRetries")==2*(kTXStatusReadAttempts-1));
    }
    void continuationAndWidth() {
        connect(false,true,false,true);
        uint8_t packet[64]={},raw[2048];
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;packet[14]=0x77;
        assert(device.networkOutput(packet,sizeof(packet)));
        finishTX();
        Ath9kLinkInfo info={};
        assert(device.familyLinkInfo(info)==0&&info.channelWidthMHz==40&&info.txRateKbps==15000);
        std::memcpy(packet,v_sta,6);std::memcpy(packet+6,v_ap,6);
        const auto length=wrap(packet,sizeof(packet),raw,4);
        postRX(raw,32,false,false,true);tick();
        assert(!delivered);
        postRX(raw+32,length-32);tick();
        assert(delivered==1&&deliveredOrder[0]==0x77);
        tick(1000);
        assert(count("Ath9kFamilyRXDMAAssembled")==1&&count("Ath9kFamilyANISamples")>=1);
        assert(properties["Ath9kFamilyANIBeaconRSSIValid"]==kOSBooleanTrue&&count("Ath9kFamilyANIBeaconRSSI")==40);
        announceWide=false;
        beacon(false,true);
        assert(reply.channel==1&&link);
        tick();
        assert(link&&!reply.linkUp&&reply.csaCount==0);
        resumeAfterCSA(false);
        assert(device.familyLinkInfo(info)==0&&info.channelWidthMHz==20);
        beacon(false,true,false,0,false,6);
        tick();
        assert(link&&!reply.linkUp&&reply.channel==6&&reply.csaCount==1);
        resumeAfterCSA(false);
        assert(count("Ath9kFamilyChannelSwitchPreserved")==1);
        assert(link&&device.familyLinkInfo(info)==0&&info.channel==6);
        disconnect();
        connect(false,true,false,true,true);
        assert(link&&device.familyLinkInfo(info)==0&&info.channelWidthMHz==20);
        disconnect();
    }
    void resumeAfterCSA(bool secure)
    {
        rxIndex=txStatus=0;
        for(unsigned i=0;i<20&&!reply.iqValid;++i)tick();
        assert(reply.iqValid&&link&&!reply.linkUp);
        beacon(secure,true);
        assert(link&&reply.linkUp&&reply.phase==Ath9kConnected);
    }
    void ht40Coexistence()
    {
        connect(false,true,false,true);
        uint8_t action[29]={0xd0,0};
        std::memcpy(action+4,v_sta,6);std::memcpy(action+10,v_ap,6);std::memcpy(action+16,v_ap,6);
        action[24]=4;action[26]=72;action[27]=1;action[28]=4;
        receive(action,sizeof(action));
        const auto *report=deviceRXBytes()+kTXBuffer;
        assert(report[0]==0xd0&&report[24]==4&&report[26]==72&&(report[28]&4U));
        finishTX();
        tick();
        assert(link&&!reply.linkUp);
        announceWide=false;
        resumeAfterCSA(false);
        Ath9kLinkInfo info={};
        assert(device.familyLinkInfo(info)==0&&info.channelWidthMHz==20);
        assert(count("Ath9kFamilyHT40CoexistenceReports")==1&&count("Ath9kFamilyHT40CoexistenceFallbacks")==1);
        disconnect();
    }
    void timedReceiveAndFlows()
    {
        connect(false,true);
        uint8_t wired[64]={},raw[2048];
        std::memcpy(wired,v_sta,6);std::memcpy(wired+6,v_ap,6);wired[12]=8;
        for(unsigned i=0;i<6;++i){
            const auto length=wrap(wired,sizeof(wired),raw,uint16_t(i+10));
            postRX(raw,length);
        }
        dmaReadObserver=[](UInt64 offset,UInt64){
            if(offset>=kRXBuffers&&(offset-kRXBuffers)%kBufferBytes==48U)++nowMs;
        };
        tick(1000);
        dmaReadObserver=nullptr;
        assert(delivered>0&&delivered<6&&count("Ath9kFamilyRXTimeBudgetHits"));
        tick(1000);
        assert(delivered==6&&count("Ath9kFamilyRXServiceMaxUs")>=2000&&count("Ath9kFamilyRXContinuationArms"));

        std::memcpy(wired,v_ap,6);std::memcpy(wired+6,v_sta,6);
        for(unsigned i=0;i<=AthFamilyTxDepth;++i)assert(device.networkOutput(wired,sizeof(wired)));
        assert(familyFixtureTXDepth(0)==AthFamilyTxDepth);
        wired[14]=0x45;wired[15]=46U<<2;
        assert(device.networkOutput(wired,sizeof(wired))&&familyFixtureTXDepth(3)==1);
        familyFixtureTXOutcome(deviceRXBytes()+kStatusRing+txStatus*AthFamilyTxStatusBytes,1U,3);
        txStatus=(txStatus+1)%AthFamilyTxStatusCount;
        tick();
        for(unsigned i=0;i<=AthFamilyTxDepth;++i)finishTX();
        tick(1000);
        assert(count("Ath9kFamilyTXFlowBypasses")==1);
        disconnect();
    }
    void measureNoiseTimeout()
    {
        connect(false,true);
        familyFixtureHoldNFMeasurement();
        postBeacon(false,true);
        tick(unsigned(kLongCalibrationMs));
        assert(link&&stateIs("Ath9kFamilyNFState","waiting-measurement"));
        tick(unsigned(kNFMeasurementTimeoutMs)-1);
        assert(link&&count("Ath9kFamilyNFMeasurementTimeouts")==0);
        tick(25);
        assert(!link&&stateIs("Ath9kFamilyNFLastFailure","measurement-timeout"));
        assert(count("Ath9kFamilyNFMeasurementTimeouts")==1&&count("Ath9kFamilyNFLoadTimeouts")==0);
        assert(!familyFixtureHostResetsWithBME());
        completeAssociation(false,true,false);
        assert(count("Ath9kFamilyCalibrationRecoveries")==1);
        disconnect();
    }
    void sharedIRQ()
    {
        connect(false,true);
        assert(lineSource&&lineFilter&&lineAction&&enabledSources[lineSource]&&!(pciMSIControl&1));
        assert(!lineFilter(&device,lineSource));
        familyFixtureIRQReadInvalid(1);
        assert(!lineFilter(&device,lineSource));
        familyFixtureIRQRise(0x2000U);
        assert(lineFilter(&device,lineSource));
        lineAction(&device,lineSource,1);
        tick(1000);
        assert(count("Ath9kFamilyIRQCalls")==1&&link);
        assert(count("Ath9kFamilyIRQHandledCallbacks")==1&&properties["Ath9kFamilyIRQDeliveryVerified"]==kOSBooleanTrue);
        postBeacon(false,true);
        tick(1000);
        assert(link&&stateIs("Ath9kFamilyIRQMode","polling-after-no-interrupts"));
        assert(!enabledSources[lineSource]&&!lineFilter(&device,lineSource));
        assert(count("Ath9kFamilyIRQFallbacks")==1&&properties["Ath9kFamilyIRQDeliveryVerified"]==kOSBooleanFalse);
        disconnect();
    }
    void hardwareCCMPRX()
    {
        connect(true,true);
        const auto generation=reply.generation;
        authorizeWPA2();
        tick(1000);
        assert(count("Ath9kFamilyRXCCMPTransactions")==1&&reply.generation==generation&&
            properties["Ath9kHardwareCCMPRXEnabled"]==kOSBooleanTrue);
        rxIndex=0;
        uint32_t pairwise=0;
        assert(familyFixtureRead(true,0x889c,&pairwise)&&(pairwise&0x8000U));
        uint8_t wired[64]={},raw[2048],image[160]={};
        std::memcpy(wired,v_sta,6);std::memcpy(wired+6,v_ap,6);wired[12]=8;wired[14]=0x5a;
        const auto n=wrap(wired,sizeof(wired),raw,8);
        Ath9k::CCMP::State ap;ap.installPairwise(v_ptk+32);
        const auto length=Ath9k::CCMP::hardwareFrame(ap,raw,n,image,sizeof(image))+8;
        assert(length==n+16);
        auto postDecrypted=[&](unsigned index,bool good){
            auto *descriptor=deviceRXBytes()+(edma?kRXBuffers+(rxIndex%128+16)*kBufferBytes:rxIndex*kDescriptorBytes);
            postRX(image,length);
            familyFixtureRXCCMP(descriptor,index,good);
            tick();
        };
        postDecrypted(4,true);
        tick(1000);
        assert(delivered==1&&deliveredOrder[0]==0x5a&&count("Ath9kHardwareCCMPRXFrames")==1);
        postDecrypted(4,true); // Authenticated by hardware, replayed in software.
        tick(1000);
        assert(delivered==1&&count("Ath9kHardwareCCMPRXRejected")==1);
        assert(Ath9k::CCMP::hardwareFrame(ap,raw,n,image,sizeof(image))+8==length);
        postDecrypted(4,false);
        assert(delivered==1);
        postDecrypted(4,true);
        assert(delivered==2);
        const auto sw=Ath9k::CCMP::encrypt(ap,raw,n,image,sizeof(image));
        receive(image,sw);
        tick(1000);
        assert(delivered==3&&count("Ath9kFamilyRXSoftwareCCMPCalls")>=1);
        disconnect();
        assert(familyFixtureRead(false,0x889c,&pairwise)&&!pairwise);
        assert(properties["Ath9kHardwareCCMPRXEnabled"]==kOSBooleanFalse);
    }
    void powerTransitions(unsigned size=0){
        powerAP=true;
        device.setProperty("Ath9kFamilyPowerSave",true);
        device.setProperty("Ath9kUAPSD",true);
        status();assert(reply.capabilities&Ath9kCapPowerSave);
        const bool ht=bool(reply.capabilities&Ath9kCapHT20);
        connect(false,ht,false,false,false,Ath9kPowerSave);
        postBeacon(false,ht);tick(250);
        const auto *wire=deviceRXBytes()+kTXBuffer;
        assert((wire[0]&0x4c)==0x48&&(wire[1]&0x10));
        finishTX(true,1);
        if(ht){
            assert(wire[0]==0xc8&&(wire[1]&0x10));
            finishTX(true,1);
            if(size){
                uint8_t eosp[86]={0xc8,0x02};
                std::memcpy(eosp+4,v_sta,6);
                std::memcpy(eosp+10,v_ap,6);
                std::memcpy(eosp+16,v_ap,6);
                eosp[24]=0x10;
                if(size==86){eosp[0]=0x88;eosp[28]=0xaa;eosp[29]=0xaa;eosp[30]=3;eosp[34]=8;}
                receive(eosp,size);
            }
            tick(45);
            if(size) {
                tick(1000);
                assert(count("Ath9kFamilyUAPSDEOSP")==1&&!count("Ath9kFamilyUAPSDTimeouts"));
                return;
            }
        }else tick(110);
        assert((wire[0]&0x4c)==0x48&&!(wire[1]&0x10));
        finishTX(true,1);tick(1000);
        assert(link&&count("Ath9kFamilyPowerEntries")==1&&count("Ath9kFamilyPowerExits")==1);
        if(ht)assert(count("Ath9kFamilyUAPSDTimeouts")==1&&count("Ath9kFamilyPowerDeferred")==1);
        disconnect();
    }
    void healthRecovery(bool hardware) {
        connect(false,true);
        const auto generation=reply.generation;
        const auto mapped=deviceRXBytes();
        tick(10);
        tick(1000);
        assert(link&&count("Ath9kFamilyHealthChecks")>=1);
        if(hardware){
            assert(familyFixtureWrite(true,0x806c,0x00702400));
            tick(1000);
            assert(familyFixtureWrite(false,0x806c,0));
        }else{
            uint8_t packet[64]={};
            std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
            assert(device.networkOutput(packet,sizeof(packet)));
            finishTX(true,1);
            tick(3001);
        }
        assert(!link&&reply.phase==Ath9kPreparing&&!(pciCommand&4));
        assert(deviceRXBytes()==mapped&&!familyFixtureHostResetsWithBME());
        assert(stateIs("Ath9kRecoveryState","family-health-reconnecting"));
        assert(stateIs("Ath9kFamilyLastHealthFault",hardware?"family-mac-hang":"family-rx-inactive"));
        assert(count("Ath9kFamilyHealthRecoveryAttempts")==1);
        completeAssociation(false,true,false);
        assert(link&&reply.generation>generation&&count("Ath9kFamilyHealthRecoveries")==1);
        disconnect();
    }
    void submitWindow(uint8_t (&packet)[128]) {
        const unsigned warmup=edma?8U:1U;
        for(unsigned i=0;i<warmup+64;++i){
            packet[14]=uint8_t(i);
            assert(device.networkOutput(packet,sizeof(packet)));
        }
        for(unsigned i=0;i<warmup;++i)finishTX(true,1);
        const auto *data=deviceRXBytes()+kTXBuffer;
        assert(data[0]==0xd0&&data[24]==3&&!data[25]);
        uint8_t response[33]={0xd0,0};
        std::memcpy(response+4,v_sta,6);std::memcpy(response+10,v_ap,6);std::memcpy(response+16,v_ap,6);
        response[24]=3;response[25]=1;response[26]=data[26];
        Station::put16(response+29,2|(64U<<6));receive(response,sizeof(response));
        finishTX(true,1);
    }
    enum class PairFault { TailOnly, AfterSingle, Invalid, SecondMissing };
    void adaptiveLegacyTX(PairFault fault) {
        peerMCS=1U<<7;peerAMPDU=3;
        connect(true,true);authorizeWPA2();
        uint8_t packet[128]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        const auto recover=[&](){
            assert(!link&&reply.phase==Ath9kPreparing&&!(pciCommand&4));
            assert(!familyFixtureHostResetsWithBME());
            completeAssociation(true,true,false);
            assert(!link&&!reply.linkUp&&!device.networkOutput(packet,sizeof(packet)));
            authorizeWPA2();
            assert(link&&!familyFixtureTXDepth(0));
        };
        const bool extra=fault==PairFault::AfterSingle;
        assert(properties["Ath9kFamilyTXLegacySingleBatch"]==kOSBooleanFalse);
        assert(count("Ath9kFamilyTXAggregateDepth")==2);
        if(extra){
            assert(device.networkOutput(packet,sizeof(packet)));
            tick(unsigned(kTXStallMs)+1);
            assert(properties["Ath9kFamilyTXStallLinked"]==kOSBooleanFalse);
            assert(!count("Ath9kFamilyTXAggregateDepthFallbacks"));
            recover();
            assert(count("Ath9kFamilyTXAggregateDepth")==2);
        }
        const auto before=reply.generation;
        submitWindow(packet);
        auto *desc=deviceRXBytes()+kTXDescriptor;
        auto *data=deviceRXBytes()+kTXBuffer;
        const auto seq=[&](unsigned index)->unsigned{return Station::le16(data+kBufferBytes*index+22)>>4;};
        assert(familyFixtureAggregate(desc,true)&&familyFixtureAggregate(desc+63*kDescriptorBytes,false));
        auto *last=desc+63*kDescriptorBytes;
        if(fault==PairFault::Invalid){
            std::memset(last+AthFamilyLegacyTxDoneOffset,0xff,4);
        }else if(fault==PairFault::SecondMissing){
            familyFixtureTXBA(desc+31*kDescriptorBytes,0,seq(0),0xffffffffU);
            assert(familyFixtureWrite(true,0x0840,0));
        }else familyFixtureTXBA(last,0,seq(32),0xffffffffU);
        tick(1);
        assert(link&&!count("Ath9kFamilyTXAggregateDepthFallbacks"));
        tick(unsigned(kTXStallMs)+1);
        assert(count("Ath9kFamilyTXStallGeneration")==before);
        assert(properties["Ath9kFamilyTXStallLinked"]==kOSBooleanTrue);
        assert(count("Ath9kFamilyTXStallChains")==unsigned(fault==PairFault::SecondMissing?1:2));
        assert(count("Ath9kFamilyTXLegacyDoubleBatches")==1);
        if(fault==PairFault::Invalid){
            assert(properties["Ath9kFamilyTXStallValid"]==kOSBooleanFalse);
            recover();
            assert(!count("Ath9kFamilyTXLegacyFallbackGeneration"));
            assert(count("Ath9kFamilyTXAggregateDepth")==2);
            disconnect();return;
        }
        assert(properties["Ath9kFamilyTXStallValid"]==kOSBooleanTrue);
        assert(properties["Ath9kFamilyTXStallDone"]==kOSBooleanFalse);
        assert(properties["Ath9kFamilyTXStallFinalDone"]==(fault==PairFault::SecondMissing?kOSBooleanFalse:kOSBooleanTrue));
        recover();
        assert(reply.generation!=before&&count("Ath9kFamilyTXLegacyFallbackGeneration")==before);
        assert(properties["Ath9kFamilyTXLegacySingleBatch"]==kOSBooleanTrue);
        assert(count("Ath9kFamilyTXAggregateDepth")==1&&count("Ath9kFamilyTXAggregateDepthFallbacks")==1);
        assert(count("Ath9kFamilyTXExtraRecoveryAttempts")==unsigned(extra));
        assert(count("Ath9kFamilyTXRecoveries")==1U+unsigned(extra));
        assert(!device.getProperty("Ath9kFamilyTXAMPDUDisabled")&&!device.getProperty("Ath9kFamilyTXSTBCDisabled"));
        // Fresh WPA2 session, TX BA still active, one published aggregate at a time.
        submitWindow(packet);
        const auto first=seq(0);
        for(unsigned i=0;i<2;++i){
            assert(familyFixtureTXDepth(0)==1&&familyFixtureAggregate(desc,true)&&(data[1]&0x40U));
            assert(seq(0)==((first+32*i)&4095U));
            familyFixtureTXBA(desc+31*kDescriptorBytes,0,seq(0),0xffffffffU);tick(1);
        }
        tick(1000);
        assert(link&&!familyFixtureTXDepth(0)&&count("Ath9kFamilyTXLegacyDoubleBatches")==1);
        if(extra){
            assert(device.networkOutput(packet,sizeof(packet)));
            tick(unsigned(kTXStallMs)+1);
            assert(!link&&!(pciCommand&4)&&reply.phase==Ath9kPreparing);
            assert(stateIs("Ath9kRecoveryState","family-recovery-wait"));
            assert(count("Ath9kFamilyTXRecoveryAttempts")==2&&count("Ath9kFamilyTXExtraRecoveryAttempts")==1);
            assert(properties["Ath9kFamilyTXStallLinked"]==kOSBooleanFalse);
            assert(count("Ath9kFamilyTXLegacyFallbackGeneration")==before);
            tick(1999);assert(!(pciCommand&4)&&!count("Ath9kFamilyDelayedAttempts"));
            tick(1);recover();assert(count("Ath9kFamilyDelayedAttempts")==1);
            assert(count("Ath9kFamilyTXAggregateDepth")==1);
            assert(device.networkOutput(packet,sizeof(packet)));tick(unsigned(kTXStallMs)+1);
            assert(!(pciCommand&4)&&stateIs("Ath9kRecoveryState","family-recovery-wait"));
            tick(7999);assert(!(pciCommand&4)&&count("Ath9kFamilyDelayedAttempts")==1);
            tick(1);recover();assert(count("Ath9kFamilyDelayedAttempts")==2);
            assert(device.networkOutput(packet,sizeof(packet)));tick(unsigned(kTXStallMs)+1);
            assert(reply.phase==Ath9kRadioError&&!(pciCommand&4)&&timerDeadlines.empty());
            connect(true,true);authorizeWPA2();
        }
        disconnect();
    }
    void fullWindowTX(bool stall=false) {
        peerMCS=1U<<7;peerAMPDU=3;
        const bool secure=stall&&peerRXSTBC;
        connect(secure,true);
        if(secure)authorizeWPA2();
        uint8_t packet[128]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        submitWindow(packet);
        const auto *data=deviceRXBytes()+kTXBuffer;
        auto *descriptors=deviceRXBytes()+kTXDescriptor;
        const auto seq=[&](unsigned index)->unsigned{return Station::le16(data+kBufferBytes*index+22)>>4;};
        assert(familyFixtureTXDepth(0)==(edma?2U:1U));
        assert(familyFixtureAggregate(descriptors,true));
        const bool serial=Ath9k::ar9287Station(device._chip);
        unsigned missing=0;
        if(serial){
            auto *tail=descriptors+31*kDescriptorBytes;
            assert(familyFixtureAggregate(tail,false));
            assert(!familyFixtureAggregate(descriptors+32*kDescriptorBytes,true));
            if(stall){
                const auto previous=reply.generation;
                const auto recover=[&](){
                    completeAssociation(secure,true,false);
                    if(secure){
                        assert(!link&&!reply.linkUp&&!device.networkOutput(packet,sizeof(packet)));
                        authorizeWPA2();
                    }
                };
                tick(unsigned(kTXStallMs)+1);
                assert(!link&&reply.phase==Ath9kPreparing&&!(pciCommand&4));
                assert(count("Ath9kFamilyTXStallGeneration")==previous);
                assert(count("Ath9kFamilyTXStallMembers")==32&&count("Ath9kFamilyTXStallBacklog")==32);
                assert(count("Ath9kFamilyTXStallAgeMs")>=kTXStallMs);
                assert(stateIs("Ath9kFamilyTXStallPosition","head"));
                assert(properties["Ath9kFamilyTXStallValid"]==kOSBooleanTrue);
                assert(properties["Ath9kFamilyTXStallDone"]==kOSBooleanFalse);
                assert(properties["Ath9kFamilyTXStallEnabled"]==kOSBooleanTrue);
                assert(properties["Ath9kFamilyTXAMPDUDisabled"]==kOSBooleanTrue);
                recover();
                assert(link&&reply.generation!=previous&&count("Ath9kFamilyTXRecoveries")==1);
                // The fallback keeps RX BA but stops requesting TX BA.
                // Drain a backlog without aggregating or emitting ADDBA.
                for(unsigned i=0;i<6;++i)assert(device.networkOutput(packet,sizeof(packet)));
                for(unsigned i=0;i<6;++i){
                    assert(familyFixtureTXDepth(0)==1&&data[0]==0x88);
                    assert(bool(data[1]&0x40U)==secure);
                    assert(!familyFixtureAggregate(descriptors,true));finishTX(true,1);
                }
                assert(!familyFixtureTXDepth(0));
                assert(device.networkOutput(packet,sizeof(packet)));
                tick(unsigned(kTXStallMs)+1);
                assert(!link&&!(pciCommand&4)&&count("Ath9kFamilyTXTimeouts")==2);
                assert(count("Ath9kFamilyTXStallMembers")==1);
                if(peerRXSTBC){
                    assert(count("Ath9kFamilyTXExtraRecoveryAttempts")==1&&reply.phase==Ath9kPreparing);
                    assert(properties["Ath9kFamilyTXSTBCDisabled"]==kOSBooleanTrue);
                    recover();
                    assert(link&&count("Ath9kFamilyTXRecoveries")==2);
                    assert(device.networkOutput(packet,sizeof(packet)));finishTX();
                    assert(device.networkOutput(packet,sizeof(packet)));
                    tick(unsigned(kTXStallMs)+1);
                    assert(!link&&!(pciCommand&4)&&count("Ath9kFamilyTXTimeouts")==3);
                    assert(count("Ath9kFamilyTXExtraRecoveryAttempts")==1);
                    assert(properties["Ath9kFamilyTXStallSTBC"]==kOSBooleanFalse);
                }else assert(count("Ath9kFamilyTXExtraRecoveryAttempts")==0);
                assert(reply.phase==Ath9kPreparing&&stateIs("Ath9kRecoveryState","family-recovery-wait"));
                assert(!familyFixtureHostResetsWithBME());
                if(peerRXSTBC){
                    assert(device.controlRequest(Ath9kDisconnect,req,reply)==kIOReturnSuccess);
                    assert(timerDeadlines.empty()&&reply.phase==Ath9kIdle);
                }
                connect(secure,true);
                assert(properties["Ath9kFamilyRetryPending"]==kOSBooleanFalse);
                if(secure)authorizeWPA2();
                assert(link);disconnect();return;
            }
            const auto first=seq(0);
            familyFixtureTXBA(tail,0,first,0xffffffffU);
            // DONE can appear while TXE still owns that same descriptor.
            assert(familyFixtureWrite(true,0x0840,1));
            tick(1);
            assert(seq(0)==first&&familyFixtureTXDepth(0)==1);
            assert(familyFixtureAggregate(tail,false));
            familyFixtureTXBA(tail,0,first,0xffffffffU);tick(1);
            assert(familyFixtureTXDepth(0)==1&&seq(0)==((first+32)&4095));
            assert(familyFixtureAggregate(descriptors,true)&&familyFixtureAggregate(tail,false));
            missing=seq(31);
            familyFixtureTXBA(tail,0,seq(0),0x7fffffffU);tick(1);
        }else{
            assert(familyFixtureAggregate(descriptors+32*kDescriptorBytes,true));
            assert(familyFixtureAggregate(descriptors+63*kDescriptorBytes,false));
            missing=seq(31);
            for(unsigned i=0;i<2;++i){
                void *status=edma?deviceRXBytes()+kStatusRing+txStatus*AthFamilyTxStatusBytes:
                    descriptors+(32*i+31)*kDescriptorBytes;
                familyFixtureTXBA(status,0,seq(32*i),i?0xffffffffU:0x7fffffffU);
                if(edma)txStatus=(txStatus+1)%AthFamilyTxStatusCount;
                tick(1);
                if(!i&&!edma){
                    assert(familyFixtureTXDepth(0)==1);
                    assert(!(data[1]&8U)); // no reuse until TXE clears
                }
            }
        }
        assert(familyFixtureTXDepth(0)==1);
        assert((data[1]&8U)&&unsigned(seq(0))==missing);
        finishTX(true,1);tick(1000);
        assert(link&&count("Ath9kFamilyTXMaxAggregateMPDUs")==32);
        assert(count("Ath9kFamilyTXAggregateInFlightPeak")==unsigned(serial?1:2)&&count("Ath9kFamilyTXAggregateMPDUs")==64);
        if(serial)assert(count("Ath9kFamilyTXLegacyRefills")>0);
        assert(count("Ath9kFamilyTXLegacyDoubleBatches")==unsigned(!edma&&!serial));
        assert(count("Ath9kFamilyTXPartialBA")==1&&count("Ath9kFamilyTXAggregateRetries")==1);
        assert(!count("Ath9kFamilyTXAggregateDrops")&&!count("Ath9kFamilyTXInFlight"));
        disconnect();
    }
    void legacyTraffic() {
        assert(!edma&&(reply.capabilities&Ath9kCapExternalSecurity));
        peerMCS=1U<<7;
        connect(false,true);
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;packet[14]=0x45;
        for(auto dscp:{0,1,32,46}){
            packet[15]=uint8_t(dscp<<2);assert(device.networkOutput(packet,sizeof(packet)));
        }
        auto *desc=deviceRXBytes()+kTXDescriptor;
        for(unsigned ac:{3U,1U,2U,0U}){
            familyFixtureTXOutcome(desc+ac*kTXDescriptorsPerQueue*kDescriptorBytes,1,ac);
            tick(1);
        }
        packet[15]=0;
        for(unsigned i=0;i<5;++i)assert(device.networkOutput(packet,sizeof(packet)));
        finishTX(true,1);
        const auto *request=deviceRXBytes()+kTXBuffer;
        assert(request[0]==0xd0&&request[24]==3&&!request[25]);
        uint8_t response[33]={0xd0,0};
        std::memcpy(response+4,v_sta,6);std::memcpy(response+10,v_ap,6);std::memcpy(response+16,v_ap,6);
        response[24]=3;response[25]=1;response[26]=request[26];
        Station::put16(response+29,2|(64U<<6));receive(response,sizeof(response));
        finishTX(true,1);
        assert(familyFixtureAggregate(desc,true)&&familyFixtureAggregate(desc+3*kDescriptorBytes,false));
        const auto sequence=Station::le16(request+22)>>4;
        familyFixtureTXBA(desc+3*kDescriptorBytes,0,sequence,0xdU);
        tick(1);
        assert((request[1]&8U)&&(Station::le16(request+22)>>4)==((sequence+1)&4095U));
        finishTX(true,1);tick(1000);
        assert(link&&count("Ath9kFamilyTXPartialBA")==1&&count("Ath9kFamilyTXAggregateRetries")==1);
        assert(count("Ath9kFamilyAirtimeBKUs")&&count("Ath9kFamilyAirtimeVIUs")&&count("Ath9kFamilyAirtimeVOUs"));
        disconnect();
    }
    void aggregateTX() {
        connect(false,true);
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        for(unsigned i=0;i<12;++i){
            packet[14]=uint8_t(i);
            assert(device.networkOutput(packet,sizeof(packet)));
        }
        assert(familyFixtureTXDepth(0)==8);
        for(unsigned i=0;i<8;++i)finishTX(true,1);
        const auto *request=deviceRXBytes()+kTXBuffer;
        assert(request[0]==0xd0&&request[24]==3&&request[25]==0);
        uint8_t response[33]={0xd0,0};
        std::memcpy(response+4,v_sta,6);std::memcpy(response+10,v_ap,6);std::memcpy(response+16,v_ap,6);
        response[24]=3;response[25]=1;response[26]=request[26];
        Station::put16(response+29,2|(64U<<6));
        receive(response,sizeof(response));
        finishTX(true,1);
        assert(familyFixtureTXDepth(0)==1);
        unsigned members=0;
        while(members<4&&familyFixtureAggregate(deviceRXBytes()+kTXDescriptor+members*kDescriptorBytes,true))
            ++members;
        assert(members==3&&familyFixtureAggregate(deviceRXBytes()+kTXDescriptor+3*kDescriptorBytes,false));
        const auto sequence=Station::le16(deviceRXBytes()+kTXBuffer+22)>>4;
        auto *status=deviceRXBytes()+kStatusRing+txStatus*AthFamilyTxStatusBytes;
        familyFixtureTXBA(status,0,sequence,0b1101U);
        txStatus=(txStatus+1)%AthFamilyTxStatusCount;
        tick();
        const auto *retry=deviceRXBytes()+kTXBuffer;
        assert((retry[1]&8U)&&(Station::le16(retry+22)>>4)==((sequence+1)&4095U));
        assert(retry[36]==9); // Failed MPDU's original Ethernet payload.
        finishTX(false,1);
        assert(familyFixtureTXDepth(0)==1);
        assert((retry[1]&8U)&&(Station::le16(retry+22)>>4)==((sequence+1)&4095U)&&retry[36]==9);
        finishTX(true,1);
        tick(1000);
        assert(count("Ath9kFamilyTXAggregates")==1&&count("Ath9kFamilyTXAggregateMPDUs")==4);
        assert(count("Ath9kFamilyTXPartialBA")==1&&count("Ath9kFamilyTXAggregateRetries")==2);
        assert(link);
        disconnect();
    }
    void aggregateRetryLimit(bool barAck) {
        peerMCS=1U<<7;
        connect(true,true);
        authorizeWPA2();
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);
        std::memcpy(packet+6,v_sta,6);
        packet[12]=8;
        const unsigned warmup=edma?8U:1U;
        for(unsigned i=0;i<warmup+4;++i){
            packet[14]=uint8_t(i);
            assert(device.networkOutput(packet,sizeof(packet)));
        }
        for(unsigned i=0;i<warmup;++i)finishTX(true,1);
        auto *memory=deviceRXBytes();
        const auto *request=memory+kTXBuffer;
        assert(request[0]==0xd0&&request[24]==3&&request[25]==0);
        uint8_t response[36]={0xd0,0};
        std::memcpy(response+4,v_sta,6);
        std::memcpy(response+10,v_ap,6);
        std::memcpy(response+16,v_ap,6);
        response[24]=3;response[25]=1;response[26]=request[26];
        Station::put16(response+29,2|(64U<<6));
        response[33]=159;response[34]=1;response[35]=1;
        receive(response,sizeof(response));
        finishTX(true,1);
        tick(1000);

        const auto *mcs=OSDynamicCast(OSString,device.getProperty("Ath9kFamilyTXMCSAttemptsACKs"));
        assert(mcs);
        const std::string ratesBefore=mcs->getCStringNoCopy();
        const auto noACKsBefore=count("Ath9kFamilyTXNoACKs");
        const uint16_t firstSequence=Station::le16(memory+kTXBuffer+22)>>4;
        // Sequence control, QoS, padding, CCMP header, ciphertext and MIC.
        uint8_t payloads[4][sizeof(packet)+20+16+2-22]={};
        for(unsigned member=0;member<4;++member)
            std::memcpy(payloads[member],memory+kTXBuffer+member*kBufferBytes+22,sizeof(payloads[member]));
        for(unsigned attempt=0;attempt<=kTXAggregateRetries;++attempt){
            assert(familyFixtureTXDepth(0)==1&&familyFixtureAggregate(memory+kTXDescriptor,true));
            assert(familyFixtureAggregate(memory+kTXDescriptor+3*kDescriptorBytes,false));
            for(unsigned member=0;member<4;++member){
                const auto *wire=memory+kTXBuffer+member*kBufferBytes;
                assert(wire[1]&0x40U);
                assert(bool(wire[1]&8U)==(attempt>0));
                assert(!std::memcmp(wire+22,payloads[member],sizeof(payloads[member])));
            }
            auto *status=edma?memory+kStatusRing+txStatus*AthFamilyTxStatusBytes:memory+kTXDescriptor+3*kDescriptorBytes;
            familyFixtureTXBA(status,0,firstSequence,attempt?0:0xf,attempt?0:3);
            if(edma)txStatus=(txStatus+1)%AthFamilyTxStatusCount;
            tick(1);
            if(!attempt){
                tick(1000);
                assert(count("Ath9kFamilyTXWrongBATID")==1);
                assert(count("Ath9kFamilyTXNoACKs")==noACKsBefore+4);
                assert(stateIs("Ath9kFamilyTXMCSAttemptsACKs",ratesBefore.c_str()));
            }
        }
        const auto *bar=memory+kTXBuffer;
        assert(familyFixtureTXDepth(0)==1&&bar[0]==0x84&&Station::le16(bar+16)==4);
        assert(Station::le16(bar+18)==(((firstSequence+4)&4095U)<<4));
        finishTX(barAck,1);
        if(!barAck){
            const auto *delba=memory+kTXBuffer;
            assert(familyFixtureTXDepth(0)==1&&delba[0]==0xd0&&delba[24]==3&&delba[25]==2);
            finishTX(true,1);
        }
        assert(!familyFixtureTXDepth(0));
        tick(1000);
        assert(link&&count("Ath9kFamilyTXAggregateRetries")==4U*kTXAggregateRetries);
        assert(count("Ath9kFamilyTXRetryAggregateMPDUs")==4U*kTXAggregateRetries);
        assert(count("Ath9kFamilyTXAggregateDrops")==4&&count("Ath9kFamilyTXBARs")==1);
        assert(count("Ath9kFamilyTXRetryLimitDrops")==4);
        assert(!count("Ath9kFamilyTXRetryQueueDrops")&&!count("Ath9kFamilyTXRetrySessionDrops"));
        assert(!count("Ath9kFamilyTXBatchReductions"));
        assert(count("Ath9kFamilyTXBARFailures")==unsigned(!barAck));
        assert(!count("Ath9kFamilyDMARecoveries"));
        disconnect();
    }
    void aggregateAndRXBurst(bool serialized,bool large=false) {
        const bool ar9485=startupDevice==0x0032;
        peerMCS=1U<<7;
        assert(!large||(ar9485&&!serialized));
        peerAMPDU=large?3:1; // Peer permits 65535 or 16383 bytes.
        connect(false,true);
        uint8_t packet[1514]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        const auto payloadBytes=ar9485&&!serialized&&!large?900U:sizeof(packet);
        for(uint8_t i=0;i<28;++i){
            packet[14]=i;
            assert(device.networkOutput(packet,payloadBytes));
        }
        assert(familyFixtureTXDepth(0)==8);
        for(unsigned i=0;i<8;++i)finishTX(true,1);
        const auto *request=deviceRXBytes()+kTXBuffer;
        assert(request[0]==0xd0&&request[24]==3&&request[25]==0);
        uint8_t response[33]={0xd0,0};
        std::memcpy(response+4,v_sta,6);std::memcpy(response+10,v_ap,6);std::memcpy(response+16,v_ap,6);
        response[24]=3;response[25]=1;response[26]=request[26];
        Station::put16(response+29,uint16_t(2U|((ar9485?32U:12U)<<6)));
        receive(response,sizeof(response));
        finishTX(true,1);
        auto *memory=deviceRXBytes();
        const auto descriptor=[memory](unsigned slot){return memory+kTXDescriptor+slot*kDescriptorBytes;};
        const auto data=[memory](unsigned slot){return memory+kTXBuffer+slot*kBufferBytes;};
        const auto sequence=[&](unsigned slot){return Station::le16(data(slot)+22)>>4;};
        auto completeBA=[&](unsigned slot,uint64_t bitmap){
            familyFixtureTXBA(memory+kStatusRing+txStatus*AthFamilyTxStatusBytes,0,sequence(slot),bitmap);
            txStatus=(txStatus+1)%AthFamilyTxStatusCount;
            tick(1);
        };
        if(serialized){
            for(const unsigned members:{10U,10U}){
                assert(familyFixtureTXDepth(0)==1);
                assert(familyFixtureAggregate(descriptor(0),true));
                assert(familyFixtureAggregate(descriptor(members-1),false));
                completeBA(0,(1U<<members)-1);
            }
        }else if(ar9485){
            assert(familyFixtureTXDepth(0)==2);
            assert(familyFixtureAggregate(descriptor(0),true)&&familyFixtureAggregate(descriptor(15),false));
            assert(familyFixtureAggregate(descriptor(16),true)&&familyFixtureAggregate(descriptor(19),false));
            const auto missing=sequence(1);
            completeBA(0,0xfff9);
            assert(familyFixtureTXDepth(0)==2);
            assert(familyFixtureAggregate(descriptor(20),true)&&familyFixtureAggregate(descriptor(21),false));
            assert(sequence(20)==missing&&sequence(21)==missing+1&&(data(20)[1]&8U)&&(data(21)[1]&8U));
            completeBA(16,0xf);
            completeBA(20,3);
        }else{
            assert(familyFixtureTXDepth(0)==2);
            assert(familyFixtureAggregate(descriptor(0),true)&&familyFixtureAggregate(descriptor(5),false));
            assert(familyFixtureAggregate(descriptor(6),true)&&familyFixtureAggregate(descriptor(11),false));
            const auto missing=sequence(1);
            uint8_t second[kDescriptorBytes];
            std::memcpy(second,descriptor(6),sizeof(second));
            completeBA(0,0x3d);
            assert(familyFixtureTXDepth(0)==3);
            assert(!std::memcmp(second,descriptor(6),sizeof(second)));
            assert(sequence(12)==missing&&(data(12)[1]&8U)&&data(12)[36]==9);
            assert(sequence(13)==missing+11);
            completeBA(6,0x3f);
            assert(familyFixtureTXDepth(0)==2); // The missing sequence still bounds the window.
            finishTX(true,1);
            assert(familyFixtureTXDepth(0)==3);
            assert(familyFixtureAggregate(descriptor(14),true)&&familyFixtureAggregate(descriptor(19),false));
            finishTX(true,1);
            completeBA(14,0x3f);
            finishTX(true,1);
        }
        assert(!familyFixtureTXDepth(0));
        tick(1000);
        const unsigned aggregates=serialized?2U:3U;
        assert(count("Ath9kFamilyTXAggregates")==aggregates);
        assert(count("Ath9kFamilyTXAggregateMPDUs")== (serialized?20U:ar9485?22U:18U));
        const auto largest=count("Ath9kFamilyTXLargestAggregateBytes");
        if(large)assert(largest>16383&&largest<=65535&&Ath9k::HT20::duration(0x87,uint16_t(largest))<=4000);
        else assert(largest>8191&&largest<=16383);
        assert(count("Ath9kFamilyTXAggregateInFlightPeak")== (serialized?1U:2U));
        assert(count("Ath9kFamilyTXAggregateRetries")== (serialized?0U:ar9485?2U:1U));
        if(ar9485){
            assert(count("Ath9kFamilyTXEarlyRefills")>0&&count("Ath9kFamilyTXIdleWithBacklogEvents")>0);
            assert(count("Ath9kFamilyTXAverageAggregateBytes")>8191);
            assert(count("Ath9kFamilyTXAggregateLimitHits")== (serialized?0U:1U));
            assert(count("Ath9kFamilyTXRetryAggregateMPDUs")== (serialized?0U:2U));
        }
        assert(count("Ath9kFamilyTXPartialBA")== (serialized?0U:1U)&&!count("Ath9kFamilyTXAggregateDrops"));

        peerBETxop=11; // 352 us fits a single full-size MPDU at MCS7.
        beacon(false,true);
        for(unsigned i=0;i<4;++i)assert(device.networkOutput(packet,sizeof(packet)));
        tick(1);
        assert(familyFixtureTXDepth(0)==4);
        for(unsigned i=0;i<4;++i)finishTX(true,1);
        tick(1000);
        assert(count("Ath9kFamilyTXAggregates")==aggregates);

        uint8_t ethernet[64]={},raw[2048];
        std::memcpy(ethernet,v_sta,6);std::memcpy(ethernet+6,v_ap,6);ethernet[12]=8;
        for(unsigned i=0;i<72;++i){
            ethernet[14]=uint8_t(i);
            postRX(raw,wrap(ethernet,sizeof(ethernet),raw,uint16_t(i)));
        }
        const auto before=flushed;
        tick(1);
        assert(delivered==kEDMARXServiceBudget&&flushed==before+1);
        tick(1);
        assert(delivered==72&&flushed==before+2);
        for(unsigned i=0;i<delivered;++i)assert(deliveredOrder[i]==i);
        tick(1000);
        assert(count("Ath9kFamilyRXDrainPeak")==kEDMARXServiceBudget&&link);
        if(ar9485){
            assert(count("Ath9kFamilyRXContinuationArms")==1&&count("Ath9kFamilyRXBudgetHits")==1);
            for(unsigned i=0;i<kEDMARXServiceBudget;++i){
                ethernet[14]=uint8_t(i+72);
                postRX(raw,wrap(ethernet,sizeof(ethernet),raw,uint16_t(i+72)));
            }
            tick(1);
            assert(delivered==72+kEDMARXServiceBudget);
            tick(1000);
            assert(count("Ath9kFamilyRXContinuationArms")==1&&count("Ath9kFamilyRXBudgetHits")==2);
        }
        disconnect();
    }
    void hardwareCCMPTX(bool profileFlag=true) {
        connect(true,true,false,false,false,profileFlag?unsigned(Ath9kHardwareCCMP):0U);
        authorizeWPA2();
        uint32_t value=0;
        constexpr uint32_t key=0x8800+4*32;
        assert(familyFixtureRead(true,key+28,&value)&&(value&0x8000U));
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);
        packet[12]=8;packet[14]=0xab;
        assert(device.networkOutput(packet,sizeof(packet)));
        const auto *wire=deviceRXBytes()+kTXBuffer;
        assert((wire[1]&0x40U)&&wire[28]==1&&wire[44]==0xab);
        assert(familyFixtureCCMP(deviceRXBytes()+kTXDescriptor,4));
        finishTX();
        tick(1000);
        assert(count("Ath9kHardwareCCMPInstalls")==1&&count("Ath9kHardwareCCMPFrames")==1);
        assert(count("Ath9kFamilyTXHardwareCCMPPrepareCalls")==1&&!count("Ath9kFamilyTXSoftwareCCMPCalls"));
        disconnect();
        assert(familyFixtureRead(false,key+28,&value)&&!value);
    }
    void transmitAMSDU() {
        connect(true,true,false,false,false,Ath9kTXAMSDU);
        assert(reply.capabilities&Ath9kCapTXAMSDU);
        authorizeWPA2();
        uint8_t packet[1514]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        for(unsigned i=0;i<AthFamilyTxDepth;++i)assert(device.networkOutput(packet,sizeof(packet)));
        assert(familyFixtureTXDepth(0)==AthFamilyTxDepth);
        packet[14]=0x21;assert(device.networkOutput(packet,64));
        packet[14]=0x42;assert(device.networkOutput(packet,64));
        finishTX(true,1);
        const auto *wire=deviceRXBytes()+kTXBuffer+AthFamilyTxDepth*kBufferBytes;
        assert(wire[0]==0x88&&(wire[1]&0x40U)&&(wire[24]&0x80U)&&wire[28]==AthFamilyTxDepth+1);
        constexpr size_t header=26,subframe=72;
        uint8_t encrypted[header+2*subframe+16],plain[header+2*subframe];
        std::memcpy(encrypted,wire,header);
        std::memcpy(encrypted+header,wire+header+2,sizeof(encrypted)-header);
        Ath9k::CCMP::State ap;
        ap.installPairwise(v_ptk+32);
        assert(Ath9k::CCMP::decrypt(ap,encrypted,sizeof(encrypted),plain,sizeof(plain))==sizeof(plain));
        assert(plain[header+22]==0x21&&plain[header+subframe+22]==0x42);
        const auto sequence=Station::le16(wire+22)>>4;
        assert(device.networkOutput(packet,sizeof(packet)));
        finishTX(true,1);
        wire+=kBufferBytes;
        assert(wire[0]==0x88&&!(wire[24]&0x80U)&&wire[28]==AthFamilyTxDepth+2);
        assert((Station::le16(wire+22)>>4)==((sequence+1)&4095));
        for(unsigned i=0;i<AthFamilyTxDepth;++i)finishTX(true,1);
        tick(1000);
        assert(link&&count("Ath9kFamilyTXAMSDUs")==1&&count("Ath9kFamilyTXAMSDUMSDUs")==2);
        disconnect();
    }
    void backgroundScan(bool fast=false,bool refuseRFBus=false,bool directed=false) {
        connect(true,true);
        authorizeWPA2();
        if(fast){
            device.setProperty("Ath9kAR9485ExperimentalFastScan",true);
            constexpr uint32_t rfBusGrant=0xa240;
            assert(familyFixtureWrite(true,rfBusGrant,refuseRFBus?0:1));
        }
        const auto generation=reply.generation;
        const auto scanSerial=reply.scanSerial;
        req.channel=6;req.ssidLength=0;req.flags=Ath9kScanBackground;
        if(directed){req.flags|=Ath9kScanActive;req.ssidLength=3;memcpy(req.ssid,"LAB",3);}
        assert(device.controlRequest(Ath9kScan,req,reply)==kIOReturnSuccess&&reply.scanning&&reply.linkUp);
        tick();
        tick();
        const auto *notice=deviceRXBytes()+kTXBuffer;
        assert(notice[0]==0x48&&notice[1]==0x11);
        finishTX();
        assert(link&&reply.channel==1&&reply.scanning&&reply.generation!=generation);
        rxIndex=0;
        if(!fast||refuseRFBus)txStatus=0;
        beacon(false,false,false,0,false,0,6);
        assert(reply.scanning&&link&&reply.networkCount);
        bool found=false;
        for(unsigned i=0;i<reply.networkCount;++i)if(reply.networks[i].channel==6)found=true;
        assert(found);
        if(directed){
            for(unsigned i=0;i<18&&!familyFixtureTXDepth(0);++i)tick(5);
            assert(familyFixtureTXDepth(0)==1&&notice[0]==0x40&&notice[25]==3);
            assert(!memcmp(notice+26,"LAB",3));
            finishTX();
        }
        assert(familyFixtureTXDepth(0)==0);
        tick(unsigned(kBGDwellMs)+1);
        rxIndex=0;
        if(!fast||refuseRFBus)txStatus=0;
        for(unsigned i=0;i<(edma?20U:240U)&&!familyFixtureTXDepth(0);++i)tick(edma?20:3);
        if(notice[0]!=0x48||notice[1]!=1)fprintf(stderr,"Return %04x: phase %s error %s IQ %d wire %x %x\n",device._chip->deviceID,reply.phaseName,reply.lastError,int(reply.iqValid),notice[0],notice[1]);
        assert(notice[0]==0x48&&notice[1]==0x01);
        finishTX();
        assert(link&&reply.linkUp&&!reply.scanning&&reply.scanSerial==scanSerial+1);
        assert(count("Ath9kFamilyBackgroundVisits")==1&&count("Ath9kFamilyBackgroundCompletions")==1);
        assert(count("Ath9kFamilyBackgroundFastChanges")==((fast&&!refuseRFBus)?2U:0U));
        assert(count("Ath9kFamilyBackgroundFastFallbacks")==((fast&&refuseRFBus)?2U:0U));
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        assert(device.networkOutput(packet,sizeof(packet))&&(notice[1]&0x40U));
        finishTX();
        disconnect();
    }
    void roamHoldsInterface() {
        connect(false,true);
        const auto generation=reply.generation;
        req.channel=6;
        assert(device.controlRequest(Ath9kConnect,req,reply)==kIOReturnSuccess&&link);
        tick();
        assert(link&&!reply.linkUp&&reply.roamCount==1&&reply.channel==6);
        uint8_t packet[64]={};std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        assert(!device.networkOutput(packet,sizeof(packet)));
        completeAssociation(false,true,false,false,true);
        assert(link&&reply.linkUp&&reply.generation!=generation);
        assert(device.networkOutput(packet,sizeof(packet)));
        finishTX();disconnect();
    }
    void externalSAE(bool ft=false,bool comeback=false,bool overDS=false) {
        Ath9kAdvancedRequest command={};
        Ath9kAdvancedReply event={};
        int client=0,stranger=0;
        command.version=ATH9K_ADVANCED_ABI;
        command.size=sizeof(command);
        const auto call=[&](unsigned operation,IOReturn expected=kIOReturnSuccess){
            command.operation=operation;
            assert(device.familyAdvancedRequest(&command,&event,&client)==expected);
        };
        const auto readEvent=[&](unsigned expected){
            for(unsigned i=0;i<8;++i){call(Ath9kAdvEvent);if(event.eventType==expected)return;}
            assert(false);
        };
        command.country[0]='B';command.country[1]='R';
        call(Ath9kAdvAcquire);
        assert(event.capabilities&Ath9kCapExternalSecurity);
        const bool advertisesCCMP=(event.capabilities&Ath9kCapHardwareCCMP)!=0;
        const auto profile=Ath9kHTDecodeProfile(event.capabilities);
        assert((event.capabilities&Ath9kHTProfilePresent)&&profile.streams==(Ath9k::ar9287Station(device._chip)?2:1)&&profile.ampdu==0x1b);
        command.token=event.token;
        command.operation=Ath9kAdvAcquire;
        assert(device.familyAdvancedRequest(&command,&event,&stranger)==kIOReturnBusy);

        command.channel=1;command.powerLimitTwiceDb=20;
        command.security=Ath9kSecuritySAE;command.flags=Ath9kAdvPMF|Ath9kAdvHT;
        command.ssidLength=3;std::memcpy(command.ssid,"AP1",3);
        std::memcpy(command.bssid,v_ap,6);
        command.data[0]=0xb0;command.data[24]=ft?2:3;command.data[26]=1;
        command.dataLength=32;command.cookie=10;
        std::memcpy(command.data+4,v_ap,6);std::memcpy(command.data+10,v_sta,6);
        std::memcpy(command.data+16,v_ap,6);
        if(ft){
            call(Ath9kAdvAuthenticate,kIOReturnNotPermitted);
            command.flags|=Ath9kAdvFT|Ath9kAdvFTOverDS;
            call(Ath9kAdvAuthenticate,kIOReturnNotPermitted);
            command.flags&=~Ath9kAdvFTOverDS;
        }
        assert(advertisesCCMP&&bool(event.capabilities&Ath9kCapHardwareRXCCMP));
        call(Ath9kAdvAuthenticate);
        command.association=event.association;
        prime9287RX();
        for(unsigned i=0;i<20&&!reply.iqValid;++i)tick();
        beacon(true,true);
        readEvent(Ath9kEventReady);
        assert(event.cookie==10&&event.association==command.association);
        command.generation=event.generation;
        finishTX();
        readEvent(Ath9kEventTXStatus);
        assert(event.cookie==10&&event.eventFlags==1);

        uint8_t response[108]={0xb0,0};
        std::memcpy(response+4,v_sta,6);std::memcpy(response+10,v_ap,6);
        std::memcpy(response+16,v_ap,6);
        response[24]=ft?2:3;response[26]=ft?2:1;
        receive(response,30);
        readEvent(Ath9kEventManagement);
        assert(event.data[0]==0xb0&&event.data[24]==(ft?2:3));
        if(!ft){
            command.flags=Ath9kAdvPMF|Ath9kAdvHT|Ath9kAdvContinue;
            command.data[26]=2;command.cookie=11;
            call(Ath9kAdvAuthenticate);
            tick();
            finishTX();
            response[26]=2;receive(response,30);
            readEvent(Ath9kEventManagement);
            assert(event.data[26]==2);
        }

        command.data[0]=0;
        command.dataLength=28;command.flags=Ath9kAdvPMF;command.cookie=12;
        if(ft){
            call(Ath9kAdvAssociate,kIOReturnNotPermitted);
            command.data[0]=0x20;command.dataLength=34;
            std::memcpy(command.data+28,v_ap,6);
        }
        const auto fixed=command.dataLength;
        const auto wrong=Ath9kHTBoardProfile(7,profile.shortGI,true);
        assert(Ath9kHTElements(command.data+fixed,sizeof(command.data)-fixed,0,wrong)==37);
        command.dataLength=fixed+37;
        call(Ath9kAdvAssociate,kIOReturnUnsupported);
        assert(Ath9kHTElements(command.data+fixed,sizeof(command.data)-fixed,0,profile)==37);
        call(Ath9kAdvAssociate);
        tick();finishTX();
        response[0]=ft?0x30:0x10;response[24]=0x11;response[26]=0;response[28]=7;response[29]=0xc0;
        if (comeback) {
            Station::put16(response+26,30);
            Station::put16(response+28,0);
            response[30]=56;response[31]=5;response[32]=3;
            Station::put16(response+33,40000);
            response[35]=response[36]=0;
            receive(response,37);
            readEvent(Ath9kEventManagement);
            assert(event.data[26]==30 && event.data[32]==3);
            const auto startWait=nowMs;
            for(unsigned i=0;i<2048 && reply.phase!=Ath9kRadioError;++i) tick(20);
            printf("PCI %04x SAE status=30, AP=40960 ms, elapsed=%llu ms phase=%s error=%s\n",
                startupDevice,(unsigned long long)(nowMs-startWait),reply.phaseName,reply.lastError);
            assert(reply.phase!=Ath9kRadioError && nowMs-startWait>=40960);
            call(Ath9kAdvAssociate,kIOReturnNotReady);
            ++command.cookie;
            call(Ath9kAdvAssociate);
            tick();finishTX();
            response[26]=0;response[28]=7;response[29]=0xc0;
        }
        const size_t associationLength=30+htElements(response+30);
        receive(response,associationLength);
        readEvent(Ath9kEventAssociated);
        assert(!link);

        command.flags=0;command.dataLength=30;
        command.data[0]=0xd0;
        Ath9k::BlockAck::State::deletion(command.data+24,0,true);
        call(Ath9kAdvManagement,kIOReturnNotReady);

        command.flags=1;command.dataLength=0;
        call(Ath9kAdvPort);tick();assert(!link);
        if(ft){
            command.flags|=Ath9kAdvFT;call(Ath9kAdvPort,kIOReturnNotReady);
        }else{
            command.flags=0;command.cookie=13;
            command.dataLength=sizeof(v_m4)-14;
            std::memcpy(command.data,v_m4+14,command.dataLength);
            call(Ath9kAdvEAPOL);
        }
        command.flags=Ath9kAdvPairwise;command.keyIndex=0;command.algorithm=Ath9kKeyCCMP;
        command.dataLength=16;std::memcpy(command.data,v_ptk+32,16);
        call(Ath9kAdvKey);
        tick();assert(!link);
        if(!ft){finishTX();assert(!link);}
        command.flags=0;command.keyIndex=4;command.algorithm=Ath9kKeyBIPCMAC128;
        call(Ath9kAdvKey);
        if(ft){
            tick();assert(!link);
            command.flags=1U|Ath9kAdvFT;command.dataLength=0;
            const auto generation=command.generation;
            command.generation=0;call(Ath9kAdvPort,kIOReturnNotPermitted);
            command.generation=generation;call(Ath9kAdvPort);
        }
        tick();assert(link);

        if(overDS){
            // Simulate the validated SME callback. Target must differ and
            // no additional Authentication frame may go out over the air.
            uint8_t target[6];std::memcpy(target,v_ap,6);target[5]^=2;
            command.flags=Ath9kAdvFT|Ath9kAdvFTOverDS|Ath9kAdvPMF|Ath9kAdvHT;
            command.cookie=20;command.dataLength=30;command.security=Ath9kSecuritySAE;
            std::memset(command.data,0,30);
            command.data[0]=0xb0;command.data[24]=2;command.data[26]=1;
            std::memcpy(command.data+4,v_ap,6);std::memcpy(command.data+10,v_sta,6);
            std::memcpy(command.data+16,v_ap,6);
            call(Ath9kAdvAuthenticate,kIOReturnNotPermitted);
            std::memcpy(command.bssid,target,6);
            std::memcpy(command.data+4,target,6);std::memcpy(command.data+16,target,6);
            call(Ath9kAdvAuthenticate);command.association=event.association;
            tick();for(unsigned i=0;i<25&&!reply.iqValid;++i)tick();
            assert(reply.generation!=command.generation);
            rxIndex=txStatus=0; // The target retune starts new descriptor rings.
            postBeacon(true,true,false,0,false,0,0,target);tick();
            readEvent(Ath9kEventReady);assert(event.cookie==20&&!event.linkUp);
            assert(!familyFixtureTXDepth(0));
            command.generation=event.generation;
            command.flags=Ath9kAdvPMF;command.cookie=21;
            command.data[0]=0x20;std::memset(command.data+24,0,10);
            std::memcpy(command.data+28,v_ap,6);
            command.dataLength=34+Ath9kHTElements(command.data+34,sizeof(command.data)-34,0,profile);
            call(Ath9kAdvAssociate);tick();finishTX();
            return;
        }
        tick(1000);
        assert(properties["Ath9kFamilyHT20Negotiated"]==kOSBooleanTrue);
        Ath9k::CCMP::State ap;
        ap.installPairwise(v_ptk+32);
        uint8_t protectedFrame[64]={};
        const auto expectProtectedBA=[&](uint8_t action,size_t bodyLength){
            const auto *wire=deviceRXBytes()+kTXBuffer;
            assert((!edma||familyFixtureTXDepth(0)==1)&&wire[0]==0xd0&&(wire[1]&0x40U));
            uint8_t decoded[64]={};
            const auto n=Ath9k::PMF::decrypt(ap,wire,24+bodyLength+16,decoded,sizeof(decoded));
            assert(n==24+bodyLength&&decoded[24]==3&&decoded[25]==action);
        };
        const auto requestRXBlockAck=[&](unsigned tid,uint16_t timeout){
            uint8_t ba[33]={0xd0,0};
            std::memcpy(ba+4,v_sta,6);
            std::memcpy(ba+10,v_ap,6);
            std::memcpy(ba+16,v_ap,6);
            Ath9k::BlockAck::State request;
            assert(request.request(ba+24,0,nowMs,tid)==9);
            Station::put16(ba+29,timeout);
            const auto n=Ath9k::PMF::encrypt(ap,ba,sizeof(ba),protectedFrame,sizeof(protectedFrame));
            assert(n==sizeof(ba)+16);
            receive(protectedFrame,n);
            expectProtectedBA(1,9);
            finishTX(true,1);
        };
        requestRXBlockAck(0,4);
        tick(5);
        expectProtectedBA(2,6);
        finishTX(true,1);

        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);
        std::memcpy(packet+6,v_sta,6);
        packet[12]=8;
        for(unsigned i=0;i<12;++i)assert(device.networkOutput(packet,sizeof(packet)));
        const unsigned initiallySubmitted=edma?8U:1U;
        for(unsigned i=0;i<initiallySubmitted;++i)finishTX(true,1);
        expectProtectedBA(0,9);
        finishTX(true,1);
        for(unsigned i=initiallySubmitted;i<12;++i)finishTX(true,1);

        // Repeat the M4/PTK transaction with a different key. A management
        // frame from the new epoch must verify with the replacement PTK.
        command.flags=0;command.cookie=14;command.dataLength=sizeof(v_m4)-14;
        std::memcpy(command.data,v_m4+14,command.dataLength);
        call(Ath9kAdvEAPOL);
        uint8_t rekey[16];
        std::memcpy(rekey,v_ptk+32,sizeof(rekey));
        rekey[0]^=1;
        command.flags=Ath9kAdvPairwise;command.keyIndex=0;command.algorithm=Ath9kKeyCCMP;
        command.dataLength=sizeof(rekey);
        std::memcpy(command.data,rekey,sizeof(rekey));
        call(Ath9kAdvKey);
        tick();assert(!link);
        finishTX();assert(link);
        ap.installPairwise(rekey);
        requestRXBlockAck(4,0);

        const auto oldGeneration=reply.generation;
        beacon(true,true,false,0,false,6);
        tick();
        assert(link&&!reply.linkUp&&reply.channel==6&&reply.generation!=oldGeneration);
        resumeAfterCSA(true);
        const auto association=command.association;
        readEvent(Ath9kEventChannelChanged);
        assert(event.linkUp&&event.channel==6&&event.association==association);

        response[0]=0xc0;response[24]=3;response[25]=0;
        receive(response,26);
        readEvent(Ath9kEventManagement);
        assert(event.eventFlags==1&&link);
        const auto length=Ath9k::PMF::encrypt(ap,response,26,protectedFrame,sizeof(protectedFrame));
        assert(length);
        receive(protectedFrame,length);
        readEvent(Ath9kEventDisconnected);
        assert(!link&&!reply.linkUp&&!(pciCommand&4));
        (void)device.familyAdvancedRequest(nullptr,nullptr,&client);
    }
    void exercise(bool secure) {
        const unsigned old=delivered;
        uint8_t raw[2048];
        if(secure)authorizeWPA2();
        uint8_t ethernet[64]={};std::memcpy(ethernet,v_sta,6);std::memcpy(ethernet+6,v_ap,6);
        ethernet[12]=8;
        const auto n=wrap(ethernet,sizeof(ethernet),raw,4);
        if(secure){
            receive(raw,n);
            assert(delivered==old);
            uint8_t encrypted[2048];
            Ath9k::CCMP::State ap;
            ap.pairwise.install(v_ptk+32);
            const auto bytes=Ath9k::CCMP::encrypt(ap,raw,n,encrypted,sizeof(encrypted));
            assert(bytes==n+16);
            receive(encrypted,bytes);
            receive(encrypted,bytes);
        }else receive(raw,n);
        assert(delivered==old+1&&flushed);
        std::memcpy(ethernet,v_ap,6);std::memcpy(ethernet+6,v_sta,6);
        assert(device.networkOutput(ethernet,sizeof(ethernet)));
        assert(bool(deviceRXBytes()[kTXBuffer+1]&0x40U)==secure);
        finishTX();
    }
    void blockAck(bool secure) {
        uint32_t filter=0;
        assert(familyFixtureRead(true,0x803c,&filter)&&(filter&0x400U));
        uint8_t request[33]={0xd0};
        std::memcpy(request+4,v_sta,6);std::memcpy(request+10,v_ap,6);std::memcpy(request+16,v_ap,6);
        Ath9k::BlockAck::State apBA;
        constexpr unsigned tid=6;
        assert(apBA.request(request+24,4094,nowMs,tid)==9);
        if(secure){
            receive(request,sizeof(request));
            assert(!link&&deviceRXBytes()[kTXBuffer]==0);
            authorizeWPA2();
        }
        receive(request,sizeof(request));
        const auto *wire=deviceRXBytes()+kTXBuffer;
        assert(wire[0]==0xd0&&apBA.response(wire+24,9,nowMs));
        assert(apBA.transmit(tid).active&&apBA.transmit(tid).window==kRXBAWindow);
        finishTX();
        uint8_t otherTID[sizeof(request)];
        std::memcpy(otherTID,request,sizeof(request));
        assert(apBA.request(otherTID+24,100,nowMs,4)==9);
        Station::put16(otherTID+29,100); // Idle timeout in units of 1024 microseconds.
        receive(otherTID,sizeof(otherTID));
        assert(apBA.response(wire+24,9,nowMs)&&apBA.transmit(4).active);
        finishTX();
        tick(103);
        unsigned expired=0;bool originator=true;
        assert(wire[0]==0xd0&&apBA.receiveDelete(wire+24,6,expired,originator));
        assert(expired==4&&!originator&&apBA.transmit(tid).active);
        finishTX();

        Ath9k::CCMP::State apKeys;
        apKeys.pairwise.install(v_ptk+32);
        auto makeMPDU=[&](uint8_t *out,uint16_t seq,uint8_t marker){
            uint8_t eth[64]={};
            std::memcpy(eth,v_sta,6);std::memcpy(eth+6,v_ap,6);eth[12]=8;eth[14]=marker;
            uint8_t qos[2048];
            const size_t n=wrap(eth,sizeof(eth),qos,seq);
            std::memmove(qos+26,qos+24,n-24);qos[0]=0x88;qos[24]=tid;
            size_t length=n+2;
            if(secure)length=Ath9k::CCMP::encrypt(apKeys,qos,length,out,160);
            else std::memcpy(out,qos,length);
            assert(length&&length+2<=160);
            std::memmove(out+28,out+26,length-26);out[26]=out[27]=0;
            return length+2;
        };
        uint8_t first[160],second[160],next[160];
        const auto nFirst=makeMPDU(first,4094,1);
        const auto nSecond=makeMPDU(second,4095,2);
        const auto old=delivered;
        receive(second,nSecond,true,true);
        receive(second,nSecond,true,true);
        assert(delivered==old);
        if(secure){
            // A GTK update cannot disturb buffered unicast traffic using PTK.
            uint8_t group[2048];
            const auto n=wrap(v_group,sizeof(v_group),group,8);
            receive(group,n);
            assert(link&&delivered==old);
            finishTX(true,4);
        }
        // A retransmitted ADDBA for the same session keeps buffered data.
        receive(request,sizeof(request));finishTX(true,4);
        receive(first,nFirst,true);
        assert(delivered==old+2&&deliveredOrder[old]==1&&deliveredOrder[old+1]==2);
        auto length=makeMPDU(next,0,3);
        receive(next,length,true);
        assert(delivered==old+3&&deliveredOrder[old+2]==3);

        length=makeMPDU(next,2,4);
        receive(next,length,true);
        assert(delivered==old+3);
        tick(100);
        assert(delivered==old+4&&deliveredOrder[old+3]==4);
        length=makeMPDU(next,4,5);
        receive(next,length,true);
        assert(delivered==old+4);
        uint8_t bar[20]={0x84};
        std::memcpy(bar+4,v_sta,6);std::memcpy(bar+10,v_ap,6);
        Station::put16(bar+16,uint16_t((tid<<12)|4U));Station::put16(bar+18,4U<<4);
        receive(bar,sizeof(bar));
        assert(delivered==old+5&&deliveredOrder[old+4]==5);

        uint8_t delBA[30]={};
        std::memcpy(delBA,request,24);
        Ath9k::BlockAck::State::deletion(delBA+24,tid,true);
        receive(delBA,sizeof(delBA));
        length=makeMPDU(next,5,6);
        receive(next,length);
        assert(delivered==old+6&&deliveredOrder[old+5]==6);
        tick(1000);
        const auto *mask=OSDynamicCast(OSNumber,device.getProperty("Ath9kFamilyHTRXBATIDMask"));
        const auto *aggregates=OSDynamicCast(OSNumber,device.getProperty("Ath9kFamilyHTRXAggregates"));
        assert(mask&&mask->unsigned32BitValue()==0&&aggregates&&aggregates->unsigned32BitValue()==4);
    }
    void disconnect() {
        assert(device.controlRequest(Ath9kDisconnect,req,reply)==kIOReturnSuccess&&!link);
        tick();
        assert(deviceRXBytes()[kTXBuffer]==0xc0&&deviceRXBytes()[kTXBuffer+24]==3);
        finishTX();
        assert(!link&&reply.phase==Ath9kIdle&&!(pciCommand&4));
        assert(static_cast<OSString *>(properties["Ath9kDisconnectTXStatus"])->isEqualTo("acked"));
    }
    void sleepWake(bool keepConnecting=false) {
        const bool testTriggers=startupDevice==0x0032;
        if(testTriggers){
            // Only a fully authorized native session may arm wake patterns.
            authorizeWPA2();
            device.setProperty("Ath9kForceWoW",true);
            device.setProperty("Ath9kWakeOnDisconnect",true);
            device.setProperty("Ath9kWakeOnUnicast",true);
        }
        assert(device.setPowerState(0,&device)==kIOPMAckImplied&&!link&&!(pciCommand&4));
        status();
        assert(reply.phase==Ath9kSleeping);
        if(testTriggers)assert(count("Ath9kFamilyWoWTriggers")==12);
        assert(device.networkEnable(false));
        assert(device.setPowerState(1,&device)==kIOPMAckImplied);
        status();
        if(testTriggers)assert(count("Ath9kFamilyWoWTriggers")==0);
        assert(reply.phase==Ath9kIdle&&!link&&!(pciCommand&4));
        assert(device.networkEnable(true));
        prime9287RX();
        for(unsigned i=0;i<240&&!reply.iqValid&&reply.phase!=Ath9kRadioError;++i)tick();
        assert(reply.phase==Ath9kConnecting&&reply.iqValid&&!link);
        if(keepConnecting)return;
        assert(device.controlRequest(Ath9kDisconnect,req,reply)==kIOReturnSuccess&&reply.phase==Ath9kIdle);
    }
    void stop() {
        device.stop(&provider);
        assert(!device._familyStation&&!(pciCommand&4)&&!dmaBytes&&unmaps==1&&frees==1);
    }
};
static void verify5GHz(uint16_t id) {
    Peer peer;
    peer.start(id,1,false,false,Peer::Interrupt::Default,true);
    IOUserClient *client=nullptr;
    assert(peer.device.newUserClient(testTask,nullptr,ATH9K_CONTROL_TYPE,nullptr,&client)==0&&client);
    Ath9kChannelPlan plan={};
    IOExternalMethodArguments method{};
    method.structureOutput=&plan;method.structureOutputSize=sizeof(plan);
    assert(client->externalMethod(ATH9K_CHANNEL_PLAN_SELECTOR,&method)==0&&
        Ath9kChannelPlanValid(&plan,sizeof(plan),peer.reply.generation));
    assert((plan.bandCapabilities&Ath9kBand5GHzHT40)&&(plan.rxMask&Ath9kChannelBit(52)));
    assert(!(plan.txMask&Ath9kChannelBit(52)));
    if(peer.edma){
        Ath9kAdvancedRequest advanced{};
        advanced.version=ATH9K_ADVANCED_ABI;advanced.size=sizeof(advanced);advanced.operation=Ath9kAdvQuery;
        auto reply=std::unique_ptr<Ath9kAdvancedReply>(new Ath9kAdvancedReply{});
        IOExternalMethodArguments args{};
        args.structureInput=&advanced;args.structureInputSize=sizeof(advanced);
        args.structureOutput=reply.get();args.structureOutputSize=sizeof(Ath9kAdvancedReply);
        assert(client->externalMethod(ATH9K_ADVANCED_SELECTOR,&args)==0&&(reply->capabilities&Ath9kCap5GHz));
    }
    client->free();
    peer.req.flags=Ath9kScanActive|Ath9kScanInclude5GHz;
    peer.req.channel=52;
    assert(peer.device.controlRequest(Ath9kScan,peer.req,peer.reply)==0);
    peer.tick();
    assert(peer.reply.channel==52&&peer.count("Ath9kFamilyScanProbeSubmissions")==0);
    peer.beacon(false);
    assert(peer.reply.networkCount==1&&peer.reply.networks[0].channel==52);
    assert(peer.device.controlRequest(Ath9kCancelScan,peer.req,peer.reply)==0);
    peer.req.channel=149;
    peer.req.ssidLength=3;
    std::memcpy(peer.req.ssid,"AP1",peer.req.ssidLength);
    assert(peer.device.controlRequest(Ath9kScan,peer.req,peer.reply)==0);
    for(unsigned i=0;i<240&&!deviceRXBytes()[kTXBuffer];++i)peer.tick();
    const uint8_t *probe=deviceRXBytes()+kTXBuffer;
    assert(peer.reply.channel==149&&probe[0]==0x40&&probe[29]==1&&probe[30]==8&&probe[31]==0x0c);
    assert(familyFixtureTXRate(deviceRXBytes()+kTXDescriptor)==0x0b);
    peer.finishTX(false);
    assert(peer.device.controlRequest(Ath9kCancelScan,peer.req,peer.reply)==0);
    peer.primary=149;
    peer.connect(true,true,false,true);
    peer.exercise(true);
    Ath9kLinkInfo linkInfo={};
    assert(peer.reply.channel==149&&peer.link&&peer.device.familyLinkInfo(linkInfo)==0&&linkInfo.channelWidthMHz==40);
    peer.disconnect();
    peer.stop();
    printf("PCI 168c:%04x 5 GHz: scan policy, OFDM probe, HT40 and WPA2 traffic passed\n",id);
}

static void observationTest(){
    using O=Ath9k::DFSClient::Observation;
    O state;state.start(100,2,0);state.tick(100,2,1001,true);
    assert(state.state==O::Interrupted);
    state.start(100,2,0);state.tick(100,3,100,true);assert(state.state==O::Interrupted);
    state.start(100,2,0);state.radar();state.tick(100,2,101,true);assert(state.state==O::Radar);
    Peer p;p.start(0x0030,1,false,false,Peer::Interrupt::Default,true);
    p.device.setProperty("Ath9kDFSObservation",true);
    p.primary=100;p.req.channel=100;p.req.flags=Ath9kScanInclude5GHz;
    assert(!p.device.controlRequest(Ath9kScan,p.req,p.reply));
    p.tick();
    for(unsigned i=0;i<600;++i)p.tick(1000);
    assert(p.count("Ath9kFamilyDFSObservation")==O::Completed&&!p.link&&
           !p.count("Ath9kFamilyScanProbeSubmissions")&&!(pciCommand&4));
    p.stop();
    puts("DFS: 600 s passive observation, generation, interruption and radar guards passed");
}
static void verifyDFSClient(unsigned id,bool evacuate){
    Peer p;
    p.start(id,1,false,false,Peer::Interrupt::Default,true);
    p.primary=100;p.req.channel=100;p.req.flags=Ath9kScanActive|Ath9kScanInclude5GHz;
    assert(!p.device.controlRequest(Ath9kScan,p.req,p.reply));
    p.tick();p.beacon(true,false);
    assert(p.reply.networkCount==1&&!(p.reply.networks[0].flags&Ath9kBSSDFSClient));
    p.beacon(true,true);
    assert(p.reply.networkCount==1&&p.count("Ath9kFamilyScanProbeSubmissions")==0);
    assert(p.reply.networks[0].flags&Ath9kBSSDFSClient);
    assert(!p.device.controlRequest(Ath9kCancelScan,p.req,p.reply));
    p.req.flags=Ath9kHT20;p.req.ssidLength=3;p.req.powerLimitTwiceDb=20;
    std::memcpy(p.req.ssid,"AP1",3);std::memcpy(p.req.bssid,v_ap,6);p.req.bssid[5]^=1;
    assert(p.device.controlRequest(Ath9kConnect,p.req,p.reply)==kIOReturnNotPermitted);
    std::memcpy(p.req.bssid,v_ap,6);
    p.req.flags=Ath9kHT20|Ath9kHT40Plus;
    assert(p.device.controlRequest(Ath9kConnect,p.req,p.reply)==kIOReturnNotPermitted);
    p.connect(true,true);p.authorizeWPA2();
    assert(p.link&&p.reply.channel==100);
    p.req.flags=Ath9kScanBackground;p.req.channel=149;
    assert(p.device.controlRequest(Ath9kScan,p.req,p.reply)==kIOReturnUnsupported);
    if(evacuate)p.beacon(true,true,false,0,false,149);
    else p.tick(1020);
    assert(!p.link&&!(pciCommand&4)&&p.reply.phase==Ath9kRadioError);
    assert(!std::strcmp(p.reply.lastError,evacuate?"family-dfs-evacuation":"family-dfs-beacon-lost"));
    p.stop();
    printf("DFS managed client 168c:%04x: passive discovery, peer lock, WPA2 and quiet stop passed\n",id);
}
// Simulate the NIC publishing DONE at a different time from the first
// descriptor copy. Use the real adapter, IODMACommand and legacy HAL.
namespace LegacyDMA {
static size_t offset,word;
static unsigned images,payloadReads;
static uint32_t saved;
static bool restore;
static void observe(UInt64 at,UInt64 n){
    if(at>=kRXBuffers)++payloadReads;
    if(at!=offset||n!=kDescriptorBytes)return;
    ++images;
    if(images!=1)return;
    const uint32_t zero=0;
    auto *status=deviceRXBytes()+offset+word;
    std::memcpy(&saved,status,4);
    assert(saved&1U);
    std::memcpy(status,&zero,4);
}
static void observeTransient(UInt64 at,UInt64 n){
    if(at==offset+word&&n==4&&!images&&!restore){
        const uint32_t zero=0;
        auto *status=deviceRXBytes()+offset+word;
        std::memcpy(&saved,status,4);assert(saved&1U);
        std::memcpy(status,&zero,4);restore=true;
    }else if(at==offset&&n==kDescriptorBytes){
        ++images;
        if(restore)std::memcpy(deviceRXBytes()+offset+word,&saved,4);
        restore=false;
    }
}
static void inject(bool tx,unsigned index,bool transient){
    offset=(tx?kTXDescriptor:0)+index*kDescriptorBytes;
    word=tx?AthFamilyLegacyTxDoneOffset:AthFamilyLegacyRxDoneOffset;
    images=payloadReads=saved=0;restore=false;
    dmaReadObserver=transient?observeTransient:observe;
}
static void scan(Peer &p,bool tx){
    p.req.channel=1;p.req.flags=tx?unsigned(Ath9kScanActive):0U;
    assert(!p.device.controlRequest(Ath9kScan,p.req,p.reply));
    p.tick();
    if(tx){
        for(unsigned i=0;i<10&&!deviceRXBytes()[kTXBuffer];++i)p.tick();
        assert(deviceRXBytes()[kTXBuffer]==0x40&&familyFixtureTXDepth(0));
    }
}
static void check(){
    for(auto id:{0x002e,0x002d})for(bool indirect:{false,true}){
        Peer p;p.start(id,1,false,false,Peer::Interrupt::Default,false,indirect);
        scan(p,true);
        const auto generation=p.reply.generation;
        const auto syncs=rxSyncOut;
        // The NIC has written TX DONE but QCU still owns this slot.
        uint32_t done=indirect?1U|(3U<<21):1U;
        std::memcpy(deviceRXBytes()+kTXDescriptor+AthFamilyLegacyTxDoneOffset,&done,4);
        p.tick(1);
        assert(p.reply.scanning&&familyFixtureTXDepth(0));
        familyFixtureTX(deviceRXBytes()+kTXDescriptor,true);
        inject(true,0,false);
        const auto writes=dmaWrites;
        p.tick(1);
        assert(images==1&&!payloadReads&&dmaWrites==writes&&p.reply.scanning&&!p.reply.lastError[0]);
        dmaReadObserver=nullptr;
        std::memcpy(deviceRXBytes()+offset+word,&saved,4);
        p.tick(1);
        // Cycle the 128-slot ring and exercise the same intermittent read
        // after 195 RX completions, with the preceding descriptor withheld.
        for(unsigned i=0;i<195;++i){
            p.rxIndex%=kLegacyRXSlots;p.postBeacon(false);p.tick(1);
        }
        inject(false,p.rxIndex,false);
        p.postBeacon(false);
        const auto before=dmaWrites;
        p.tick(1);
        assert(images==1&&!payloadReads&&dmaWrites==before&&p.reply.scanning&&!p.reply.lastError[0]);
        dmaReadObserver=nullptr;
        std::memcpy(deviceRXBytes()+offset+word,&saved,4);
        p.tick(1);
        assert(p.reply.generation==generation&&rxSyncOut==syncs&&dmaWrites==before+2);
        assert(!p.device.controlRequest(Ath9kCancelScan,p.req,p.reply));
        assert(p.count("Ath9kFamilyTXCompleted")==1&&p.count("Ath9kFamilyRXDescriptors")==196);
        assert(p.count("Ath9kFamilyTXStatusDeferred")==1&&p.count("Ath9kFamilyTXStatusBusy")==1);
        assert(p.count("Ath9kFamilyRXStatusDeferred")==1&&!p.count("Ath9kFamilyRXDMAInvalid"));
        p.connect(true,true);
        uint8_t packet[2048];
        const auto n=Peer::wrap(v_m1,sizeof(v_m1),packet,1);
        inject(false,p.rxIndex,true);
        p.receive(packet,n);
        assert(images==2&&!p.link);
        dmaReadObserver=nullptr;
        const auto m3=Peer::wrap(v_m3,sizeof(v_m3),packet,2);
        p.receive(packet,m3);
        p.finishTX(); // M2 acknowledged, now wait for M4.
        assert(!p.link);
        inject(true,0,false);
        p.finishTX();
        assert(images==1&&!p.link&&p.reply.phase!=Ath9kRadioError);
        dmaReadObserver=nullptr;
        std::memcpy(deviceRXBytes()+offset+word,&saved,4);
        inject(true,0,true);
        p.tick(1);
        assert(images==2&&p.link);
        dmaReadObserver=nullptr;
        p.tick(1000);
        assert(p.count("Ath9kFamilyTXStatusRecovered")==1&&p.count("Ath9kFamilyRXStatusRecovered")==1);
        assert(!p.count("Ath9kFamilyTXStatusInvalidRecords")&&!p.count("Ath9kFamilyRXStatusInvalidRecords"));
        p.stop();
    }
    // A ready successor alone cannot establish loss. Delay the first
    // completion until the second image is sampled, then repeat with a
    // real hole. No payload may be read for a discarded fragment chain.
    for(bool late:{false,true}){
        Peer p;p.start(0x002e);
        scan(p,false);
        p.postBeacon(false);p.postBeacon(false);
        const uint32_t zero=0;
        std::memcpy(&saved,deviceRXBytes()+AthFamilyLegacyRxDoneOffset,4);
        assert(saved&1U);
        std::memcpy(deviceRXBytes()+AthFamilyLegacyRxDoneOffset,&zero,4);
        payloadReads=0;restore=late;
        dmaReadObserver=[](UInt64 at,UInt64 n){
            if(at>=kRXBuffers)++payloadReads;
            if(restore&&at==kDescriptorBytes&&n==kDescriptorBytes){
                std::memcpy(deviceRXBytes()+AthFamilyLegacyRxDoneOffset,&saved,4);
                restore=false;
            }
        };
        p.tick(1);
        dmaReadObserver=nullptr;
        assert(!restore&&payloadReads==(late?2U:0U)&&p.reply.scanning);
        p.postBeacon(false);p.tick(1);
        assert(!p.device.controlRequest(Ath9kCancelScan,p.req,p.reply));
        assert(p.count("Ath9kFamilyRXDescriptors")==3&&p.count("Ath9kFamilyRXDrainPeak")>=2);
        assert(p.count("Ath9kFamilyRXLostDone")==unsigned(!late));
        assert(p.count("Ath9kFamilyRXDMAInvalid")==unsigned(late?0:2));
        p.stop();
    }
    // A permanently invalid image or an unprogrammed series must never
    // turn into an ACK, even if the NIC reports success in status1.
    for(unsigned fault:{0U,1U,2U,3U}){
        Peer p;p.start(0x002e);
        const bool tx=fault<2;
        scan(p,tx);
        if(tx)familyFixtureTX(deviceRXBytes()+kTXDescriptor,true);
        else p.postBeacon(false);
        const uint32_t bad=fault==0?1U|(3U<<21):UINT32_MAX;
        if(fault==3)failDMAReadAt=dmaReads+2;
        else std::memcpy(deviceRXBytes()+(tx?kTXDescriptor+AthFamilyLegacyTxDoneOffset:
            size_t(AthFamilyLegacyRxDoneOffset)),&bad,4);
        p.tick(1);failDMAReadAt=0;
        assert(p.reply.phase==Ath9kRadioError&&!p.link&&!(pciCommand&4));
        assert(!p.count("Ath9kFamilyTXCompleted")&&!p.count("Ath9kFamilyRXDescriptors"));
        assert(p.stateIs(tx?"Ath9kFamilyTXStatusFault":"Ath9kFamilyRXStatusFault",
               fault==0?"unprogrammed-final-series":fault==3?"descriptor-read-short":"invalid-done-word"));
        if(fault==0)assert(p.count("Ath9kFamilyTXStatusReadRetries")==kLegacySnapshotAttempts-1);
        p.stop();
    }
    puts("AR9287 PCI/PCIe: legacy RX/TX unstable DONE, busy QCU, ring wrap, WPA2 M4, direct/indirect DMA and fail-closed status tests passed");
}
}
namespace Initial9287 {
static void begin(Peer &p,bool wide=false){
    p.req.channel=1;p.req.powerLimitTwiceDb=20;
    p.req.security=Ath9kWPA2PSK;p.req.flags=Ath9kHT20|(wide?uint32_t(Ath9kHT40Plus):0U);
    p.req.ssidLength=3;std::memcpy(p.req.ssid,"AP1",3);
    std::memcpy(p.req.bssid,v_ap,6);std::memcpy(p.req.pmk,v_pmk,sizeof(v_pmk));
    assert(!p.device.controlRequest(Ath9kConnect,p.req,p.reply));
    p.tick(1);
    assert(p.reply.phase==Ath9kConnecting&&!p.reply.iqValid&&!familyFixtureTriggers9287());
}
static void blocked(Peer &p,const char *stage){
    assert(p.reply.phase==Ath9kRadioError&&!p.link&&!(pciCommand&4));
    assert(p.stateIs("Ath9kFamilyInitialCalStage",stage));
    assert(p.count("Ath9kFamilyLastCalibrationErrno")&&p.count("Ath9kFamilyTXCompleted")==0);
    assert(properties["Ath9kFamilyBuffersRetained"]==kOSBooleanFalse);
    p.stop();
}
static void check(){
    for(bool wide:{false,true}){
        Peer p;p.start(wide?0x002d:0x002e);familyFixtureWatch9287(false);begin(p,wide);
        for(unsigned i=0;i<14;++i)p.tick();
        assert(!p.reply.iqValid&&!familyFixtureTriggers9287());
        // A frame with a bad FCS cannot be the first usable RX sample.
        p.postBeacon(true,true);
        const uint32_t bad=5;
        std::memcpy(deviceRXBytes()+AthFamilyLegacyRxDoneOffset,&bad,4);
        p.tick();assert(!p.reply.iqValid&&!familyFixtureTriggers9287());
        p.beacon(true,true);
        for(unsigned i=0;i<4&&!p.reply.iqValid;++i)p.tick();
        assert(p.reply.iqValid&&p.stateIs("Ath9kFamilyInitialCalStage","complete"));
        assert(p.count("Ath9kFamilyInitialCalNFSamples")==5&&p.count("Ath9kFamilyInitialCalIQStarts")==1);
        assert(p.count("Ath9kFamilyInitialCalNFRefreshes")==1);
        assert(p.count("Ath9kFamilyInitialCalRXMask")==3&&p.count("Ath9kFamilyInitialCalCalMask")==3);
        assert((p.count("Ath9kFamilyInitialCalTriggerAGC")&0x28002U)==0x8000U);
        assert(p.count("Ath9kFamilyInitialCalADCStarts")==unsigned(wide));
        assert(p.count("Ath9kFamilyInitialCalValidMask")==unsigned(wide?6:4));
        assert(familyFixtureTriggers9287()==(wide?2U:1U));
        p.beacon(true,true);assert(deviceRXBytes()[kTXBuffer]==0xb0);
        p.finishTX();p.stop();
    }
    for(unsigned mode:{0U,1U,2U,3U,4U,5U,6U}){
        Peer p;p.start(0x002e);familyFixtureWatch9287(true);begin(p);
        p.beacon(true,true);
        for(unsigned i=0;i<15;++i)p.tick();
        assert(!p.reply.iqValid&&familyFixtureTriggers9287()==1);
        p.beacon(true,true);
        if(mode==5)familyFixtureKeepTrigger();
        if(mode==0)familyFixtureWatch9287(false); // Done before a late poll.
        p.tick(30001);
        if(mode==0){
            assert(p.reply.iqValid&&familyFixtureTriggers9287()==1);
            p.stop();continue;
        }
        if(mode==5){
            assert(familyFixtureTriggers9287()==1);
            blocked(p,"trigger-stop");continue;
        }
        assert(!p.reply.iqValid&&familyFixtureTriggers9287()==1);
        p.tick(2200);
        assert(p.reply.phase==Ath9kConnecting&&!p.reply.iqValid&&deviceRXBytes()[kTXBuffer]==0);
        if(mode==3){
            p.tick(8000);assert(familyFixtureTriggers9287()==1);
            blocked(p,"retry-rx");continue;
        }
        if(mode==6){
            assert(!p.device.controlRequest(Ath9kDisconnect,p.req,p.reply));
            p.status();assert(!p.link&&!(pciCommand&4)&&familyFixtureTriggers9287()==1);
            p.stop();continue;
        }
        p.beacon(true,true);p.tick(2760);
        assert(familyFixtureTriggers9287()==1&&deviceRXBytes()[kTXBuffer]==0);
        p.tick(); // Refresh NF after five seconds and a new frame.
        assert(familyFixtureTriggers9287()==1);
        if(mode==4){
            familyFixtureHoldNFMeasurement();p.tick(2010);
            assert(familyFixtureTriggers9287()==1);blocked(p,"nf-refresh");continue;
        }
        p.tick();assert(familyFixtureTriggers9287()==2&&!p.reply.iqValid);
        if(mode==1){
            familyFixtureWatch9287(false);p.tick();
            assert(p.reply.iqValid&&p.count("Ath9kFamilyInitialCalRetries")==1);
            assert(p.count("Ath9kFamilyInitialCalNFRefreshes")==2);
            assert(p.count("Ath9kFamilyInitialCalFirstTimeoutTiming")==0x0491a000U);
            assert(p.count("Ath9kFamilyInitialCalTimeouts")==1&&p.count("Ath9kFamilyInitialCalIQCCK")==1);
            p.stop();
        }else{
            p.tick(30001);
            assert(p.count("Ath9kFamilyInitialCalTimeouts")==2);
            assert(familyFixtureTriggers9287()==2&&!std::strcmp(p.reply.lastError,"family-9287-calibration-iq"));
            blocked(p,"iq");
        }
    }
    {
        Peer p;p.start(0x002e);familyFixtureWatch9287(false);begin(p);
        for(unsigned i=0;i<15;++i)p.tick();
        p.tick(10001);assert(!familyFixtureTriggers9287());blocked(p,"waiting-rx");
    }
    {
        Peer p;p.start(0x002e);familyFixtureWatch9287(false);familyFixtureHoldNFLoad(true);begin(p);
        p.tick(2050);assert(!familyFixtureTriggers9287());blocked(p,"nf-load");
    }
    {
        Peer p;p.start(0x002e);familyFixtureWatch9287(false);begin(p);
        p.tick();familyFixtureHoldNFMeasurement();p.tick(10001);
        assert(!familyFixtureTriggers9287());blocked(p,"nf-measure");
    }
    {
        Peer p;p.start(0x002e);familyFixtureWatch9287(false);begin(p);
        assert(familyFixtureWrite(true,0x9c14,0));
        p.beacon(true,true);
        for(unsigned i=0;i<15;++i)p.tick();
        p.beacon(true,true);p.tick(5000);p.tick();p.tick();
        assert(familyFixtureTriggers9287()==2&&p.count("Ath9kFamilyInitialCalInvalidIQ")==2);
        blocked(p,"iq");
    }
    {
        Peer p;p.start(0x002e);familyFixtureWatch9287(false);begin(p);
        assert(familyFixtureWrite(true,0x99f0,UINT32_MAX));
        p.tick();
        assert(p.count("Ath9kFamilyLastFailedRegister")==0x99f0);
        blocked(p,"nf-load");
    }
    {
        Peer p;p.start(0x002e);familyFixtureWatch9287(false);begin(p);
        for(unsigned i=0;i<9;++i)p.tick();
        familyFixtureHoldNFMeasurement();p.tick(2001);
        assert(!familyFixtureTriggers9287());blocked(p,"nf-refresh");
    }
    {
        Peer p;p.start(0x002e);familyFixtureWatch9287(false);begin(p);
        assert(familyFixtureWrite(true,0xa39c,1));
        p.beacon(true,true);
        for(unsigned i=0;i<15&&p.reply.phase!=Ath9kRadioError;++i)p.tick();
        assert(!familyFixtureTriggers9287());blocked(p,"chain-mask");
    }
    puts("AR9287: final NF refresh, verified stop, delayed retry with live RX, cancellation and chain masks passed");
    for(unsigned id:{0x002e,0x002d})for(unsigned mode:{0U,1U,2U,3U,4U}){
        Peer p;p.start(id);familyFixtureWatch9287(true);begin(p);
        p.beacon(true,true);
        for(unsigned i=0;i<15;++i)p.tick();
        assert(familyFixtureTriggers9287()==1);
        // A beacon on the channel from another AP is not enough.
        uint8_t other[6];std::memcpy(other,v_ap,6);other[5]^=1;
        p.postBeacon(true,true,false,0,false,0,0,other);p.tick(1600);p.tick();
        assert(!p.reply.iqValid&&!p.link&&deviceRXBytes()[kTXBuffer]==0);
        assert(properties["Ath9kFamilyStationReady"]!=kOSBooleanTrue);
        p.beacon(true,true);
        if(mode==4){
            assert(familyFixtureWrite(true,0xa39c,1));p.tick();
            blocked(p,"iq-guard");continue;
        }
        p.tick();
        assert(properties["Ath9kFamilyStationReady"]==kOSBooleanTrue);
        assert(properties["Ath9kFamilyInitialCalIQDeferred"]==kOSBooleanTrue);
        assert(properties["Ath9kFamilyCalibrationReady"]==kOSBooleanFalse);
        assert(!p.reply.iqValid&&!p.reply.linkUp);
        p.exchangeAssociation(true,true);
        p.authorizeWPA2();
        assert(!p.reply.iqValid&&p.reply.linkUp);
        Ath9k::CCMP::State ap;ap.pairwise.install(v_ptk+32);
        auto traffic=[&](uint16_t sequence){
            uint8_t packet[64]={},raw[2048],encrypted[2048];
            std::memcpy(packet,v_sta,6);std::memcpy(packet+6,v_ap,6);packet[12]=8;packet[14]=0x41;
            const auto bytes=Peer::wrap(packet,sizeof(packet),raw,sequence);
            const auto secured=Ath9k::CCMP::encrypt(ap,raw,bytes,encrypted,sizeof(encrypted));
            assert(secured);
            const auto before=p.delivered;
            p.rxIndex%=kLegacyRXSlots;
            p.receive(encrypted,secured);
            assert(p.delivered==before+1&&p.deliveredOrder[before]==0x41);
            std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);
            assert(p.device.networkOutput(packet,sizeof(packet))&&(deviceRXBytes()[kTXBuffer+1]&0x40U));
            p.finishTX();
        };
        traffic(4);
        if(mode==1)familyFixtureWatch9287(false);
        if(mode==2)familyFixtureKeepTrigger();
        if(mode==3){
            assert(familyFixtureWrite(true,0x9c14,0));
            familyFixtureWatch9287(false);
        }
        for(unsigned i=0;i<800&&p.link;++i){
            p.rxIndex%=kLegacyRXSlots;
            p.postBeacon(true,true);p.tick(100);
        }
        if(mode>=2){
            assert(!p.link&&!p.reply.iqValid&&p.reply.phase==Ath9kRadioError&&!(pciCommand&4));
            assert(p.stateIs("Ath9kFamilyInitialCalStage",mode==2?"trigger-stop":"iq-invalid"));
            p.stop();continue;
        }
        assert(p.link&&p.reply.linkUp&&p.reply.iqValid==(mode==1));
        assert(p.stateIs("Ath9kFamilyInitialCalStage",mode?"complete":"iq-stopped"));
        assert(p.count("Ath9kFamilyInitialCalValidMask")==unsigned(mode?4:0));
        assert(p.count("Ath9kFamilyInitialCalTimeouts")==unsigned(!mode));
        assert(familyFixtureTriggers9287()==1);
        traffic(5);
        p.disconnect();
        familyFixtureWatch9287(false);
        p.connect(true,true);p.authorizeWPA2();
        assert(p.reply.iqValid&&familyFixtureTriggers9287()==2);
        assert(properties["Ath9kFamilyInitialCalIQDeferred"]==kOSBooleanFalse);
        p.disconnect();p.stop();
    }
    puts("AR9287: deferred IQ, live target beacon, WPA2, protected RX/TX, late completion, verified stop, failed stop, invalid IQ and fresh reset passed");
    // Exercise a new calibration after a real disconnect in the adapter model.
    for(unsigned id:{0x002e,0x002d}){
        Peer p;p.start(id);
        p.scanToCompletion(false);
        familyFixtureWatch9287(false);
        p.connect(true,true);
        p.authorizeWPA2();
        assert(familyFixtureTriggers9287()==1);
        for(unsigned i=0;i<1194;++i){
            p.rxIndex%=kLegacyRXSlots;
            p.postBeacon(true,true);p.tick(25);
            assert(p.reply.linkUp&&p.reply.iqValid&&p.reply.phase==Ath9kConnected);
        }
        assert(!p.count("Ath9kFamilyRXDMAInvalid")&&p.count("Ath9kFamilyTXCompleted")>0);
        p.disconnect();
        p.connect(true,true);p.authorizeWPA2();assert(familyFixtureTriggers9287()==2);
        assert(p.count("Ath9kFamilyInitialCalNFSamples")==5);
        p.disconnect();p.stop();
    }
    puts("AR9287: scan, WPA2 HT20, 1194 simulated beacons and a new connection passed on PCI and PCIe");
    puts("AR9287: RX before IQ, 5 NF samples, HT40 ADC DC, bounded retry and safe failure passed");
}
}

static void auditBA(uint16_t id,bool indirect,int mode){
 Peer p;p.start(id,2,false,false,Peer::Interrupt::Default,false,indirect);
 p.peerMCS=1U<<7;p.peerAMPDU=3;
 p.connect(false,true);
 uint8_t packet[128]={};
 std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
 p.submitWindow(packet);
 auto *d=deviceRXBytes()+kTXDescriptor,*data=deviceRXBytes()+kTXBuffer;
 const auto seq=[&](unsigned index)->unsigned{return Station::le16(data+kBufferBytes*index+22)>>4;};
 const bool serial=Ath9k::ar9287Station(p.device._chip);
 assert(familyFixtureAggregate(d,true)&&familyFixtureAggregate(d+((p.edma||serial)?31:63)*kDescriptorBytes,false));
 const auto errors=p.count("Ath9kFamilyTXNoACKs"), retries=p.count("Ath9kFamilyTXAggregateRetries");
 for(unsigned i=0;i<(serial?1U:2U);++i){
  auto *status=p.edma?deviceRXBytes()+kStatusRing+p.txStatus*AthFamilyTxStatusBytes:d+(i*32+31)*kDescriptorBytes;
  if(!i&&(mode==2||mode==3))familyFixtureTXOutcome(status,mode==2?1:2,0);
  else {
   familyFixtureTXBA(status,0,seq(i*32),!i&&mode==4?0:0xffffffffU);
   if(!i&&mode==1){
    uint32_t failure=2; // AR_ExcessiveRetries with AR_FrmXmitOK clear
    std::memcpy(status+(p.edma?12:60),&failure,4);
   }
  }
  if(p.edma)p.txStatus=(p.txStatus+1)%AthFamilyTxStatusCount;
 }
 p.tick(1);p.tick(1000);
 assert(p.link&&p.count("Ath9kFamilyTXRecoveryAttempts")==0);
 assert(p.count("Ath9kFamilyTXAggregateRetries")-retries==(mode?32U:0U));
 assert(p.count("Ath9kFamilyTXNoACKs")-errors==(mode?32U:0U));
 assert(p.count("Ath9kFamilyTXContradictoryBA")==unsigned(mode==1));
 assert(p.count("Ath9kFamilyTXMissingBA")==unsigned(mode==2));
 assert(p.count("Ath9kFamilyTXFailedAggregates")==unsigned(mode!=0));
 assert(p.count("Ath9kFamilyTXEmptyBA")==unsigned(mode==4));
 assert(p.count("Ath9kFamilyTXCompleteBA")==unsigned(serial?1:2)-unsigned(mode!=0));
 assert(!p.count("Ath9kFamilyTXPartialBA"));
 p.stop();
}
static void retryMatrix(uint16_t id,bool indirect,unsigned missing){
 Peer p;p.start(id,2,false,false,Peer::Interrupt::Default,false,indirect);
 p.peerMCS=1U<<7;p.peerAMPDU=3;p.connect(false,true);
 uint8_t packet[128]={};
 std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
 p.submitWindow(packet);
 auto *d=deviceRXBytes()+kTXDescriptor,*data=deviceRXBytes()+kTXBuffer;
 const auto seq=[&](unsigned index)->unsigned{return Station::le16(data+kBufferBytes*index+22)>>4;};
 const bool serial=Ath9k::ar9287Station(p.device._chip);
 assert(familyFixtureAggregate(d,true)&&familyFixtureAggregate(d+((p.edma||serial)?31:63)*kDescriptorBytes,false));
 for(unsigned i=0;i<(serial?1U:2U);++i){
  auto *status=p.edma?deviceRXBytes()+kStatusRing+p.txStatus*AthFamilyTxStatusBytes:d+(i*32+31)*kDescriptorBytes;
  familyFixtureTXBA(status,0,seq(i*32),i?0xffffffffU:0xffffffffU<<missing);
  if(p.edma)p.txStatus=(p.txStatus+1)%AthFamilyTxStatusCount;
 }
 p.tick(1);p.tick(1000);
 auto retry=p.count("Ath9kFamilyTXAggregateRetries"),group=p.count("Ath9kFamilyTXRetryAggregateMPDUs");
 assert(p.link&&retry==missing&&!p.count("Ath9kFamilyTXTimeouts"));
 assert(group==(missing>1?missing:0));
 if(serial)assert(p.count("Ath9kFamilyTXAggregateInFlightPeak")==1);
 p.stop();
}
static void splitRX(uint16_t id,bool indirect){
 Peer p;p.start(id,2,false,false,Peer::Interrupt::Default,false,indirect);
 p.connect(false,true);
 uint8_t packet[64]={},wire[2048]={};
 std::memcpy(packet,v_sta,6);std::memcpy(packet+6,v_ap,6);packet[12]=8;packet[14]=0x61;
 const auto n=Peer::wrap(packet,sizeof(packet),wire,41);
 p.postRX(wire,24,false,false,true);p.tick();
 p.postRX(wire+24,17,false,false,true);p.tick();
 assert(!p.delivered);
 p.postRX(wire+41,n-41);p.tick();p.tick(1000);
 assert(p.delivered==1&&p.deliveredOrder[0]==0x61&&p.count("Ath9kFamilyRXDMAAssembled")==1);
 const auto prior=p.count("Ath9kFamilyRXDMAInvalid");
 p.postRX(wire,2048,false,false,true);p.postRX(wire,2048,false,false,true);
 p.postRX(wire,n);p.tick();p.tick(1000);
 assert(p.delivered==1&&p.count("Ath9kFamilyRXDMAInvalid")>prior);
 p.stop();
}
static void auditCases(){
    observationTest();
    for(const auto id:{0x002e,0x0034}){
        Peer p;p.start(id,1,false,false,Peer::Interrupt::Default,false,false,false,true);
        p.peerMCS=1U<<7;p.connect(false,true);p.tick(1000);
        assert(p.link&&p.count("Ath9kFamilyDynAckTimeoutUs")>0);
        assert(properties["Ath9kFamilyDynAckActive"]==kOSBooleanTrue);
        for(unsigned j=0;j<24;++j){p.postBeacon(false,true);p.tick(250);}
        assert(p.link&&p.count("Ath9kFamilyDynAckIdleRestores")==1);
        assert(properties["Ath9kFamilyDynAckActive"]==kOSBooleanFalse);
        assert(p.device.getProperty("Ath9kFamilyRXStatusInvalidRecords")&&!p.count("Ath9kFamilyRXStatusInvalidRecords"));
        p.disconnect();p.stop();
    }
    puts("DynACK: opted-in HT station and RX telemetry on legacy and EDMA passed");
    for(const auto id:{0x002e,0x002a,0x0034})for(bool bounce:{false,true})for(bool ack:{false,true}){
        Peer p;p.start(id,1,false,false,Peer::Interrupt::Default,false,bounce);
        p.aggregateRetryLimit(ack);p.stop();
    }
    puts("WPA2 retries: ADDBA extensions, PN, MIC, BAR and DELBA passed on AR9287/AR9280/AR9462");
    for(auto id:{0x0023,0x0024,0x0027,0x0029,0x002a,0x002b,0x002d,0x002e,0x0030,0x0032,0x0033,0x0034,0x0036,0x0037})
        for(bool indirect:{false,true}){
            for(unsigned n:{1U,4U,16U})retryMatrix(id,indirect,n);
            splitRX(id,indirect);
        }
    puts("84 retry selections and 28 split RX / oversize checks passed");
    for(auto id:{0x0023,0x0024,0x0027,0x0029,0x002a,0x002b,0x002d,0x002e,0x0030,0x0032,0x0033,0x0034,0x0036,0x0037})
        for(bool indirect:{false,true})for(int mode=0;mode<5;++mode)auditBA(id,indirect,mode);
    puts("Block Ack: 140 cases on 14 HT IDs, direct/indirect DMA passed");
    for(auto id:{0x0034,0x0036})for(bool indirect:{false,true}){
        Peer p;p.start(id,2,false,false,Peer::Interrupt::Default,false,indirect,true);
        p.connect(false,true);
        const auto start=p.count("Ath9kFamilyMCIUpdates");
        for(unsigned k=0;k<17;++k){
            uint32_t gpm=0;
            assert(familyFixtureRead(true,0x1824,&gpm));
            auto *msg=deviceRXBytes()+kMCIOffset+256+((gpm>>16)%16)*16;
            msg[4]=12;msg[5]=5;msg[6]=2;msg[7]=3;msg[8]=1;
            assert(familyFixtureWrite(true,0x1824,(gpm&65535)|((((gpm>>16)+1)%16)<<16)));
            for(int i=0;i<12;++i){p.tick(100);if(i%3==0)p.beacon(false,true);}
            assert(msg[4]==0xfe&&p.link);
            assert(p.count("Ath9kFamilyMCIMessages")==k+1&&p.count("Ath9kFamilyMCIUpdates")==start+k+1);
        }
        assert(p.count("Ath9kFamilyMCIPriority")>0);
        p.stop();
    }
    puts("MCI: 17 slots including ring wrap on AR9462 and AR9565 with direct/indirect DMA passed");
    for(unsigned mode:{0U,1U,2U,3U,4U}){
        Peer p;IOPCIDevice bridge;
        p.provider.testProvider=&bridge;
        p.provider.testASPM=2;bridge.testASPM=mode==1?1:mode==2?0xff:2;
        p.start(mode==3?0x002b:0x0034,1,false,false,Peer::Interrupt::Default,false,false,mode==3);
        assert(properties["Ath9kFamilyASPMEnabled"]==((!mode||mode==4)?kOSBooleanTrue:kOSBooleanFalse));
        if(mode==4){
            assert(p.device.setPowerState(0,&p.device)==kIOPMAckImplied);
            bridge.testASPM=0;
            assert(p.device.setPowerState(1,&p.device)==kIOPMAckImplied);
            assert(properties["Ath9kFamilyASPMEnabled"]==kOSBooleanFalse);
        }
        p.stop();
    }
    puts("ASPM: matching, asymmetric, missing bridge, AR9285 coexistence and changed wake policy passed");
    for(auto id:{0x002e,0x0032}){
        Peer p;p.start(id);p.connect(false,true);
        auto inject=[&](unsigned kind){
            familyFixtureTimeoutIRQ(kind);p.tick(1000);familyFixtureTimeoutIRQ(0);
            assert(p.link);p.beacon(false,true);
        };
        inject(2);
        assert(p.count("Ath9kFamilyIRQCST")==1&&!p.count("Ath9kFamilyIRQGTT"));
        for(unsigned n=0;n<5;++n)inject(1);
        assert(p.count("Ath9kFamilyIRQGTT")==unsigned(p.edma?5:0));
        assert(p.count("Ath9kFamilyIRQGTTChecks")==unsigned(p.edma));
        assert(!p.count("Ath9kFamilyIRQRecoveryAttempts"));
        p.stop();
    }
    puts("Interrupts: independent GTT/CST and MAC liveness check passed");
    for(unsigned mode:{0U,1U,2U}){
        Peer p;p.start(0x002e);p.connect(true,true);p.authorizeWPA2();
        uint8_t packet[128]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        for(unsigned iteration=0;iteration<2;++iteration){
            assert(p.device.networkOutput(packet,sizeof(packet)));
            if(mode==2){
                failDMAReadAt=dmaReads+1;p.tick(1);failDMAReadAt=0;
            }else p.tick(unsigned(kTXStallMs)+1);
            assert(!p.link&&!(pciCommand&4)&&!familyFixtureHostResetsWithBME());
            if(!iteration){p.completeAssociation(true,true,false);p.authorizeWPA2();}
        }
        assert(p.stateIs("Ath9kRecoveryState","family-recovery-wait"));
        if(mode==0){
            assert(p.device.setPowerState(0,&p.device)==kIOPMAckImplied);
            assert(timerDeadlines.empty()&&!(pciCommand&4));
            assert(p.device.networkEnable(false));
            assert(p.device.setPowerState(1,&p.device)==kIOPMAckImplied);
            p.status();assert(p.reply.phase==Ath9kIdle&&timerDeadlines.empty());
        }else if(mode==1){
            assert(p.device.networkEnable(false)&&timerDeadlines.empty());
            assert(!p.link&&!(pciCommand&4));
        }else{
            p.tick(2000);p.completeAssociation(true,true,false);p.authorizeWPA2();
            assert(p.link&&p.count("Ath9kFamilyDMARecoveries")==2);
        }
        p.stop();
    }
    puts("AR9287: timer cancellation on sleep and network disable, delayed DMA recovery with WPA2 passed");
}

struct QueueEstimateTest {
#include "adapter_power_csa.inc"
#include "adapter_station_b7.inc"
#include "adapter_station_b8.inc"
#include "adapter_station_100.inc"
    static void parallelBAR(uint16_t id,bool independent){
        Peer p;p.start(id);p.peerMCS=255;p.peerAMPDU=3;p.connect(false,true);
        auto &s=*p.device._familyStation;
        assert(s.blockAckReady()&&s.regularTX()&&!s.txInFlight&&!s.txCount);
        s.individualBAR=independent;
        auto &ba=s.blockAck.transmit(0);ba.active=true;ba.window=64;
        auto &q=s.txQueues[0];
        auto &head=q.slots[0];head={};head.tid=0;head.sequence=4095;head.members=1;
        q.used=1;
        uint8_t packet[120]={0x88,1};packet[4]=2;
        Station::put16(packet+22,4095U<<4);
        assert(s.queueFrame(packet,sizeof(packet),false));
        assert(!s.queueBAR(q,head,0)); // Retry immediately before the wrap.
        Station::put16(s.queuedTX().bytes+22,0);
        assert(s.queueBAR(q,head,0));
        q.used=0;packet[24]=6;
        assert(s.queueFrame(packet,sizeof(packet),false));
        assert(s.submit(s.now())&&familyFixtureTXDepth(0)==1);
        assert(s.activeBAR()&&s.txControlActive!=independent);
        assert(familyFixtureTXDepth(3)==unsigned(independent));
        assert(s.txCount==(independent?1:2)&&s.aggregateTID(s.queuedTX())==0);
        assert(s.barIndependent==unsigned(independent)&&s.barConcurrent==unsigned(independent));
        if(independent){
            auto *status=deviceRXBytes()+(p.edma?kStatusRing+p.txStatus*AthFamilyTxStatusBytes:
                kTXDescriptor+3*kTXDescriptorsPerQueue*kDescriptorBytes);
            familyFixtureTXOutcome(status,1,3);
            if(p.edma)p.txStatus=(p.txStatus+1)%AthFamilyTxStatusCount;
            p.tick(1);
            assert(!familyFixtureTXDepth(3)&&s.txCount==1&&s.activeBAR());
        }
        p.finishTX(true,1);
        assert(!s.activeBAR()&&ba.active&&familyFixtureTXDepth(0)==1);
        p.finishTX(true,1);
        if(!independent){
            auto *status=deviceRXBytes()+(p.edma?kStatusRing+p.txStatus*AthFamilyTxStatusBytes:
                kTXDescriptor+3*kTXDescriptorsPerQueue*kDescriptorBytes);
            familyFixtureTXOutcome(status,1,3);
            if(p.edma)p.txStatus=(p.txStatus+1)%AthFamilyTxStatusCount;
            p.tick(1);
        }
        assert(!s.txCount&&!s.txInFlight);
        s.csaPending=true;assert(!s.regularTX());s.csaPending=false;
        s.servicePeriod=true;assert(!s.regularTX());s.servicePeriod=false;
        p.stop();
    }
    static void rateBudget(){
        Peer p;p.start(0x002e);p.peerMCS=255;p.peerAMPDU=3;p.connect(false,true);
        auto &s=*p.device._familyStation;
        auto &ba=s.blockAck.transmit(0);ba.active=true;ba.window=64;
        s.station.htPeer.maximumAggregate=65535;
        uint8_t packet[650]={0x88,1};packet[4]=2;
        for(unsigned i=0;i<14;++i){
            Station::put16(packet+22,uint16_t(i<<4));
            assert(s.queueFrame(packet,sizeof(packet),false));
        }
        using StationType=Ath9kFamilyStation;
        StationType::ActiveTX plan={};plan.ht.used=3;
        for(unsigned i=0;i<3;i++){
            plan.ht.series[i].rate=plan.descriptor.rates[i]=i==0?0x87:i==1?0x86:0x80;
            plan.ht.series[i].tries=plan.descriptor.tries[i]=1;
        }
        StationType::BuiltAggregate base={},guarded={},again={};
        auto build=[&](StationType::BuiltAggregate &batch){
            return s.buildAggregate(0,0,0,plan,0,batch)==StationType::AggregateResult::Submitted;
        };
        assert(build(base)&&base.trimmed&&!base.capped&&base.fullBytes>0);
        ba.batch.delivery(8,0);ba.batch.delivery(8,1);
        assert(build(guarded)&&guarded.capped&&!guarded.trimmed&&guarded.sent>=2&&guarded.sent<base.sent);
        assert(guarded.total==base.fullBytes&&guarded.candidateBytes==base.total);
        assert(s.txQueues[0].slots[0].ht.used==3&&!s.txInFlight);
        s.preserveSeries=false;assert(build(again)&&again.total==base.total);
        s.preserveSeries=true;plan.ht.probe=true;assert(!build(again));
        plan.ht.probe=false;ba.batch.delivery(8,8);ba.batch.delivery(8,8);
        assert(build(again)&&again.total==base.total);
        s.txCount=0;p.stop();
    }
    static void stallClock(bool rxProgress){
        Peer p;p.start(0x002e);p.connect(false,true);
        auto &s=*p.device._familyStation;
        uint8_t tx[88]={0x88,1};tx[4]=2;
        assert(s.queueFrame(tx,sizeof(tx),false)&&s.submit(s.now()));
        assert(s.txInFlight==1);
        const auto begin=s.txQueues[0].progressAt;
        assert(familyFixtureWrite(true,0x804c,10000));
        assert(familyFixtureWrite(true,0xa00,1));
        s.probeStall(0,begin+480);
        s.probeStall(0,begin+980);
        if(rxProgress)++s.rxDescriptors;
        s.captureQueue(0,begin+1500,true);
        assert(s.queueFault.valid&&s.queueFault.regs.status==1);
        assert(s.queueFault.stoppedClock==!rxProgress&&!s.txTimeouts);
        assert(familyFixtureWrite(true,0xa00,0));
        p.finishTX();p.stop();
    }
    static void adaptiveTX(){
        Peer p;p.start(0x0030);p.connect(false,true);
        auto &s=*p.device._familyStation;
        s.board.txChains=7;
        const auto t=s.now();
        s.ani.beaconRSSIValid=true;s.ani.beaconRSSI=36;s.peerSignalAt=t;
        assert(!s.strongLink(t));s.adaptiveChains=true;
        assert(s.strongLink(t)&&!s.strongLink(t+1001));
        Ath9kFamilyStation::ActiveTX planned={};planned.ht.used=2;
        AthFamilyTX feedback={};feedback.acked=true;
        for(unsigned i=0;i<16;++i)s.chainResult(planned,feedback,1,t);
        assert(s.strongRuns==16);
        feedback.retries=1;s.chainResult(planned,feedback,1,t);
        assert(!s.strongRuns&&s.chainFallbacks==1);
        s.ani.beaconRSSI=34;assert(!s.strongLink(t));
        p.stop();
    }
    static void beta5(){
        for(auto id:{0x002e,0x0030})for(bool independent:{false,true})parallelBAR(id,independent);
        adaptiveTX();
        stallClock(true);stallClock(false);
        rateBudget();
        puts("b5: parallel BAR on legacy/EDMA, sequence wrap, global gate and fallback airtime passed");
        Peer p;p.start(0x002e);p.connect(false,true);
        auto &s=*p.device._familyStation;
        using StationType=Ath9kFamilyStation;
        StationType::StallProbe probe={};
        for(unsigned i=0;i<3;++i)probe.sample(500+350*i,0,1,7,6,90,100);
        assert(probe.samples==3);
        probe.sample(1600,0,1,8,6,90,100);assert(probe.samples==1);
        probe.sample(1950,0,1,8,6,91,100);assert(probe.samples==1);
        probe.sample(2300,0,2,8,6,91,100);assert(probe.samples==1);
        s.adaptiveChains=true;s.ani.beaconRSSIValid=true;s.ani.beaconRSSI=55;s.peerSignalAt=s.now();
        assert(!s.strongLink(s.now())); // 2x2 must stay unchanged.
        for(unsigned i=0;i<70;++i)
            s.events.add({i,12,uint16_t(i),StationType::Receive,0,16,1,0,0,0x87,0});
        assert(s.events.count==64&&s.events.at(0).slot==6);
        s.freezeTrace("b5-test");s.freezeTrace("duplicate");
        assert(s.traceCaptures==1&&s.frozenEvents.at(0).slot==7&&s.frozenEvents.at(63).kind==4);
        s.events.add({1000,13,0,StationType::Receive,0,16,1,0,0,0x87,0});
        s.publish();
        assert(p.stateIs("Ath9kFamilyTraceReason","b5-test")&&s.frozenEvents.at(63).kind==4);
        const auto *str=OSDynamicCast(OSString,p.device.getProperty("Ath9kFamilyTraceFrozen"));
        assert(str&&!std::strncmp(str->getCStringNoCopy(),"7,12,3,0,16,7,1,0,0,135,0|",26));
        p.stop();
        puts("b5: 64-event freeze, repeated clock samples and AR9287 chain exclusion passed");
    }
    static void beta4(){
        Ath9k::HTRateControl::State rc;
        assert(rc.configure(0xffffff,true,true,true));
        assert(rc.streamHold(2,100)==250);
        assert(rc.streamHold(2,400)==500);
        assert(rc.streamHold(3,600)==250);
        assert(rc.streamHold(2,950)==1000);
        assert(rc.streamHold(2,2000)==2000);
        assert(rc.streamHold(2,4100)==2000);
        assert(rc.streamHold(2,8200)==250);
        rc.reset();
        assert(!rc.extendedHolds);
        Ath9k::DFSClient::Guard guard;
        Ath9kControlBSS bss{};
        bss.channel=100;bss.ssidLength=3;bss.flags=Ath9kBSSDFSClient;
        guard.tune(100,10,50);
        guard.vacate(100,100,"test",true);
        guard.reset();
        bss.seenMs=1800099;
        assert(!guard.candidate(bss,1800101));
        bss.seenMs=1800101;
        assert(guard.candidate(bss,1800101));
        for(auto id:{0x002e,0x0032}){
            Peer peer;peer.start(id);peer.connect(false,true);
            auto &st=*peer.device._familyStation;
            uint32_t addr=0;
            assert(!st.mapSpan(0,0,1,addr)&&!st.mapSpan(0,1,3,addr));
            assert(!st.mapSpan(SIZE_MAX,1,1,addr)&&!st.mapSpan(1,SIZE_MAX,1,addr));
            constexpr uint64_t t=9000;
            st.ps.reset(true);st.ps.activity(t-1000);
            st.station.lastBeacon=t-10;
            st.nextANI=st.nextNF=st.nextPeriodicCal=t+100;
            st.irqEnabled=true;st.irqDeliveryVerified=true;
            assert(st.pollInterval(t)==40);
            st.ps.beacon.unicast=true;
            assert(st.pollInterval(t)==20);
            st.ps.beacon.unicast=false;
            st.nextPeriodicCal=t+39;
            assert(st.pollInterval(t)==20);
            st.nextPeriodicCal=t+40;
            st.irqDeliveryVerified=false;
            assert(st.pollInterval(t)<=20);
            const auto before=st.txInFlight;
            st.timerDueUs=0;
            Ath9kFamilyStation::onTimer(&peer.device,st.timer);
            assert(peer.link&&st.txInFlight==before&&!st.timerDueUs);
            peer.stop();
        }
        puts("b4: NSS, DFS, DMA spans, idle polling and cancelled timer passed");
    }
    static void beta3() {
        {
            Peer p;p.start(0x002e);p.connect(false,true);
            auto &s=*p.device._familyStation;
            const auto t=s.now();
            s.ps.reset(true);s.ps.phase=FamilyPS::Phase::Dozing;
            auto &beacon=s.ps.beacon;
            beacon.valid=true;beacon.seenMs=t;beacon.aid=s.station.aid;
            beacon.intervalTU=100;beacon.generation=p.device._resetGeneration;
            s.nextPeriodicCal=t;s.servicePeriod=true;s.eospDeadline=t+40;
            assert(s.serviceCalibration(t)&&!s.refreshingIQ&&s.nextPeriodicCal==t);
            assert(s.servicePower(t)&&!s.txCount);
            s.servicePeriod=false;
            assert(s.servicePower(t)&&s.txCount==1&&s.queuedTX().powerNotice==4);
            assert(s.serviceCalibration(t)&&!s.refreshingIQ&&s.ps.blocksData());
            assert(s.submit(t));p.finishTX();
            assert(s.ps.phase==FamilyPS::Phase::Awake);
            assert(s.serviceCalibration(s.now())&&s.refreshingIQ);
            for(unsigned i=0;i<15&&s.refreshingIQ;++i){
                nowMs+=100;assert(s.serviceCalibration(s.now()));
            }
            assert(!s.refreshingIQ&&s.iqRefreshUpdated==1&&p.link);
            p.stop();
        }
        puts("b3: AR9287 idle IQ waits for U-APSD completion and PM=0 ACK before refresh");
        for(unsigned id:{0x002e,0x0032}){
            Peer p;p.start(id);p.connect(true,true);p.authorizeWPA2();
            auto &s=*p.device._familyStation;
            const auto generation=p.device._resetGeneration;
            nowMs+=11000;assert(s.service()&&!p.link&&s.waitingForAP);
            nowMs+=45000;assert(s.service());
            p.exchangeAssociation(true,true);
            assert(!p.link&&!s.waitingForAP&&s.apReacquiring&&s.operationDeadline<=s.now()+kConnectMs);
            p.authorizeWPA2();assert(p.link&&s.apReturns==1&&p.device._resetGeneration==generation);
            s.peerSignalAt=s.now()-11000;s.nextANI=s.now();
            s.nextNF=s.now()+5000;
            assert(s.serviceCalibration(s.now())&&s.aniExpiries==1&&!s.ani.beaconRSSIValid);
            p.stop();
        }
        puts("b3: WPA2 AP return requires fresh handshake and stale ANI signal expires on legacy and EDMA");
        using namespace Ath9k;
        HTRateControl::State rates;
        assert(rates.configure(255,true,true,true));
        for(unsigned i:{4U,7U}){
            auto &st=rates.sample(3,i);
            st.attempts=128;st.successes=120;st.history=st.probability=930;
            st.windows=3;rates.previous[3][i]=930;
        }
        auto plan=rates.select(1200,10,{},false);
        assert(plan.series[0].rate==0x87);
        assert(rates.feedbackBatch(plan,0,0,8,0,20));
        assert(rates.feedbackBatch(plan,0,0,8,0,21,true));
        assert(!rates.burstReductions);
        assert(rates.feedbackBatch(plan,0,1,8,0,30));
        assert(rates.burstReductions==1&&!rates.burst[0][7].limited());
        auto safe=rates.select(1200,31,{},false);
        assert(safe.series[0].rate==0x84);
        rates.update(350);
        assert(!rates.burst[3][7].limited());
        BlockAck::BatchControl batch;
        batch.delivery(32,1);batch.delivery(32,8);
        assert(batch.retryLimit(32,1)==8&&batch.retryLimit(32,2)==4);
        batch.delivery(32,16);assert(batch.retryPressure==4);
        batch.delivery(32,32);batch.delivery(32,30);assert(batch.retryLimit(32,1)==32);
        puts("b3: burst loss per MCS, width and GI, software retry isolation, sparse and partial BA passed");
        FamilyPS::ServicePolicy policy;
        for(unsigned i=0;i<3;++i)policy.failedAt(i*1000);
        assert(!policy.resume(61999,true)&&!policy.resume(62000,false));
        assert(policy.resume(62000,true)&&!policy.suspended);
        for(unsigned i=0;i<3;++i)policy.failedAt(63000+i);
        assert(!policy.resume(200000,true)&&policy.suspended);
        RadioDiscovery::RoamGuard roam;
        Ath9kControlBSS b{};b.channel=6;b.rssi=-50;b.seenMs=100;
        assert(!roam.ready(&b,-82,100));
        b.seenMs=350;assert(!roam.ready(&b,-82,350));
        b.channel=11;b.seenMs=600;assert(!roam.ready(&b,-82,600)&&roam.observations==1);
        b.seenMs=850;b.rssi=-63;assert(!roam.ready(&b,-82,850)&&roam.observations==1);
        puts("b3: U-APSD single recovery and proactive roam fading/channel-change guard passed");
        for(auto id:{0x002e,0x0032}){
            Peer p;p.start(id);p.connect(false,true);
            auto &s=*p.device._familyStation;
            for(unsigned run=0;run<100;++run){
                assert(s.reorder.start(1,0,8)&&s.reorder.start(2,0,16));
                s.rxBATIDs=6;s.reorder.stop(1);s.rxBATIDs=4;
                s.trimWindows(50,false);s.trimWindows(2049,false);assert(s.windowCount()==2);
                s.trimWindows(2050,false);
                assert(s.windowCount()==1&&s.reorder.tids[2].active);
                s.servicing=true;s.clearRXBlockAck();assert(s.windowCount()==1);
                s.servicing=false;assert(s.service());assert(!s.windowCount());
            }
            assert(s.rxWindowFrees==200);
            const auto generation=p.device._resetGeneration;
            nowMs+=11000;assert(s.service());
            assert(!p.link&&s.waitingForAP&&s.apWaits==1);
            nowMs+=45000;assert(s.service()&&s.operationDeadline>s.now());
            p.exchangeAssociation(false,true);
            assert(p.link&&s.apReturns==1&&!s.waitingForAP&&generation==p.device._resetGeneration);
            p.stop();
            printf("b3: %04x 100 RX reorder allocation cycles, deferred free and AP return after 45 s passed\n",id);
        }
    }
    static void beta2() {

        for(int id:{0x23,0x24,0x27,0x29,0x2a,0x30,0x33,0x34})for(int ds:{0,1}){
            Peer p;p.start(id,1,false,false,Peer::Interrupt::Default,true);
            p.primary=149;p.connect(false,false);
            auto &s=*p.device._familyStation;
            uint8_t data[128]={0x80,0};
            std::memset(data+4,255,6);std::memcpy(data+10,v_ap,6);std::memcpy(data+16,v_ap,6);
            data[32]=100;data[34]=0x21;data[35]=5;
            const uint8_t ies[]={0,3,'A','P','1',1,3,0x8c,0x98,0xb0,7,6,'B','R',' ',149,4,5,32,1,0,3,1,149};
            const auto n=sizeof(ies)-(ds?0:3);std::memcpy(data+36,ies,n);
            Ath9k::RadioDiscovery::Announcement a={};
            assert(Ath9k::RadioDiscovery::parse(data,n+36,149,35,100,a));
            assert(!a.invalidPower&&a.power.ceiling==10);
            unsigned before=s.stationPower;
            p.receive(data,n+36);
            for(unsigned i=0;i<10&&s.stationPower>10;++i)p.tick();
            AthFamilyRadioStats rf{};ath_family_radio_stats(s.hal,&rf);
            assert(before==20&&rf.powerCeiling==10&&s.stationPower==10&&s.powerReductions==1);
            p.stop();
        }
        for(int id:{0x23,0x24,0x27,0x29,0x2a,0x2b,0x2c,0x2d,0x2e,0x30,0x32,0x33,0x34,0x36,0x37})for(int disable:{0,1}){
            Peer p;p.start(id);p.connect(true,id!=0x2c);p.authorizeWPA2();
            auto &s=*p.device._familyStation;
            assert(p.device.setPowerState(0,&p.device)==kIOPMAckImplied);p.status();
            if(disable)assert(p.device.networkEnable(false));
            assert(p.device.setPowerState(1,&p.device)==kIOPMAckImplied);p.status();
            if(disable)assert(p.device.networkEnable(true));
            p.completeAssociation(true,id!=0x2c,false);p.authorizeWPA2();p.tick();p.status();
            assert(p.link&&s.resumeLinks==1);
            p.stop();
        }
        for(unsigned mask:{3U,255U,65535U,16777215U}){
            Ath9k::HTRateControl::State state;
            assert(state.configure(mask,false));
            for(unsigned i=0;i<24;i++)if(mask&(1U<<i)){
                auto &stat=state.sample(0,i);
                stat.attempts=64;stat.successes=i<2?56:0;stat.probability=i<2?896:0;
            }
            state.submitted=160;state.sinceProbe=64;state.samplePhase=5;
            auto plan=state.select(1400,1000);
            assert(plan.probe&&plan.used==2&&plan.series[0].tries==1);
            assert(plan.series[0].rate==0x80&&plan.series[1].rate==0x81);
            state.boundRetries(plan,1404,15,1023,50,100);
            assert(plan.used==1&&plan.series[0].tries==1);
        }
        Ath9k::BlockAck::BatchControl batch;
        batch.refresh(10);batch.retryFeedback(true);
        assert(batch.retryLimit(32,1)==32);
        batch.retryFeedback(true);
        assert(batch.retryLimit(32,1)==8&&batch.retryLimit(32,2)==4&&batch.retryLimit(32,0)==32);
        batch.retryFeedback(false);batch.retryFeedback(false);
        assert(batch.retryLimit(32,1)==32);
        batch.retryFeedback(true);batch.refresh(2100);
        assert(batch.retryLimit(32,2)==32);
        puts("b2: HT probe fallback, airtime bound and per-TID retry limits passed");
        for(int id:{0x2b,0x2c})for(int aspm:{0,2,255}){
            Peer p;IOPCIDevice bridge;
            p.provider.testProvider=&bridge;p.provider.testASPM=bridge.testASPM=aspm;
            p.start(id,1,false,false,Peer::Interrupt::Default,false,false,true);
            p.connect(false,false);p.tick(1000);
            assert(p.count("Ath9kFamilyBluetoothScheme")==unsigned(aspm?0:2));
            assert(properties["Ath9kFamilyBTBlockedByASPM"]==(aspm?kOSBooleanTrue:kOSBooleanFalse));
            p.stop();
        }
        for(int id:{0x29,0x2a,0x2d,0x2e,0x30,0x33})for(bool known:{false,true}){
            Peer p;p.start(id,1,false,false,Peer::Interrupt::Default,false,false,true,false,known);
            p.connect(false,false);p.tick(1000);
            assert(p.count("Ath9kFamilyBluetoothScheme")==unsigned(known?(id>=0x30?2:1):0));
            p.stop();
        }
        {
            Peer p;p.start(0x0032);p.connect(true,true);p.authorizeWPA2();
            p.device.setProperty("Ath9kWakeOnDisconnect",true);
            assert(p.device.setPowerState(0,&p.device)==kIOPMAckImplied);p.status();
            assert(!p.count("Ath9kFamilyWoWTriggers")&&p.count("Ath9kFamilyWoWUnavailable")==4);
            p.stop();
        }
        puts("b2: AR9285/2427 ASPM policy and explicit BT wiring passed");
        puts("b2: 16 non-HT 5 GHz AP limits and 30 WPA2 resume orderings passed");
        for(unsigned id:{0x2d,0x2e})for(int mode:{0,1,2,3,4}){
            Peer p;p.start(id);p.connect(true,true);p.authorizeWPA2();
            auto &s=*p.device._familyStation;
            const auto generation=p.device._resetGeneration;
            familyFixtureWatch9287(mode!=0);
            if(mode==3)familyFixtureKeepTrigger();
            for(int pass=0;pass<=(mode==4?1:0);pass++){
                s.nextPeriodicCal=s.now();
                for(unsigned i=0;i<700;++i){
                    if(mode==1&&s.refreshIQ.attempts==2)familyFixtureWatch9287(false);
                    if(!s.serviceCalibration(s.now())||!s.periodicCalDeadline)break;
                    nowMs+=100;
                }
                if(mode==3||pass==1){
                    assert(!p.link&&s.calibrationRecoveryAttempts==1&&s.iqRefreshFaults==1);
                }else{
                    assert(p.link&&s.calibrated&&!s.refreshingIQ&&!s.calibrationRecoveryAttempts);
                    assert(generation==p.device._resetGeneration);
                    assert(s.iqRefreshUpdated==unsigned(mode<2));
                    assert(s.iqRefreshRetries==unsigned(mode!=0));
                    assert(s.iqRefreshRetained==unsigned(mode>=2));
                }
            }
            p.stop();
        }
        puts("b2: AR9287 PCI/PCIe periodic IQ success, retry, retention, stuck trigger and bounded recovery passed");
    }

    static void lowerPower(uint16_t id){
        Peer p;p.start(id);p.connect(false,true);
        auto &s=*p.device._familyStation;
        assert(s.stationPower>10);
        p.testDbm=15;p.beacon(false,true);assert(!s.powerReductions);
        p.testDbm=5;
        const uint8_t other[6]={0x02,0xff,0xf0,0x18,0xfe,0xa5};
        p.postBeacon(false,true,false,0,false,0,0,other);p.tick();assert(!s.powerReductions);
        p.beacon(false,true);
        for(unsigned i=0;i<10&&s.stationPower>10;++i)p.tick();
        assert(s.powerReductions==1&&s.stationPower==10&&s.profile.powerLimitTwiceDb==10);
        p.resumeAfterCSA(false);
        p.testDbm=15;p.beacon(false,true);
        assert(p.link&&s.stationPower==10&&s.powerReductions==1);
        p.stop();
    }


    static void radioTransitions(){
        Peer p;p.start(0x0032);p.connect(false,true);
        auto &s=*p.device._familyStation;
        assert(s.authorizedLink&&!s.txCount&&!s.txInFlight);
        s.peerRSSI=-79;s.nextRoamReview=0;
        Ath9kControlBSS alt{};
        alt.channel=6;alt.ssidLength=3;std::memcpy(alt.ssid,"AP1",3);
        std::memcpy(alt.bssid,v_ap,6);alt.bssid[5]^=2;
        alt.seenMs=10000;alt.rssi=-56;
        s.cache.observe(alt);
        assert(!s.reviewRoam(10000));
        s.proactiveRoam=true;
        assert(!s.reviewRoam(10000)&&!s.reviewRoam(10250));
        alt.seenMs=10500;s.cache.observe(alt);
        assert(!s.reviewRoam(10500));
        alt.seenMs=10750;s.cache.observe(alt);
        assert(s.reviewRoam(10750)&&s.retune&&s.profile.channel==6&&s.roamHolding);
        assert(s.proactiveRoams==1&&!s.authorizedLink);
        p.stop();
        puts("release28 native roaming: opt-in, three distinct samples, retune and port hold passed");
    }
    static void auditExpiry(bool rx){
        Peer p;p.start(0x002e,1);p.peerMCS=1U<<7;p.peerAMPDU=3;p.connect(false,true);
        auto &s=*p.device._familyStation;
        assert(s.blockAckReady()&&!s.txCount);
        s.blockAck.reset();s.rxBATIDs=0;
        if(rx){
            assert(s.reorder.start(1,0,8));
            s.rxBATIDs=2;s.blockAck.rx[1].active=true;
        }
        auto &ba=s.blockAck.transmit(0);
        ba.active=true;ba.window=64;ba.lastActivity=100;ba.timeoutTU=10;
        ba.batch.observe(64,32,12,90);ba.batch.observe(64,32,12,100);
        assert(ba.batch.limit(64)==16);
        assert(s.serviceRXBlockAck(115,0));
        assert(s.txCount==1&&!ba.active);
        assert(s.queuedTX().management&&s.queuedTX().bytes[25]==2);
        assert(ba.batch.limit(64)==32&&ba.retryAfter==1115);
        assert(s.serviceRXBlockAck(116,0)&&s.txCount==1);
        // A full pending ring does not lose a required teardown.
        s.txCount=kPendingLimit;
        ba.active=true;ba.lastActivity=100;ba.timeoutTU=10;
        assert(s.serviceRXBlockAck(120,0)&&s.pendingTXDelete==1);
        s.txCount=0;
        assert(s.serviceRXBlockAck(121,0)&&!s.pendingTXDelete&&s.txCount==1);
        printf("release28 RX-TID1=%u independent TX expiry and deferred DELBA passed\n",unsigned(rx));
        s.txCount=0;p.stop();
    }
    static void auditMixed(uint16_t id){
        Peer p;p.start(id);
        auto &s=*p.device._familyStation;
        auto &ba=s.blockAck.transmit(0);ba.active=true;ba.window=64;
        s.station.htPeer.maximumAggregate=65535;
        s.txHead=kQueueSize-2;s.txCount=9;
        for(unsigned i=0;i<9;i++){
            auto &tx=s.queuedTX(i);tx={};tx.bytes[0]=0x88;tx.length=101;
            tx.bytes[24]=i?0:6;
            Ath9k::HT20::put16(tx.bytes+22,uint16_t(i<<4));
        }
        auto &vo=s.txQueues[Ath9k::WMM::VO];
        vo.used=vo.capacity;
        assert(s.scheduleUnblockedTX());
        assert(s.aggregateTID(s.queuedTX())==0);
        assert(s.aggregateTID(s.queuedTX(8))==6&&s.txGrouped==7);
        for(unsigned j=0;j<8;++j)assert((unsigned(Station::le16(s.queuedTX(j).bytes+22))>>4)==j+1);
        const auto grouped=s.queuedAggregateBytes(0,0,1);
        assert(grouped==7*112+109);
        printf("release28 id=%04x mixed grouped=%u bytes\n",unsigned(id),unsigned(grouped));
        vo.used=0;s.txHead=s.txCount=0;
        p.stop();
    }
    static void release28(bool bounce,bool empty){
        Peer p;p.start(0x002e,1,false,false,Peer::Interrupt::Default,false,bounce);
        p.peerMCS=1U<<7;p.peerAMPDU=3;p.connect(false,true);
        uint8_t packet[128]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        p.submitWindow(packet);
        auto &s=*p.device._familyStation;
        auto complete=[&](unsigned n,uint32_t bitmap,bool retry){
            auto &q=s.txQueues[0];
            assert(q.used==n&&q.aggregates==1&&q.chains==1&&s.txInFlight==n);
            const auto &slot=q.slots[q.head];
            assert(slot.members==n&&bool(slot.retries)==retry);
            auto *status=deviceRXBytes()+kTXDescriptor+q.index(n-1)*kDescriptorBytes;
            if(!retry&&!empty)familyFixtureTXOutcome(status,2,0);
            else familyFixtureTXBA(status,0,slot.sequence,bitmap);
            p.tick(2);
            assert(p.link&&!s.txAggregateDrops&&!s.txRetryQueueDrops);
        };

        complete(32,0,false);
        complete(32,0xffffffffU,true);
        complete(32,0,false);
        unsigned cap=s.aggregateLimit(0);
        assert(s.txBatchReductions==1&&s.txBatchRadioLosses==(empty?0u:2u));
        assert(cap==16);
        assert(s.txNoValidBA==(empty?0U:2U));
        assert(s.txEmptyBA==(empty?2U:0U));
        assert(!s.txContradictoryBA&&!s.txMissingBA&&!s.txWrongBATID);
        assert(s.txAggregateRetries==64);
        printf("release28 DMA=%s feedback=%s cap=%u reductions=%llu\n",
            bounce?"bounce":"direct",empty?"empty":"noACK",cap,
            (unsigned long long)s.txBatchReductions);
        p.stop();
    }
    static void ar9287Loss(bool bounce){
        Peer p;p.start(0x002e,1,false,false,Peer::Interrupt::Default,false,bounce);
        p.peerMCS=1U<<7;p.peerAMPDU=3;p.connect(false,true);
        uint8_t packet[128]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        p.submitWindow(packet);
        auto &s=*p.device._familyStation;
        auto complete=[&](unsigned n,uint32_t bitmap,bool retry){
            auto &q=s.txQueues[0];
            assert(q.used==n&&q.aggregates==1&&q.chains==1&&s.txInFlight==n);
            const auto &slot=q.slots[q.head];
            assert(slot.members==n&&bool(slot.retries)==retry);
            auto *status=deviceRXBytes()+kTXDescriptor+q.index(n-1)*kDescriptorBytes;
            familyFixtureTXBA(status,0,slot.sequence,bitmap);
            p.tick(2);
            assert(p.link&&!s.txAggregateDrops&&!s.txRetryQueueDrops);
        };
        complete(32,0x00ffffff,false);
        complete(8,255,true);
        assert(!s.txBatchReductions&&s.aggregateLimit(0)==32);
        complete(32,0x00ffffff,false);
        assert(s.txBatchReductions==1&&s.aggregateLimit(0)==16);
        complete(8,255,true);
        assert(s.txRetryAggregateMPDUs==16&&s.txAggregatePeak==1);
        assert(s.txPartialBA==2&&s.txCompleteBA==2&&!s.txEmptyBA&&!s.txNoValidBA);
        assert(s.delivery.first[7].attempts>=64&&s.delivery.repeat[7].attempts==16);
        assert(s.delivery.repeat[7].acks==16);
        p.stop();
    }
    static void run(uint16_t id){
        Peer peer;peer.start(id);
        auto &s=*peer.device._familyStation;
        auto &ba=s.blockAck.transmit(0);
        ba.active=true;ba.window=64;
        s.txCount=33;
        s.txHead=kQueueSize-1;
        s.txAverageAggregateBytes=59000;
        s.station.htPeer.maximumAggregate=65535;
        for(unsigned i=0;i<s.txCount;++i){
            auto &tx=s.queuedTX(i);
            tx={};tx.length=101;tx.bytes[0]=0x88;
            Ath9k::HT20::put16(tx.bytes+22,uint16_t(((4095U+i)&4095U)<<4));
        }
        auto estimate=[&](){return s.queuedAggregateBytes(0,0,4095);};
        assert(estimate()==31*112+109);
        ba.batch.observe(64,32,23,10);assert(estimate()==31*112+109);
        ba.batch.observe(64,32,21,20);assert(estimate()==15*112+109);
        ba.batch.observe(64,16,10,30);ba.batch.observe(64,16,10,40);
        assert(estimate()==7*112+109);
        for(unsigned t=50;t<54;++t)ba.batch.observe(64,8,8,t);
        assert(estimate()==7*112+109);
        ba.batch.observe(64,8,8,290);assert(estimate()==15*112+109);
        ba.batch.refresh(3000);assert(estimate()==31*112+109);
        ba.window=4;assert(estimate()==221);
        ba.window=3;assert(!estimate());
        ba.window=64;
        auto &second=s.queuedTX(1);
        second.bytes[24]=1;assert(!estimate());
        second.bytes[24]=128;assert(!estimate());
        ba.amsdu=true;assert(estimate()==31*112+109);
        second.bytes[24]=0;
        second.hardwareCCMP=true;assert(!estimate());second.hardwareCCMP=false;
        second.eapol=true;assert(!estimate());second.eapol=false;
        second.retries=1;assert(!estimate());
        s.queuedTX().retries=1;assert(estimate()==221);
        second.retries=2;assert(!estimate());second.retries=1;
        s.station.htPeer.maximumAggregate=220;assert(!estimate());
        s.station.htPeer.maximumAggregate=221;assert(estimate()==221);
        Ath9k::HT20::put16(second.bytes+22,4095U<<4);assert(!estimate());
        Ath9k::HT20::put16(second.bytes+22,63U<<4);assert(!estimate());
        Ath9k::HT20::put16(second.bytes+22,0);assert(estimate()==221);
        auto &q=s.txQueues[0];q.used=q.capacity-1;assert(!estimate());q.used=0;
        ba.active=false;assert(!estimate());
        s.txCount=s.txHead=0;
        peer.stop();
    }
};
int main(int argc,char **argv) {
    if(argc==2&&!std::strcmp(argv[1],"--stable")){
        QueueEstimateTest::release100();return 0;
    }
    if(argc==2&&!std::strcmp(argv[1],"--b8")){
        QueueEstimateTest::beta8();return 0;
    }
    if(argc==2&&!std::strcmp(argv[1],"--b7")){
        QueueEstimateTest::beta7();return 0;
    }
    if(argc==2&&!std::strcmp(argv[1],"--b6")){
        QueueEstimateTest::beta6();return 0;
    }
    if(argc==2&&!std::strcmp(argv[1],"--b5")){
        QueueEstimateTest::beta5();return 0;
    }
    if(argc==2&&!std::strcmp(argv[1],"--b4")){
        QueueEstimateTest::beta4();return 0;
    }
    if(argc==2&&!std::strcmp(argv[1],"--b3")){
        QueueEstimateTest::beta3();return 0;
    }
    if(argc==2&&!std::strcmp(argv[1],"--b2")){
        QueueEstimateTest::beta2();
        return 0;
    }
    if(argc==2&&!std::strcmp(argv[1],"--cycles")){
        for(auto id:{0x002e,0x0032}){
            Peer peer;
            peer.start(id);
            for(unsigned cycle=0;cycle<100;++cycle){
                peer.connect(true,true);
                peer.authorizeWPA2();
                if(cycle<30){
                    assert(peer.device.setPowerState(0,&peer.device)==kIOPMAckImplied);
                    peer.status();
                    assert(!peer.reply.linkUp&&!(pciCommand&4)&&peer.reply.phase==Ath9kSleeping);
                    assert(peer.device.setPowerState(1,&peer.device)==kIOPMAckImplied);
                    peer.status();
                    assert(!peer.reply.linkUp);
                    peer.completeAssociation(true,true,false);
                    peer.authorizeWPA2();
                }
                peer.disconnect();
            }
            peer.status();
            assert(peer.count("Ath9kFamilyResumeLinks")==30);
            peer.stop();
            printf("Cycles %04x: 100 WPA2 connections/disconnects, 30 D3 resumes with fresh handshake passed\n",id);
        }
        return 0;
    }
    verifyDFSClient(0x0030,true);
    verifyDFSClient(0x002a,false);
    for(auto id:{0x0032,0x002b,0x0036}) {
        Peer p; p.start(id);p.externalSAE(false,true);p.stop();
    }
    {
        Peer p;p.start(0x0032);p.connect(false,true,false,true);
        uint8_t action[27]={0xd0,0};
        std::memcpy(action+4,v_sta,6);std::memcpy(action+10,v_ap,6);std::memcpy(action+16,v_ap,6);
        action[24]=7; action[25]=0; action[26]=0;
        p.receive(action,sizeof(action));p.tick();
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;packet[14]=0x77;
        assert(p.device.networkOutput(packet,sizeof(packet)));
        const auto *desc=deviceRXBytes()+kTXDescriptor;
        uint32_t ctl18=0;
        std::memcpy(&ctl18,desc+18*sizeof(uint32_t),sizeof(ctl18));
        assert(!(ctl18&1U));
        printf("PCI 0032 TX descriptor rate=0x%02x AR_2040_0=%u AR_GI0=%u\n",
              familyFixtureTXRate(desc),unsigned(ctl18 & 1U),unsigned((ctl18>>1)&1U));p.finishTX();
        Ath9kLinkInfo info={};assert(p.device.familyLinkInfo(info)==0);
        printf("PCI 0032 notify-width=20 MHz, link width=%u MHz, TX= %u kbit/s\n",
           unsigned(info.channelWidthMHz),unsigned(info.txRateKbps));
        p.stop();
    }

    for(const auto id:{0x0023,0x0024,0x0027,0x0029,0x002a,0x002b,0x002c,0x002d,0x002e,0x0030,0x0032,0x0033,0x0034,0x0036,0x0037}){
        Peer peer;
        peer.start(uint16_t(id));
        peer.req.flags=Ath9kScanBackground;
        assert(peer.device.controlRequest(Ath9kScan,peer.req,peer.reply)==
            kIOReturnNotReady);
        peer.req.flags=0;
        assert(peer.device.controlRequest(Ath9kScan,peer.req,peer.reply)==kIOReturnSuccess);
        peer.tick();
        assert(peer.reply.scanning&&peer.reply.phase==Ath9kScanning&&!peer.reply.linkUp);
        peer.beacon(id!=0x002b);
        assert(peer.reply.networkCount==1&&peer.reply.networks[0].channel==1&&peer.reply.networks[0].rssi==-55);
        assert(peer.device.controlRequest(Ath9kCancelScan,peer.req,peer.reply)==kIOReturnSuccess&&peer.reply.phase==Ath9kIdle);
        peer.req.flags=Ath9kScanActive;peer.req.ssidLength=3;std::memcpy(peer.req.ssid,"AP1",3);
        assert(peer.device.controlRequest(Ath9kScan,peer.req,peer.reply)==kIOReturnSuccess);
        for(unsigned i=0;i<240&&!deviceRXBytes()[kTXBuffer];++i)peer.tick();
        assert(deviceRXBytes()[kTXBuffer]==0x40&&!std::memcmp(deviceRXBytes()+kTXBuffer+26,"AP1",3));
        uint32_t diag=0;
        assert(familyFixtureRead(true,0x8048,&diag)&&(diag&0x6U)==0x6U&&!peer.reply.linkUp);
        peer.txStatus=0;peer.finishTX(false);
        assert(peer.device.controlRequest(Ath9kCancelScan,peer.req,peer.reply)==kIOReturnSuccess&&peer.reply.phase==Ath9kIdle);
        peer.scanToCompletion(id==0x0032);
        for(unsigned cycle=0;cycle<2;++cycle){
            peer.connect(cycle!=0);
            peer.exercise(cycle!=0);
            peer.disconnect();
        }
        peer.connect(id!=0x002b);
        peer.sleepWake();
        peer.stop();
    }
    for(const auto id:{0x002b,0x0032,0x0036}){
        Peer peer;
        peer.start(uint16_t(id));
        assert(peer.reply.capabilities&Ath9kCapHT20);
        const bool secure=id!=0x0032;
        peer.connect(secure,true);
        peer.blockAck(secure);
        uint8_t packet[64]={};
        std::memcpy(packet,v_ap,6);std::memcpy(packet+6,v_sta,6);packet[12]=8;
        assert(peer.device.networkOutput(packet,sizeof(packet)));
        assert(deviceRXBytes()[kTXBuffer]==0x88);
        assert(familyFixtureTXRate(deviceRXBytes()+kTXDescriptor)==0x80);
        peer.finishTX();
        Ath9kLinkInfo info={};
        assert(peer.device.familyLinkInfo(info)==0&&info.channelWidthMHz==20&&info.txRateKbps==6500);
        peer.disconnect();
        assert(peer.device.familyLinkInfo(info)==kIOReturnNotReady);
        peer.stop();
    }
    assert(attached==24&&closed==24);
    for(auto id:{0x002e,0x0034})QueueEstimateTest::run(id);
    puts("Queue estimate: limits, retries, TID, sequence wrap, legacy and EDMA passed");
    assert(attached==26&&closed==26);
    for(bool bounce:{false,true})QueueEstimateTest::ar9287Loss(bounce);
    assert(attached==28&&closed==28);
    for(auto id:{0x002e,0x0032})QueueEstimateTest::lowerPower(id);
    assert(attached==30&&closed==30);
    QueueEstimateTest::radioTransitions();
    for(bool rx:{false,true})QueueEstimateTest::auditExpiry(rx);
    for(auto id:{0x002e,0x0032})QueueEstimateTest::auditMixed(id);
    for(bool b:{false,true})for(bool empty:{false,true})QueueEstimateTest::release28(b,empty);
    puts("Radio power: matching BR AP retune, neighbour isolation, no automatic increase on AR9287/AR9485 passed");
    puts("AR9287 adaptive BA: two 24/32 BAs, two clean retry batches, one QCU chain, direct/bounced DMA passed");
    auditCases();assert(attached==closed);
    {
        const unsigned opensBefore=attached,closesBefore=closed;
        LegacyDMA::check();
        Initial9287::check();
        assert(attached>opensBefore&&attached-opensBefore==closed-closesBefore);
    }
    for(unsigned id:{0x0023,0x0024,0x0027,0x0029,0x002a,0x002b}){
        Peer legacy;legacy.start(uint16_t(id));legacy.legacyTraffic();legacy.stop();
    }
    for(unsigned id:{0x0023,0x0024,0x0027,0x0029,0x002a,0x002b})for(bool indirect:{false,true}){
        for(auto fault:{Peer::PairFault::TailOnly,Peer::PairFault::AfterSingle,Peer::PairFault::Invalid,Peer::PairFault::SecondMissing}){
            Peer p;p.start(uint16_t(id),1,false,false,Peer::Interrupt::Default,false,indirect);
            p.adaptiveLegacyTX(fault);p.stop();
        }
        Peer healthy;healthy.start(uint16_t(id),1,false,false,Peer::Interrupt::Default,false,indirect);
        healthy.fullWindowTX();healthy.stop();
    }
    puts("Legacy adaptive TX: six IDs, direct/indirect DMA, linked tails, invalid snapshot, WPA2, bounded recovery and healthy pairs passed");
    puts("Legacy: four active QCUs, out-of-order completion, aggregate tail BA and selective retry passed");
    {
        Ath9k::FamilyRadioHealth check;
        assert(!check.due(1,0,0)&&!check.due(999,0,0));
        assert(check.due(4001,0,0)&&!check.inactive(4001,0,0));
        assert(check.due(8001,1,0)&&!check.inactive(8001,1,0));
        assert(!check.due(17000,1,2)); // timer missed its window
        assert(check.due(21000,1,2)&&!check.inactive(21000,1,2));
        assert(check.due(25000,1,2)&&check.inactive(25000,1,2));
        check.reset();
        assert(!check.due(30000,1,5));
    }
    for(unsigned id:{0x002a,0x0032}){
        Peer peer;peer.start(uint16_t(id));peer.healthRecovery(id==0x002a);peer.stop();
    }
    puts("MAC hang and silent RX recovered after verified DMA stop, late checks ignored");
    for(unsigned id:{0x002b,0x002d,0x002e,0x0032,0x0036}){
        Peer peer;peer.start(uint16_t(id),2);peer.fullWindowTX();peer.stop();
    }
    for(unsigned id:{0x002d,0x002e})for(bool stbc:{false,true}){
        Peer peer;peer.start(uint16_t(id),1,false,false,Peer::Interrupt::Default,false,stbc);
        peer.peerRXSTBC=stbc;peer.fullWindowTX(true);peer.stop();
    }
    puts("AR9287: serialized A-MPDU, busy TXE, stall capture, WPA2 reauthentication, single MPDUs, bounded STBC fallback and manual reconnect passed");
    puts("64-frame TX BA window: two 32-MPDU aggregates, separate BA feedback and selective retry passed");
    for(unsigned n:{26,28,86}){
        Peer power;power.start(0x0032);power.powerTransitions(n);power.stop();
    }
    for(unsigned id:{0x002c,0x0032}){
        Peer power;power.start(uint16_t(id));power.powerTransitions();power.stop();
    }
    puts("AR2427 and AR9485: TIM-based power save, PM transitions and U-APSD service timeout passed");
    for(const auto id:{0x0023,0x0024,0x0027,0x0029,0x002a,0x0030,0x0033,0x0034})verify5GHz(uint16_t(id));
    Peer mixed;
    mixed.start(0x0032);
    mixed.mixedWPA2();
    mixed.stop();
    Peer protectedHT;
    protectedHT.start(0x0032);
    protectedHT.protectedHTTraffic();
    protectedHT.stop();
    Peer queues;
    queues.start(0x0032);
    queues.edmaQueuesAndStall();
    queues.stop();
    Peer statusReads;
    statusReads.start(0x0032);
    statusReads.acquireTXStatus();
    statusReads.stop();
    Peer recovery;
    recovery.start(0x0032,2);
    recovery.recoverInvalidTXStatus();
    recovery.stop();
    Peer width;
    width.start(0x0032);
    width.continuationAndWidth();
    width.stop();
    Peer coexistence;
    coexistence.start(0x0032);
    coexistence.ht40Coexistence();
    coexistence.stop();
    Peer boundedRX;
    boundedRX.start(0x0032);
    boundedRX.timedReceiveAndFlows();
    boundedRX.stop();
    Peer msi9485;
    msi9485.start(0x0032,1,false,false,Peer::Interrupt::OptInMSI);
    msi9485.connect(false,true);
    msi9485.tick(1000);
    assert(msi9485.link&&msi9485.stateIs("Ath9kFamilyIRQMode","polling-after-no-interrupts"));
    assert(msi9485.count("Ath9kFamilyIRQFallbacks")==1);
    msi9485.disconnect();msi9485.stop();
    Peer forced;
    forced.start(0x0032,1,false,false,Peer::Interrupt::ForcePolling);
    forced.connect(false,true);assert(!lineSource&&forced.link);
    forced.disconnect();forced.stop();
    Peer intx;
    intx.start(0x0032,1,false,false,Peer::Interrupt::SharedLine);
    intx.sharedIRQ();
    intx.stop();
    for(auto id:{0x0032,0x002b,0x002a,0x0023}){
        Peer hardwareRX;
        hardwareRX.start(id,1,false,true);
        hardwareRX.hardwareCCMPRX();
        hardwareRX.stop();
    }
    Peer aggregates;
    aggregates.start(0x0032);
    aggregates.aggregateTX();
    aggregates.stop();
    for(const bool barAck:{true,false}){
        Peer retries;
        retries.start(0x0032);
        retries.aggregateRetryLimit(barAck);
        retries.stop();
    }
    Peer bulk;
    bulk.start(0x0032);
    bulk.aggregateAndRXBurst(true);
    bulk.stop();
    Peer bulkAR9485Concurrent;
    bulkAR9485Concurrent.start(0x0032,2);
    bulkAR9485Concurrent.aggregateAndRXBurst(false);
    bulkAR9485Concurrent.stop();
    Peer largeAR9485;
    largeAR9485.start(0x0032,2);
    largeAR9485.aggregateAndRXBurst(false,true);
    largeAR9485.stop();
    Peer bulkConcurrent;
    bulkConcurrent.start(0x0036);
    bulkConcurrent.aggregateAndRXBurst(false);
    bulkConcurrent.stop();
    Peer ccmp;
    ccmp.start(0x0032);
    ccmp.hardwareCCMPTX();
    ccmp.stop();
    Peer ccmpOptIn;
    ccmpOptIn.start(0x0032,1,true);
    ccmpOptIn.hardwareCCMPTX(false);
    ccmpOptIn.stop();
    Peer amsdu;
    amsdu.start(0x0032);
    amsdu.transmitAMSDU();
    amsdu.stop();
    for(unsigned id:{0x0023,0x0024,0x0027,0x0029,0x002a,0x002b}){
        Peer legacy;legacy.start(uint16_t(id));legacy.backgroundScan();legacy.stop();
    }
    Peer background;
    background.start(0x0032);
    background.backgroundScan();
    background.stop();
    Peer directed;
    directed.start(0x0032);
    directed.backgroundScan(false,false,true);
    directed.stop();
    for(bool refuseRFBus:{false,true}){
        Peer fastScan;
        fastScan.start(0x0032);
        fastScan.backgroundScan(true,refuseRFBus);
        fastScan.stop();
    }
    Peer roam;
    roam.start(0x0032);
    roam.roamHoldsInterface();
    roam.stop();
    {
        for(unsigned id:{0x002b,0x002d,0x002e}){Peer legacy;legacy.start(id);legacy.externalSAE();legacy.stop();}
        puts("AR9285: external authentication, PMF and port authorization passed");
    }
    Peer sae;
    sae.start(0x0032);
    sae.externalSAE();
    sae.stop();
    {Peer overDS;overDS.start(0x0032);overDS.externalSAE(false,false,true);overDS.stop();}
    Peer ft;
    ft.start(0x0032);
    ft.externalSAE(true);
    ft.stop();
    for(const auto id:{0x0032,0x0036}){
        Peer irq;
        irq.start(uint16_t(id));
        irq.recoverPolledIRQ();
        irq.stop();
    }
    Peer ar9565Polling;
    ar9565Polling.start(0x0036,1,false,false,Peer::Interrupt::Polling);
    ar9565Polling.protectedHTTraffic();
    ar9565Polling.stop();
    Peer ar9565INTx;
    ar9565INTx.start(0x0036,1,false,false,Peer::Interrupt::SharedLine);
    ar9565INTx.sharedIRQ();
    ar9565INTx.stop();
    Peer ar9565RX;
    ar9565RX.start(0x0036,1,false,true);
    ar9565RX.hardwareCCMPRX();
    ar9565RX.stop();
    Peer ar9565TX;
    ar9565TX.start(0x0036,1,true);
    ar9565TX.hardwareCCMPTX(false);
    ar9565TX.stop();
    Peer ar9565Width;
    ar9565Width.start(0x0036);
    ar9565Width.ht40Coexistence();
    ar9565Width.stop();
    Peer ar9565Background;
    ar9565Background.start(0x0036);
    ar9565Background.backgroundScan();
    ar9565Background.stop();
    Peer ar9565SAE;
    ar9565SAE.start(0x0036);
    ar9565SAE.externalSAE();
    ar9565SAE.stop();
    Peer polling;
    polling.start(0x0032);
    polling.exercisePCIMSIGuard();
    polling.stop();
    Peer noisy;
    noisy.start(0x0032);
    noisy.runtimeNoiseFloor();
    noisy.stop();
    Peer stalledMeasurement;
    stalledMeasurement.start(0x0032);
    stalledMeasurement.measureNoiseTimeout();
    stalledMeasurement.stop();
    Peer fault;
    fault.start(0x0036);
    assert(fault.device.controlRequest(Ath9kScan,fault.req,fault.reply)==kIOReturnSuccess);
    fault.tick();
    familyFixtureIRQRise(0x20U);
    fault.tick(1000);
    assert(fault.reply.phase==Ath9kRadioError&&fault.stateIs("Ath9kFamilyIRQMode","msi"));
    assert(fault.count("Ath9kFamilyIRQCalls")==0);
    assert(properties["Ath9kFamilyIRQLastFaultPolling"]==kOSBooleanTrue);
    assert(properties["Ath9kFamilyIRQLastFaultIRQEnabled"]==kOSBooleanTrue);
    fault.connect(false);
    familyFixtureStall(true,true);
    assert(fault.device.controlRequest(Ath9kDisconnect,fault.req,fault.reply)==kIOReturnSuccess);
    fault.tick(300);
    assert(fault.reply.phase==Ath9kRadioError&&properties["Ath9kFamilyBuffersRetained"]==kOSBooleanTrue);
    assert(!(pciCommand&4));
    fault.device.stop(&fault.provider);
    assert(unmaps==0&&frees==0&&dmaBytes);
    puts("Multi-family macOS adapter: legacy and EDMA scan including final RX completions, Probe TX, HT20/MCS TX, open/WPA2 A-MPDU reorder, BAR/DELBA, authorization, power and DMA quarantine passed");
    puts("AR9485: mixed RSN discovery, CCMP unicast, TKIP GTK receive/rekey, MIC reports and timed countermeasures passed");
    puts("AR9485: protected HT20 TX and bounded fast polling during TX and RX passed");
    puts("AR9485: deferred NF load during traffic, verified reset and fresh WPA2 after persistent timeout passed");
    puts("AR9485 and AR9565: polling policy, PCI MSI guard, verified reset and WPA2 reassociation passed");
    puts("AR9485: EDMA overlap, cross-AC completions, ring wrap, underrun isolation and TX-stall recovery passed");
    puts("AR9485: HT40/SGI, CSA session continuity, ANI and split EDMA RX passed");
    puts("AR9485: RX time budget, queue bypass, shared INTx and watchdog fallback passed");
    puts("AR9485: CCMP RX key-ring replacement, verified completion, replay and software fallback passed");
    puts("AR9485: EDMA TX A-MPDU with partial Block Ack/MPDU retry and optional TX CCMP passed");
    puts("AR9485: mismatched TX BA TID ignored, retries bounded with original CCMP PN, BAR advance and DELBA fallback passed");
    puts("AR9485: negotiated power-save notices, passive off-channel scan, home restore and preserved WPA2 passed");
    puts("AR9485: reassociation holds the BSD link with the controlled port closed until authorized");
    puts("AR9485: external SAE, M4 ACK + IGTK, protected ADDBA/DELBA and deauthentication across PTK rekey passed");
    puts("AR9485: FT with a current association and installed PTK/IGTK, queued TX A-MSDU and fast channel change/fallback passed");
    puts("AR9565: default attach, INTx and fast polling, HT40 fallback, WPA3/PMF, CCMP offload and background scan passed");
}
