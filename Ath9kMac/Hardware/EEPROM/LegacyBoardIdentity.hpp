#pragma once
#include "../../Core/ChipCatalog.hpp"
#include "AR9287EEPROM.hpp"

namespace Ath9k::LegacyBoardIdentity {

struct Layout {
    uint16_t startWord;
    size_t words;
    size_t headerBytes;
};

// Packed PCI maps in Linux ath9k/eeprom.h, eeprom_def.c and eeprom_4k.c.
inline Layout layout(EepromLayout format)
{
    switch(format){
    case EepromLayout::Default: return {0x100,3256/2,64};
    case EepromLayout::FourK: return {64,376/2,32};
    case EepromLayout::AR9287: return {128,727/2,64};
    default: return {};
    }
}

inline bool headerCount(const uint16_t *words,bool swap,const Layout &map,size_t &count)
{
    using namespace AR9287EEPROM;
    const bool bigEndian=(byteAt(words,7,swap)&1U)!=0;
    const auto declared=field16(words,0,swap,bigEndian);
    if(!map.headerBytes||declared<map.headerBytes)return false;
    count=declared/2U;
    if(count>map.words)count=map.words;
    return true;
}

inline bool validAddress(const uint8_t mac[6])
{
    if(mac[0]&1U)return false;
    uint8_t any=0;
    for(unsigned i=0;i<6;++i)any|=mac[i];
    return any!=0;
}

inline AR9287EEPROM::ParseStatus decode(const uint16_t *words,size_t available,
    bool swap,EepromLayout format,AR9287EEPROM::BoardInfo &out)
{
    using namespace AR9287EEPROM;
    out=BoardInfo();
    size_t count=0;
    if(!words||available<10||!headerCount(words,swap,layout(format),count)||available<count)
        return ParseStatus::InvalidLength;
    uint16_t checksum=0;
    for(size_t i=0;i<count;++i)checksum^=words[i];
    if(checksum!=0xffffU)return ParseStatus::ChecksumMismatch;
    out.checksumValid=true;
    out.bigEndianFields=(byteAt(words,7,swap)&1U)!=0;
    out.lengthBytes=field16(words,0,swap,out.bigEndianFields);
    out.version=field16(words,4,swap,out.bigEndianFields);
    out.versionMajor=out.version>>12;
    out.versionMinor=out.version&0xfffU;
    if(out.versionMajor!=14||!out.versionMinor)return ParseStatus::UnsupportedVersion;
    for(unsigned i=0;i<2;++i)out.regulatoryDomain[i]=field16(words,8+2*i,swap,out.bigEndianFields);
    for(unsigned i=0;i<6;++i)out.mac[i]=byteAt(words,12+i,swap);
    if(!validAddress(out.mac))return ParseStatus::InvalidMac;
    out.opCapFlags=byteAt(words,6,swap);
    out.rxMask=byteAt(words,18,swap);
    out.txMask=byteAt(words,19,swap);
    return ParseStatus::OK;
}

} // namespace Ath9k::LegacyBoardIdentity
