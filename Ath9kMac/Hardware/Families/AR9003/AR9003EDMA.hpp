#pragma once
#include <stdint.h>
#include <stddef.h>

namespace Ath9k::AR9003EDMA {

// Device-owned status words differ from the in-place AR9002 descriptors.
// Layout and fields use Linux ath9k/ar9003_mac.{c,h} and mac.h.
constexpr size_t kReceiveStatusBytes=48;
constexpr size_t kTransmitStatusBytes=36;
constexpr size_t kTransmitControlBytes=128;
constexpr uint32_t kVendor=0x168c0000U;
constexpr uint32_t kTransmit=0x8000U;
constexpr uint32_t kControl=0x4000U;
enum class Result { Pending, Complete, FrameError, Chained, Invalid };

inline uint32_t word(const uint8_t *p,unsigned index)
{
    const auto *w=p+4*index;
    return uint32_t(w[0])|(uint32_t(w[1])<<8)|(uint32_t(w[2])<<16)|(uint32_t(w[3])<<24);
}

struct ReceiveStatus {
    uint32_t timestamp=0;
    uint16_t length=0;
    uint8_t rate=0,rssi=0,keyIndex=255;
    bool wide=false,shortGI=false,aggregate=false,moreAggregate=false,firstAggregate=false;
    uint32_t flags=0;
};

inline Result receive(const uint8_t *p,size_t capacity,ReceiveStatus &out)
{
    out=ReceiveStatus();
    if(!p||capacity<kReceiveStatusBytes)return Result::Invalid;
    const auto flags=word(p,11);
    if(!(flags&1U))return Result::Pending;
    const auto info=word(p,0);
    if((info&0xffffc000U)!=kVendor)return Result::Invalid;
    const auto length=word(p,2);
    out.length=length&0xfffU;
    out.timestamp=word(p,3);
    out.rate=uint8_t(word(p,1)>>24);out.rssi=uint8_t(word(p,5)>>24);
    out.wide=(word(p,4)&2U)!=0;out.shortGI=(word(p,4)&1U)!=0;
    out.aggregate=(flags&(1U<<17))!=0;out.moreAggregate=(flags&(1U<<16))!=0;
    out.firstAggregate=(flags&(1U<<29))!=0;out.flags=flags;
    if((flags&0x110U)==0x100U)out.keyIndex=(flags>>9)&127U;
    if(length&0x1000U)return Result::Chained;
    if(!(flags&2U)||(flags&0xc000003cU))return Result::FrameError;
    if(out.length<4||out.length>capacity-kReceiveStatusBytes)return Result::Invalid;
    return Result::Complete;
}

struct TransmitStatus {
    uint32_t timestamp=0,errors=0;
    uint64_t blockAck=0;
    uint16_t descriptor=0,sequence=0;
    uint8_t queue=0,tid=0,finalSeries=0,longRetries=0;
    bool acked=false,hasBlockAck=false,txopExceeded=false;
};

inline Result transmit(const uint8_t *p,size_t length,TransmitStatus &out)
{
    out=TransmitStatus();
    if(!p||length<kTransmitStatusBytes)return Result::Invalid;
    const auto status=word(p,8);
    if(!(status&1U))return Result::Pending;
    const auto info=word(p,0);
    const unsigned queue=(info>>8)&15U;
    if((info&0xffffc000U)!=(kVendor|kTransmit)||queue>9||status==0xffffffffU)return Result::Invalid;
    const auto flags=word(p,3);
    out.queue=queue;out.sequence=(status>>1)&4095U;out.finalSeries=(status>>21)&3U;out.tid=status>>28;
    out.descriptor=word(p,1)>>16;out.timestamp=word(p,4);out.longRetries=(flags>>8)&15U;
    out.errors=flags&0x000f000eU;
    out.txopExceeded=(status&0x00020000U)!=0;
    out.acked=(flags&1U)&&!out.errors&&!out.txopExceeded;
    out.hasBlockAck=(word(p,2)&0x40000000U)!=0;
    if(out.hasBlockAck)out.blockAck=uint64_t(word(p,5))|(uint64_t(word(p,6))<<32);
    return out.errors||out.txopExceeded?Result::FrameError:Result::Complete;
}

} // namespace Ath9k::AR9003EDMA
