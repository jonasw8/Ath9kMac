#pragma once
#include <stdint.h>
#include <stddef.h>

namespace Ath9k { namespace Spectral {
// The three pulse bytes follow the final FFT sample. A short HT20 packet
// may be missing bin zero or have two inserted bytes before the trailer.
// Read only the fixed metadata at the end, never a guessed bin offset.
struct Peak { uint16_t magnitude=0; uint8_t bin=0,exponent=0; };
inline bool ht20(uint8_t code,const uint8_t *data,size_t length,Peak &peak)
{
    if(!data||(code!=5&&code!=36&&code!=38)||length<62||length>65||
       !(data[length-1]&0x10))return false;
    const auto *m=data+length-7;
    const int index=int(m[2]>>2);
    const int bin=28+(index>=32?index-64:index);
    if(bin<0||bin>=56||(!bin&&length==62))return false;
    peak.magnitude=uint16_t((m[0]>>6)|(unsigned(m[1])<<2)|((m[2]&3U)<<10));
    peak.bin=uint8_t(bin);
    peak.exponent=m[3]&15U;
    return true;
}
// The 128-bin FFT has two 64-bin halves, two 3-byte peak records,
// a common exponent and three radar bytes. Reject ambiguous lengths.
struct WidePeak { Peak lower,upper; };
inline bool ht40(uint8_t code,const uint8_t *data,size_t n,WidePeak &peak)
{
    if(!data||n!=138||(code!=5&&code!=36&&code!=38)||!(data[137]&0x10U))return false;
    for(unsigned i=0;i<2;++i){
        const auto *m=data+128+3*i;
        auto &out=i?peak.upper:peak.lower;
        out.magnitude=uint16_t((m[0]>>6)|(unsigned(m[1])<<2)|((m[2]&3U)<<10));
        out.bin=uint8_t(i*64U+(m[2]>>2));
        out.exponent=data[134]&15U;
    }
    return true;
}
// A pulse observation is neither CAC nor evidence that TX is permitted.
inline uint8_t primaryPulse(uint8_t code,const uint8_t *data,size_t n)
{
    return data&&n>=3&&(code==5||code==36)&&(data[n-1]&0x11)==1 ? data[n-3] : 0;
}

// Passive diagnostics only. The interval ranges below are derived from
// drivers/net/wireless/ath/dfs_pattern_detector.c (Linux). Regions are
// 1 FCC, 2 ETSI, 3 JP. No detection authorizes transmission or starts CAC.
/*
 * Copyright (c) 2012 Neratec Solutions AG
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
// Radar records use compressed FFTs, not the spectral scan layout.
// Follow ath9k dfs.c: four peaks, bounded slope and change in slope.
// Do not infer a sweep from pulse duration alone.
inline bool chirped(const uint8_t *data,size_t n,int secondary){
    if(!data||n<3||!(data[n-1]&1U)||(data[n-1]&0x10U))return false;
    const unsigned stride=secondary?70:31;
    const size_t length=n-3,extra=length%stride;
    if(length/stride<4||(extra&&(!secondary||extra!=2)))return false;
    const bool both=secondary&&(data[n-1]&2U);
    int previous=0,step=0;
    for(unsigned i=0;i<4;++i){
        const auto *bins=data+extra+stride*i+(secondary?64:28);
        int current=(bins[2]>>2)^32;
        if(secondary){
            bool upper=secondary<0;
            if(both){
                const bool lowWeight=bins[0]&63U,highWeight=bins[3]&63U;
                if(!lowWeight&&!highWeight)return false;
                auto magnitude=[](const uint8_t *b){return (b[0]>>6)|(int(b[1])<<2)|((b[2]&3)<<10);};
                upper=highWeight&&(!lowWeight||magnitude(bins+3)>magnitude(bins));
            }
            current=upper?64+(bins[5]>>2):bins[2]>>2;
        }
        if(i){
            const int delta=current-previous;
            if(!delta||delta < -10||delta>10||(i>1&&(delta-step < -2||delta-step>2)))return false;
            step=delta;
        }
        previous=current;
    }
    return true;
}
struct Pattern {
    uint8_t region,id,minWidth,maxWidth;
    uint16_t minPRI,maxPRI;
    uint8_t threshold;
};
constexpr Pattern patterns[]={
    {2,0,0,1,1413,1445,9},
    {2,1,0,5,984,5016,5},
    {2,2,0,16,609,5016,8},
    {2,3,0,16,234,451,13},
    {2,4,19,32,234,516,10},
    {2,5,0,2,2484,3349,5},
    {2,6,0,2,817,2516,8},
    {1,0,0,1,1412,1444,9},
    {1,101,0,1,502,954,29},
    {1,102,0,1,922,2016,14},
    {1,103,0,1,1984,3082,9},
    {1,2,0,5,134,246,12},
    {1,3,6,11,184,516,8},
    {1,4,10,21,184,516,6},
    {1,6,0,1,317,349,5},
    {3,0,0,1,1412,1444,6},
    {3,1,2,3,3830,3862,6},
    {3,2,0,1,1372,1404,9},
    {3,3,0,4,3984,4016,9},
    {3,4,0,5,134,246,12},
    {3,5,6,11,184,516,8},
    {3,6,10,21,184,516,6},
    {3,5,0,1,317,349,5},
};
// A gap of one or two pulses can extend a train only after its PRI has
// stabilized. Missing pulses never count toward the detection threshold.
struct PulseTrain {
    uint32_t previous=0;
    uint16_t spacing=0;
    uint8_t count=0;
    bool extended=false;
    bool accept(const Pattern &rule){
        if(++count<rule.threshold)return false;
        count=1;spacing=0;extended=false;
        return true;
    }
    bool sample(const Pattern &rule,uint32_t stamp,unsigned width){
        if(width<rule.minWidth||width>rule.maxWidth)return false;
        const uint32_t delta=stamp-previous;
        if(count&&delta<rule.minPRI)return false;
        previous=stamp;
        if(count>=3&&!extended){
            for(unsigned periods=2;periods<=3;++periods){
                const unsigned expected=periods*spacing;
                if(delta+uint64_t(16)>=expected&&delta<=expected+16U){
                    extended=true;
                    return accept(rule);
                }
            }
        }
        if(!count||delta>rule.maxPRI){count=1;spacing=0;extended=false;return false;}
        if(!spacing||delta+16U<spacing||delta>spacing+16U){
            spacing=uint16_t(delta);count=2;extended=false;
            if(rule.threshold==2){count=1;return true;}
            return false;
        }
        extended=false;
        return accept(rule);
    }
};
// Track the two staggered ETSI families independently. Require at
// least two full cycles of distinct, recurring intervals.
struct Staggered {
    uint32_t last=0;
    uint16_t pri[12]={};
    unsigned used=0;
    bool started=false;
    bool sample(const Pattern &p,uint32_t ts,unsigned width){
        if(width<p.minWidth||width>p.maxWidth)return false;
        const uint32_t gap=ts-last;
        if(started&&gap<p.minPRI)return false;
        const bool first=!started;
        last=ts;started=true;
        if(first||gap>p.maxPRI){used=0;return false;}
        if(used<12)++used;
        for(unsigned i=used-1;i;--i)pri[i]=pri[i-1];
        pri[0]=uint16_t(gap);
        if(used+1<p.threshold)return false;
        for(unsigned period=2;period<=3;++period){
            if(used<period*2)continue;
            bool match=true;
            for(unsigned i=0;i<period;++i)for(unsigned j=0;j<i;++j)
                if(pri[i]+32U>=pri[j]&&pri[j]+32U>=pri[i])match=false;
            for(unsigned i=period;i<used;++i)
                if(pri[i]+16U<pri[i%period]||pri[i]>pri[i%period]+16U)match=false;
            if(match){used=0;return true;}
        }
        return false;
    }
};
// Preserve a second PRI hypothesis when another transmitter inserts
// pulses into an established train. Never count a pulse twice in one
// train. A time discontinuity invalidates both sets of candidates.
struct Interleaved {
    PulseTrain lane[2]={};
    unsigned misses[2]={};
    bool sample(const Pattern &p,uint32_t stamp,unsigned width){
        if(width<p.minWidth||width>p.maxWidth)return false;
        for(unsigned i=0;i<2;++i){
            auto &v=lane[i];
            if(v.count&&stamp-v.previous>uint32_t(p.maxPRI)*3U+16U){
                v=PulseTrain();misses[i]=0;
            }
        }
        for(unsigned i=0;i<2;++i){
            auto &v=lane[i];
            if(!v.spacing)continue;
            const uint32_t delta=stamp-v.previous;
            if(delta+16U>=v.spacing&&delta<=v.spacing+16U){
                misses[i]=0;return v.sample(p,stamp,width);
            }
        }
        for(unsigned i=0;i<2;++i){
            auto &v=lane[i];
            if(v.spacing)continue;
            if(v.count&&stamp-v.previous<p.minPRI)continue;
            return v.sample(p,stamp,width);
        }
        for(unsigned i=0;i<2;++i)if(++misses[i]>=p.threshold){
            lane[i]=PulseTrain();misses[i]=0;
        }
        return false;
    }
};
struct Detector {
    Staggered staggered[2]={};
    PulseTrain train[sizeof(patterns)/sizeof(patterns[0])]={};
    Interleaved parallel[sizeof(patterns)/sizeof(patterns[0])]={};
    uint32_t lastStamp=0;
    bool primed=false;
    uint8_t region=0;
    void begin(uint8_t code){
        region=code;
        for(auto &v:staggered)v=Staggered();
        for(auto &v:train)v=PulseTrain();
        for(auto &v:parallel)v=Interleaved();
        primed=false;longJP=PulseTrain();
    }
    PulseTrain longJP{};
    const Pattern *sample(uint32_t stamp,uint8_t raw,bool fast,bool sweep=false){
        if(!raw||!region)return nullptr;
        if(primed){
            const auto delta=stamp-lastStamp;
            if(!delta)return nullptr;
            if(delta>20000U)begin(region);
        }
        primed=true;lastStamp=stamp;
        const unsigned width=(raw*(fast?727U:800U)+500U)/1000U;
        // FCC type 5 requires one verified chirp. JP type 7 requires two.
        static constexpr Pattern fccLong={1,5,48,105,984,2016,1};
        static constexpr Pattern jpLong={3,7,48,105,984,2016,2};
        if(sweep&&width>=fccLong.minWidth&&width<=fccLong.maxWidth){
            if(region==1)return &fccLong;
            if(region==3&&longJP.sample(jpLong,stamp,width))return &jpLong;
        }
        const Pattern *hit=nullptr;
        for(unsigned i=0;i<sizeof(train)/sizeof(train[0]);++i){
            const auto &rule=patterns[i];
            if(rule.region!=region)continue;
            const bool stagger=region==2&&(rule.id==5||rule.id==6)&&
                staggered[rule.id-5].sample(rule,stamp,width);
            const bool split=parallel[i].sample(rule,stamp,width);
            if(!train[i].sample(rule,stamp,width)&&!stagger&&!split)continue;
            if(!hit||rule.maxPRI-rule.minPRI<hit->maxPRI-hit->minPRI)hit=&rule;
        }
        return hit;
    }
};
// Copy only strictly sized, decoded FFT samples. The exported value
// contains bins, not a DMA buffer or an 802.11 packet.
struct Spectrum {
    char hex[257]={};
    uint64_t sequence=0;
    uint32_t timestamp=0;
    void capture(const uint8_t *data,size_t bytes,uint32_t tsf){
        if(!data||(bytes!=63&&bytes!=138))return;
        constexpr char digits[]="0123456789abcdef";
        const unsigned bins=bytes==63?56:128;
        for(unsigned i=0;i<bins;++i){hex[i*2]=digits[data[i]>>4];hex[2*i+1]=digits[data[i]&15U];}
        hex[bins*2]=0;timestamp=tsf;++sequence;
    }
};
}}
