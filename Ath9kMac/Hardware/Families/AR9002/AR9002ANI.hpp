/*
 * Copyright (c) 2008-2011 Atheros Communications Inc.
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

#pragma once
#include "../../Common/RegisterPlan.hpp"
#include "../../RX/AR9002RXEngine.hpp"
// AR9287 branch of Linux ath9k ani.c/ar5008_phy.c/ani.h. No AR9003
// MRC-CCK control. PHY error counters are measured against idle listen time.
namespace Ath9k { namespace AR9002ANI {
using Bus=AR9002RXEngine::Bus;
struct State {
    bool initialized=false,ofdmTurn=true,weak=true;
    uint8_t ofdm=3,cck=2;
    uint32_t high=0,low=0,ext=0;
    uint64_t listen=0,ofdmErrors=0,cckErrors=0,cycles=0,busy=0,changes=0;
    uint64_t nextMs=0;
    uint32_t failedOffset=0;
};
inline bool writable(uint32_t r){
    const uint32_t registers[]={0x0040,0x80ec,0x80f0,0x80f4,0x80f8,0x812c,0x8130,0x8134,0x8138,
        0x9858,0x9840,0x9924,0x99bc,0x9868,0x986c,0x99c0};
    for(auto x:registers)if(r==x)return true;
    return false;
}
inline bool write(const Bus &b,State &s,uint32_t r,uint32_t v){s.failedOffset=r;return b.write32&&b.write32(b.ctx,r,v);}
inline bool read(const Bus &b,State &s,uint32_t r,uint32_t &v){s.failedOffset=r;return AR9002RXEngine::read(b,r,v);}
inline bool initialize(const Bus &b,State &s,uint64_t now){
    s=State();
    if(!read(b,s,0x9868,s.high)||!read(b,s,0x986c,s.low)||!read(b,s,0x99c0,s.ext)||
        !write(b,s,0x812c,0)||!write(b,s,0x8134,0)||!write(b,s,0x8130,0x00020000)||
        !write(b,s,0x8138,0x02000000)||!write(b,s,0x0040,0))return false;
    s.initialized=true;s.nextMs=now+1000;s.failedOffset=0;return true;
}
inline RegisterPlan controls(const State &s,uint8_t ofdm,uint8_t cck,int rssi){
    RegisterPlan p;if(ofdm>9||cck>8)return p;
    const uint8_t spur[]={0,1,2,3,4,5,6,7,7,7},first[]={0,1,2,2,3,4,5,6,7,8};
    const uint32_t step=uint32_t(first[ofdm]>cck?first[ofdm]:cck)*2;
    p.add(0x9858,0x0003f000,step<<12);p.add(0x9840,0x00000fc0,step<<6);
    const uint32_t cycle=uint32_t(spur[ofdm]+1)*2;
    p.add(0x9924,0x000000fe,cycle<<1);p.add(0x99bc,0x0000fe00,(cycle-1)<<9);
    const bool weak=rssi<=40||ofdm<8;
    p.add(0x9868,0x7ffe001f,weak?s.high:0x7ffe001f);
    p.add(0x986c,0x0fffff01,weak?s.low:0x0fffff00);
    p.add(0x99c0,0x0fffffff,weak?s.ext:0x0fffffff);
    return p;
}
enum class Result{Idle,Adjusted,ReadFailure,WriteFailure};
inline Result monitor(const Bus &b,State &s,uint64_t now,unsigned clockMHz,int rssi){
    if(!s.initialized||now<s.nextMs)return Result::Idle;
    s.nextMs=now+1000;uint32_t cycles=0,rx=0,tx=0,busy=0,ofdm=0,cck=0;
    if(!write(b,s,0x0040,2))return Result::WriteFailure;
    const bool sampled=read(b,s,0x80f8,cycles)&&read(b,s,0x80f0,rx)&&read(b,s,0x80ec,tx)&&
        read(b,s,0x80f4,busy)&&read(b,s,0x812c,ofdm)&&read(b,s,0x8134,cck);
    bool cleared=true;
    const uint32_t counters[]={0x80ecU,0x80f0U,0x80f4U,0x80f8U,0x812cU,0x8134U};
    for(uint32_t reg:counters)
        cleared=write(b,s,reg,0)&&cleared;
    cleared=write(b,s,0x0040,0)&&cleared; // Always release counter freeze.
    if(!sampled)return Result::ReadFailure;
    if(!cleared)return Result::WriteFailure;
    s.cycles+=cycles;s.busy+=busy;
    if(!clockMHz||uint64_t(rx)+tx>=cycles)return Result::Idle;
    s.listen+=(uint64_t(cycles)-rx-tx)/(clockMHz*1000U);
    s.ofdmErrors+=ofdm&0xffffffU;s.cckErrors+=cck&0xffffffU;
    if(s.listen<=300)return Result::Idle;
    const uint64_t ofdmRate=s.ofdmErrors*1000/s.listen,cckRate=s.cckErrors*1000/s.listen;
    uint8_t o=s.ofdm,c=s.cck;
    if(ofdmRate<200&&cckRate<100){
        if(s.ofdmTurn&&o)o--;else if(c)c--;else if(o)o--;
        s.ofdmTurn=!s.ofdmTurn;
    }else if(ofdmRate>500){if(o<9)++o;s.ofdmTurn=false;}
    else if(cckRate>200){if(c<8)++c;s.ofdmTurn=true;}
    else return Result::Idle;
    if(rssi<=7&&c>6)c=6;
    s.listen=s.ofdmErrors=s.cckErrors=0;
    if(o==s.ofdm&&c==s.cck)return Result::Idle;
    const auto p=controls(s,o,c,rssi);
    for(size_t i=0;i<p.count;++i){const auto &op=p.entries[i];uint32_t old=0;
        if(!read(b,s,op.offset,old))return Result::ReadFailure;
        if(!write(b,s,op.offset,RegisterPlan::apply(old,op)))return Result::WriteFailure;
    }
    s.ofdm=o;s.cck=c;s.weak=rssi<=40||o<8;++s.changes;s.failedOffset=0;return Result::Adjusted;
}
} }
