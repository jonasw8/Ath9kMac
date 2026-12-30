#pragma once
#include "Station.hpp"
namespace Ath9k { namespace RXData {
struct Fragments {
    struct Slot{bool active=false,encrypted=false;uint16_t sequence=0;uint8_t next=0;size_t length=0,header=0;
        uint64_t lastMs=0,pn=0,epoch=0;uint8_t bytes[2048]={};} slots[17];
    uint64_t dropped=0,completed=0;
    void reset(){for(auto &s:slots)s.active=false;}
    // Return zero while pending or rejected. `result` aliases the input or
    // this object's heap storage; the caller must consume it synchronously.
    size_t accept(const uint8_t *p,size_t n,bool encrypted,uint64_t pn,uint64_t now,const uint8_t *&result,uint64_t epoch=0){
        result=nullptr;if(!p||n<24||(p[0]&15U)!=8)return 0;
        const bool qos=(p[0]&0x80U)!=0;const size_t header=qos?26:24;
        if(n<header||(p[1]&0x80U))return 0;
        const uint16_t sequence=Station::le16(p+22)>>4;const uint8_t frag=p[22]&15U;
        const bool more=(p[1]&4U)!=0;
        if(!frag&&!more){result=p;return n;}
        if((p[4]&1U)||(qos&&(p[24]&0x80U))||n==header){++dropped;return 0;}
        const unsigned tid=qos?(p[24]&15U):16;auto &s=slots[tid];
        if(!frag){s.active=true;s.next=0;s.lastMs=now;s.pn=0;s.sequence=sequence;s.encrypted=encrypted;s.epoch=epoch;s.header=header;
            s.length=header;Station::copy(s.bytes,p,header);}
        if(!s.active||s.sequence!=sequence||s.next!=frag||s.encrypted!=encrypted||s.epoch!=epoch||s.header!=header||
            !Station::equal(s.bytes+4,p+4,18)||s.bytes[0]!=p[0]||(s.bytes[1]&0xc3U)!=(p[1]&0xc3U)||
            now<s.lastMs||(frag&&now-s.lastMs>1000)||(encrypted&&frag&&pn!=s.pn+1)||
            n-header>sizeof(s.bytes)-s.length){s.active=false;++dropped;return 0;}
        Station::copy(s.bytes+s.length,p+header,n-header);s.length+=n-header;s.lastMs=now;s.pn=pn;++s.next;
        if(more){if(frag==15){s.active=false;++dropped;}return 0;}
        s.active=false;s.bytes[1]&=~4U;s.bytes[22]&=0xf0U;result=s.bytes;++completed;return s.length;
    }
};
using Deliver=void(*)(void *,const uint8_t *,size_t);
inline bool amsdu(const uint8_t *p,size_t n,const uint8_t local[6],const uint8_t peer[6],
                  uint8_t scratch[1514],void *ctx,Deliver deliver){
    if(!p||n<40||(p[0]&0x40U)||(p[0]&0x8fU)!=0x88U||(p[1]&0xc7U)!=2||!(p[24]&0x80U)||
        !Station::equal(p+4,local,6)||!Station::equal(p+10,peer,6)||(Station::le16(p+22)&15U))return false;
    // Validate the entire aggregate before delivering any subframe. In
    // particular the first DA cannot reinterpret an LLC/SNAP header.
    for(unsigned pass=0;pass<2;++pass){size_t at=26;unsigned frames=0;
        while(at<n){if(n-at<22||++frames>32)return false;
            const uint8_t *m=p+at;const size_t length=(size_t(m[12])<<8)|m[13];
            const uint8_t snap[]={0xaa,0xaa,3,0,0,0};
            if(length<8||length>1508||length>n-at-14||!Station::equal(m+14,snap,6)||m[20]<6||
                (!(m[0]&1U)&&!Station::equal(m,local,6))||(m[6]&1U))return false;
            if(pass){Station::copy(scratch,m,12);Station::copy(scratch+12,m+20,length-6);
                if(deliver)deliver(ctx,scratch,length+6);}
            const size_t end=at+14+length;if(end==n)break;
            const size_t padded=(14+length+3U)&~size_t(3U);
            if(padded>n-at||n-at-padded<22)return false;
            at+=padded;
        }
        if(!frames)return false;
    }
    return true;
}
} }
