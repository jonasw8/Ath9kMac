#pragma once
#include "LegacyBoardIdentity.hpp"
#include "../Common/ReadOnlyMMIO.hpp"

namespace Ath9k::AR9300Records {

// PCI AR9300 EEPROM/OTP stores records descending from the end of the
// image. Based on Linux ath9k/ar9003_eeprom.c and ar9003_eeprom.h.
constexpr size_t kImageBytes=1088;
constexpr size_t kRecordBytes=kImageBytes+6;
constexpr uint32_t kEEPROMStatus=0x4084;
constexpr uint32_t kOTPTrigger=0x14000;
constexpr uint32_t kOTPStatus=0x15f18;
constexpr uint32_t kOTPData=0x15f1c;

struct Header {
    unsigned codec=0,reference=0,length=0,major=0,minor=0;
};

inline bool header(const uint8_t *bytes,unsigned available,unsigned limit,Header &out)
{
    out=Header();
    if(!bytes||available<4)return false;
    out.codec=bytes[0]>>5;
    out.reference=(bytes[0]&31U)|((bytes[1]>>2)&32U);
    out.length=((unsigned(bytes[1])<<4)&0x7f0U)|(bytes[2]>>4);
    out.major=bytes[2]&15U;
    out.minor=bytes[3];
    return out.length&&out.length<=limit&&out.length+6<=available;
}

inline bool checksum(const uint8_t *record,const Header &h)
{
    uint16_t sum=0;
    for(unsigned i=0;i<h.length;++i)sum=uint16_t(sum+record[4+i]);
    return sum==(unsigned(record[4+h.length])|(unsigned(record[5+h.length])<<8));
}

inline bool validDelta(const uint8_t *data,size_t length)
{
    size_t offset=0;
    for(size_t at=0;at<length;){
        if(length-at<2)return false;
        offset+=data[at++];
        const size_t amount=data[at++];
        if(offset>kImageBytes||amount>kImageBytes-offset||amount>length-at)return false;
        offset+=amount;
        at+=amount;
    }
    return true;
}

enum class Restore { Unsupported, MissingReference, Applied };

inline Restore restore(const uint8_t *data,const Header &h,uint8_t *image,bool &haveImage)
{
    if(h.codec==0&&h.length==kImageBytes){
        for(unsigned i=0;i<kImageBytes;++i)image[i]=data[i];
        haveImage=true;
        return Restore::Applied;
    }
    if(h.codec!=3||!validDelta(data,h.length))return Restore::Unsupported;
    // Reference 0 patches the preceding image. Nonzero IDs select one of
    // ath9k's board templates, which must be supplied before replay.
    if(h.reference||!haveImage){
        haveImage=false;
        return Restore::MissingReference;
    }
    size_t offset=0;
    for(size_t at=0;at<h.length;){
        offset+=data[at++];
        const auto amount=data[at++];
        for(unsigned i=0;i<amount;++i)image[offset++]=data[at++];
    }
    return Restore::Applied;
}

inline bool boardIdentity(const uint8_t *image,size_t length,AR9287EEPROM::BoardInfo &out)
{
    out=AR9287EEPROM::BoardInfo();
    if(!image||length!=kImageBytes||!image[0]||image[0]==255)return false;
    for(unsigned i=0;i<6;++i)out.mac[i]=image[2+i];
    if(!LegacyBoardIdentity::validAddress(out.mac))return false;
    const bool bigEndian=image[34]&1U;
    for(unsigned i=0;i<2;++i){
        const unsigned base=28+2*i;
        out.regulatoryDomain[i]=bigEndian?(unsigned(image[base])<<8)|image[base+1]:
            unsigned(image[base])|(unsigned(image[base+1])<<8);
    }
    out.lengthBytes=kImageBytes;out.version=image[0];out.versionMinor=image[1];
    out.bigEndianFields=bigEndian;
    out.opCapFlags=image[33];out.txMask=image[32]>>4;out.rxMask=image[32]&15U;
    out.checksumValid=true;
    return out.txMask&&out.rxMask&&!(out.txMask&~7U)&&!(out.rxMask&~7U);
}

} // namespace Ath9k::AR9300Records
