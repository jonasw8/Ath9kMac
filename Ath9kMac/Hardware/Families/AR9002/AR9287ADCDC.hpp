#pragma once
#include "AR9002PHYCalibrator.hpp"
namespace Ath9k { namespace AR9287ADCDC {
using Bus=AR9002PHYCalibrator::Bus;
struct State {bool pending=false,valid=false;uint64_t started=0,next=0,completed=0,timeouts=0;uint32_t failedOffset=0;};
inline bool read(const Bus &b,uint32_t off,uint32_t &v,State &s){s.failedOffset=off;return b.read32&&b.read32(b.ctx,off,&v)&&!AR9002RXPreflight::suspicious(v);}
inline bool write(const Bus &b,uint32_t off,uint32_t v,State &s){s.failedOffset=off;return b.write32&&b.write32(b.ctx,off,v);}
inline bool begin(const Bus &b,uint64_t now,State &s){
    if(s.pending)return false;
    uint32_t timing=0;if(!read(b,0x9920,timing,s)||(timing&0x10000U))return false;
    s.pending=true;s.started=now;
    return write(b,0x9920,(timing&~0xf000U)|(10U<<12),s)&&write(b,0x99f0,2,s)&&
        write(b,0x9920,(timing&~0xf000U)|(10U<<12)|0x10000U,s);
}
enum class Progress {Pending,Complete,Failed};
inline Progress poll(const Bus &b,uint64_t now,State &s){
    if(!s.pending||now<s.started)return Progress::Failed;
    uint32_t timing=0;if(!read(b,0x9920,timing,s))return Progress::Failed;
    if(timing&0x10000U){if(now-s.started<30000)return Progress::Pending;++s.timeouts;return Progress::Failed;}
    for(unsigned chain=0;chain<2;++chain){uint32_t m[4]={},old=0;const uint32_t stride=chain*0x1000U;
        for(unsigned i=0;i<4;++i)if(!read(b,0x9c10+stride+4*i,m[i],s))return Progress::Failed;
        // The Linux I path is unsigned, including its wrap before division;
        // the Q path is signed and truncates toward zero. Avoid signed UB.
        const uint32_t iCorrection=uint32_t((m[1]-m[0])*2U)/32768U&511U;
        const int64_t qDifference=int64_t(int32_t(m[2]))-int64_t(int32_t(m[3]));
        const uint32_t qCorrection=uint32_t((qDifference*2)/32768)&511U;
        if(!read(b,0x99b4+stride,old,s)||!write(b,0x99b4+stride,
            (old&0xc0000fffU)|(qCorrection<<12)|(iCorrection<<21)|(chain?0U:0x80000000U),s))return Progress::Failed;
    }
    if(!write(b,0x99f0,0,s))return Progress::Failed;
    s.pending=false;s.valid=true;s.next=now+1200000;++s.completed;s.failedOffset=0;return Progress::Complete;
}
inline bool abort(const Bus &b,State &s){
    if(!s.pending)return true;
    uint32_t timing=0;const bool ok=read(b,0x9920,timing,s)&&write(b,0x9920,timing&~0x10000U,s)&&write(b,0x99f0,0,s);
    s.pending=false;return ok;
}
} }
