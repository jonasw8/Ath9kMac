#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <libkern/OSAtomic.h>
#include "Ath9kPCIDevice.hpp"
#include "../Core/ChipCatalog.hpp"
#include "../Core/Version.hpp"
#include "../Hardware/Common/SiliconRevision.hpp"
#include "../Hardware/EEPROM/AR9287NVRAM.hpp"
#include "../Hardware/EEPROM/AR9300Records.hpp"
#include "../Hardware/Families/AR9003/AR9003EDMA.hpp"

namespace {

using namespace Ath9k;
namespace NV=AR9287NVRAM;
namespace Records=AR9300Records;

void delay(uint32_t us){IODelay(us);}

void publishBoard(IOService &service,const AR9287EEPROM::BoardInfo &board)
{
    char mac[18];
    snprintf(mac,sizeof(mac),"%02x:%02x:%02x:%02x:%02x:%02x",
        board.mac[0],board.mac[1],board.mac[2],board.mac[3],board.mac[4],board.mac[5]);
    service.setProperty("Ath9kProbeBoardMAC",mac);
    service.setProperty("Ath9kProbeBoardDomain0",board.regulatoryDomain[0],16);
    service.setProperty("Ath9kProbeBoardDomain1",board.regulatoryDomain[1],16);
    service.setProperty("Ath9kProbeBoardRXMask",board.rxMask,8);
    service.setProperty("Ath9kProbeBoardTXMask",board.txMask,8);
    service.setProperty("Ath9kProbeBoardOpFlags",board.opCapFlags,8);
    service.setProperty("Ath9kProbeBoardVersion",board.version,16);
}

const char *inspectLegacy(IOService &service,const ReadOnlyMMIO &registers,EepromLayout format)
{
    const auto map=LegacyBoardIdentity::layout(format);
    uint16_t magic=0,header[4]={};
    bool swap=false;
    auto status=NV::readWord(registers,0,magic,delay,100);
    if(status!=NV::ReadStatus::OK)return NV::readStatusName(status);
    if(!AR9287EEPROM::determineWordSwap(magic,swap))return "invalid-magic";
    for(unsigned i=0;i<4;++i){
        status=NV::readWord(registers,map.startWord+i,header[i],delay,100);
        if(status!=NV::ReadStatus::OK)return NV::readStatusName(status);
    }
    size_t count=0;
    if(!LegacyBoardIdentity::headerCount(header,swap,map,count))return "invalid-length";
    const auto bytes=count*sizeof(uint16_t);
    auto *words=static_cast<uint16_t *>(IOMalloc(bytes));
    if(!words)return "allocation-failed";
    for(unsigned i=0;i<4;++i)words[i]=header[i];
    for(size_t i=4;i<count;++i){
        status=NV::readWord(registers,uint16_t(map.startWord+i),words[i],delay,100);
        if(status!=NV::ReadStatus::OK)break;
    }
    AR9287EEPROM::BoardInfo board;
    const auto result=status==NV::ReadStatus::OK?
        LegacyBoardIdentity::decode(words,count,swap,format,board):AR9287EEPROM::ParseStatus::InvalidLength;
    IOFree(words,bytes);
    if(status!=NV::ReadStatus::OK)return NV::readStatusName(status);
    if(result!=AR9287EEPROM::ParseStatus::OK)return AR9287EEPROM::parseStatusName(result);
    publishBoard(service,board);
    return "board-header-validated";
}

bool readOTP(const ReadOnlyMMIO &registers,unsigned index,uint32_t &value)
{
    uint32_t ignored=0;
    if(!registers.read32(Records::kOTPTrigger+4*index,ignored))return false;
    for(unsigned i=0;i<100;++i){
        uint32_t status=0;
        if(!registers.read32(Records::kOTPStatus,status)||status==0xffffffffU)return false;
        if((status&7U)==4U)return registers.read32(Records::kOTPData,value);
        IODelay(10);
    }
    return false;
}

bool descending(const ReadOnlyMMIO &registers,bool otp,unsigned top,uint8_t *bytes,unsigned count)
{
    if(!count||count>top+1)return false;
    const unsigned width=otp?4:2;
    unsigned loaded=~0U;
    uint32_t word=0;
    for(unsigned i=0;i<count;++i){
        const unsigned address=top-i,index=address/width;
        if(index!=loaded){
            if(otp){if(!readOTP(registers,index,word))return false;}
            else{
                uint16_t value=0;
                if(NV::readWord(registers,index,value,delay,100,Records::kEEPROMStatus)!=NV::ReadStatus::OK)return false;
                word=value;
            }
            loaded=index;
        }
        bytes[i]=uint8_t(word>>(8*(address%width)));
    }
    return true;
}

const char *inspectEnhanced(IOService &service,const ReadOnlyMMIO &registers,const ChipProfile &chip)
{
    struct Source{unsigned top;bool otp;};
    const bool ar9485=chip.macVersion==0x240;
    const Source sources[]={{ar9485?0xfffU:0x3ffU,false},{ar9485?0x3ffU:0xfffU,false},
        {0x1ff,false},{0x3ff,true},{0x1ff,true}};
    constexpr auto capacity=Records::kRecordBytes+Records::kImageBytes;
    auto *record=static_cast<uint8_t *>(IOMalloc(capacity));
    if(!record)return "allocation-failed";
    auto *image=record+Records::kRecordBytes;
    const char *result="no-verified-record";
    for(const auto &source:sources){
        bool verified=false,haveImage=false;
        unsigned remaining=source.top+1,validRecords=0;
        Records::Header latest;
        for(unsigned i=0;i<100&&remaining>=4;++i){
            if(!descending(registers,source.otp,remaining-1,record,4))break;
            if((record[0]==0&&record[1]==0&&record[2]==0&&record[3]==0)||
               (record[0]==255&&record[1]==255&&record[2]==255&&record[3]==255))break;
            Records::Header h;
            if(!Records::header(record,remaining,Records::kImageBytes,h)){remaining-=4;continue;}
            if(!descending(registers,source.otp,remaining-1,record,h.length+6))break;
            remaining-=h.length+6;
            if(!Records::checksum(record,h))continue;
            verified=true;latest=h;++validRecords;
            const auto applied=Records::restore(record+4,h,image,haveImage);
            result=applied==Records::Restore::MissingReference?"compressed-record-template-required":
                applied==Records::Restore::Applied?"board-header-invalid":"checksum-valid-codec-or-layout-unsupported";
        }
        if(!verified)continue;
        service.setProperty("Ath9kProbeNVRAMSource",source.otp?"otp":"eeprom");
        service.setProperty("Ath9kProbeNVRAMTop",source.top,16);
        service.setProperty("Ath9kProbeNVRAMRecords",validRecords,16);
        service.setProperty("Ath9kProbeNVRAMCodec",latest.codec,8);
        service.setProperty("Ath9kProbeNVRAMReference",latest.reference,8);
        service.setProperty("Ath9kProbeNVRAMRecordBytes",latest.length,16);
        service.setProperty("Ath9kProbeNVRAMRecordVersion",(latest.major<<8)|latest.minor,16);
        AR9287EEPROM::BoardInfo board;
        if(haveImage&&Records::boardIdentity(image,Records::kImageBytes,board)){
            publishBoard(service,board);result="board-header-validated";
        }
        break;
    }
    IOFree(record,capacity);
    service.setProperty("Ath9kProbeEDMATXControlWords",chip.macVersion==0x280||chip.macVersion==0x2c0?24U:23U,8);
    return result;
}

} // namespace

// Separate IOKit class keeps diagnostic devices out of the app's control
// matching and prevents the AR9287 station from receiving non-AR9287 MMIO.
class Ath9kPCIProbe final:public IOService {
    OSDeclareDefaultStructors(Ath9kPCIProbe)
    const Ath9k::ChipProfile *candidate(IOPCIDevice *pci);
public:
    IOService *probe(IOService *provider,SInt32 *score)override;
    bool start(IOService *provider)override;
};

OSDefineMetaClassAndStructors(Ath9kPCIProbe,IOService)

IOService *Ath9kPCIDevice::probeReadOnly(IOService *provider, SInt32 *score)
{
    // IOKit may start a different service returned by probe(). It retains
    // that candidate before freeing the original station. Keep our own
    // reference until free(), and never copy profiles or IOUserClientClass.
    if (_readOnlyCandidate) return nullptr;
    auto *diagnostic = new Ath9kPCIProbe;
    if (!diagnostic) return nullptr;
    _readOnlyCandidate = diagnostic;
    if (!diagnostic->init() ||
        !diagnostic->setProperty("IOClass", "Ath9kPCIProbe") ||
        !diagnostic->setProperty("Ath9kEnableReadOnlyProbe", true)) return nullptr;
    const char *const metadata[] = {"CFBundleIdentifier", "IOProviderClass", "IOMatchCategory", "Ath9kMatchFamily"};
    for (const char *key : metadata) {
        auto *value = getProperty(key);
        if (value && !diagnostic->setProperty(key, value)) return nullptr;
    }
    if (score) *score = 2000;
    return diagnostic->probe(provider, score);
}

const Ath9k::ChipProfile *Ath9kPCIProbe::candidate(IOPCIDevice *pci)
{
    if(!pci||getProperty("Ath9kEnableReadOnlyProbe")!=kOSBooleanTrue)return nullptr;
    return Ath9k::findChip(pci->configRead16(kIOPCIConfigVendorID),pci->configRead16(kIOPCIConfigDeviceID));
}

IOService *Ath9kPCIProbe::probe(IOService *provider,SInt32 *score)
{
    return candidate(OSDynamicCast(IOPCIDevice,provider))?IOService::probe(provider,score):nullptr;
}

bool Ath9kPCIProbe::start(IOService *provider)
{
    using namespace Ath9k;
    auto *pci=OSDynamicCast(IOPCIDevice,provider);
    const auto *chip=candidate(pci);
    if(!chip||!IOService::start(provider))return false;
    if(!pci->open(this)){IOService::stop(provider);return false;}
    setProperty("Ath9kDriverVersion",kDriverVersion);
    setProperty("Ath9kProbeChipset",chip->name);
    setProperty("Ath9kProbeFamily",familyName(chip->family));
    setProperty("Ath9kProbePCIDevice",chip->deviceID,16);
    setProperty("Ath9kProbeSubsystemVendor",pci->configRead16(kIOPCIConfigSubSystemVendorID),16);
    setProperty("Ath9kProbeSubsystem",pci->configRead16(kIOPCIConfigSubSystemID),16);
    setProperty("Ath9kProbePCIExpress",chip->pcie);
    setProperty("Ath9kProbeEEPROMLayout",eepromLayoutName(chip->eepromLayout));
    setProperty("Ath9kProbeOperatingMode","read-only");
    const bool enhanced=chip->eepromLayout==EepromLayout::AR9300;
    setProperty("Ath9kProbeDMAFormat",enhanced?"edma":"legacy");
    if(enhanced){
        setProperty("Ath9kProbeEDMARXStatusBytes",AR9003EDMA::kReceiveStatusBytes,16);
        setProperty("Ath9kProbeEDMATXStatusBytes",AR9003EDMA::kTransmitStatusBytes,16);
        setProperty("Ath9kProbeEDMATXControlBytes",AR9003EDMA::kTransmitControlBytes,16);
    }
    const auto command=pci->configRead16(kIOPCIConfigCommand);
    const auto bar=pci->configRead32(kIOPCIConfigBaseAddress0);
    const char *result="unsafe-pci-command";
    if(command!=0xffffU&&!(command&4U)&&bar&&bar!=0xffffffffU&&!(bar&1U)){
        const bool restoreMemory=(command&2U)==0;
        if(restoreMemory)pci->setMemoryEnable(true);
        if((pci->configRead16(kIOPCIConfigCommand)&6U)==2U){
            auto *mapping=pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0,kIOMapReadOnly);
            result="bar0-map-failed";
            if(mapping){
                ReadOnlyMMIO registers;
                registers.attach(reinterpret_cast<volatile void *>(mapping->getVirtualAddress()),mapping->getLength(),OSSynchronizeIO);
                uint32_t raw=0;
                if(registers.read32(kAR9287SREVOffset,raw)){
                    const auto revision=decodeSREV(raw);
                    setProperty("Ath9kProbeSREV",raw,32);
                    setProperty("Ath9kProbeMACVersion",revision.macVersion,16);
                    setProperty("Ath9kProbeMACRevision",revision.macRevision,8);
                    const auto range=stationRevisionRange(*chip);
                    const bool match=revision.valid&&revision.macVersion==chip->macVersion&&
                        revision.macRevision>=range.minimum&&revision.macRevision<=range.maximum;
                    setProperty("Ath9kProbeSiliconVerified",match);
                    result=match?(enhanced?inspectEnhanced(*this,registers,*chip):
                        inspectLegacy(*this,registers,chip->eepromLayout)):"silicon-mismatch";
                }else result="srev-unreadable";
                registers.detach();
                mapping->release();
            }
        }
        if(restoreMemory)pci->setMemoryEnable(false);
    }
    pci->close(this);
    setProperty("Ath9kProbeStatus",result);
    registerService();
    return true;
}
