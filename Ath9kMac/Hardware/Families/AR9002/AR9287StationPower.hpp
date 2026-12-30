/*
 * Copyright (c) 2008-2011 Atheros Communications Inc.
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
#pragma once
#include "../../80211/PowerSave.hpp"
#include "../../Common/RegisterPlan.hpp"
#include "../../RX/AR9002RXEngine.hpp"
// Linux hw.c: AR9287 has no ATH9K_HW_CAP_AUTOSLEEP. Network sleep
// therefore uses FORCE_WAKE_ON_INT=2, not the AR9300 autosleep branch.
namespace Ath9k { namespace AR9287StationPower {
using Bus=AR9002RXEngine::Bus;
inline bool readRegister(const Bus &b,uint32_t off,uint32_t &v){return AR9002RXEngine::read(b,off,v);}
inline bool tsf(const Bus &b,uint64_t &out){
    for(unsigned i=0;i<3;++i){uint32_t high=0,low=0,again=0;
        // TSF is a counter; every low-word bit pattern is legitimate.
        if(!b.read32||!b.read32(b.ctx,0x8050,&high)||!b.read32(b.ctx,0x804c,&low)||!b.read32(b.ctx,0x8050,&again))return false;
        if(high==again){out=(uint64_t(high)<<32)|low;return true;}}
    return false;
}
inline bool plan(const PowerSave::Schedule &s,RegisterPlan &out){
    out=RegisterPlan();if(s.interval<10240||s.dtimPeriod<s.interval)return false;
    return out.put(0x8200,s.nextTBTT)&&out.put(0x8220,s.interval)&&out.put(0x8224,s.interval)&&
        out.add(0x8018,0x0000ff00,10U<<8)&&out.put(0x8214,s.nextDTIM)&&out.put(0x8210,s.nextTIM)&&
        out.put(0x80d4,(80U<<21)|0x80000U)&&out.put(0x80d8,1U<<21)&&
        out.put(0x8230,s.interval)&&out.put(0x8234,s.dtimPeriod)&&out.add(0x8240,0x31,0x31)&&out.put(0x813c,0x4240);
}
inline bool writable(uint32_t off){constexpr uint32_t regs[]={0x8200,0x8220,0x8224,0x8018,0x8214,0x8210,0x80d4,0x80d8,0x8230,0x8234,0x8240,0x813c,0x8004,0x704c};
    for(auto r:regs)if(r==off)return true;
    return false;
}
inline bool program(const Bus &b,const RegisterPlan &p){
    if(!b.write32)return false;
    for(size_t i=0;i<p.count;++i){const auto &op=p.entries[i];uint32_t old=0,observed=0;
        if(!writable(op.offset)||!readRegister(b,op.offset,old))return false;
        const uint32_t value=(old&~op.mask)|op.bits;
        if(!b.write32(b.ctx,op.offset,value)||!readRegister(b,op.offset,observed))return false;
        // Next-event counters advance autonomously at TBTT/TIM/DTIM.
        if(op.offset!=0x8200&&op.offset!=0x8210&&op.offset!=0x8214&&
           (observed&op.mask)!=(value&op.mask))return false;}
    return true;
}
inline bool wake(const Bus &b){
    uint32_t force=0;if(!b.write32||!b.delayUs||!readRegister(b,0x704c,force)||!b.write32(b.ctx,0x704c,force|1U))return false;
    for(unsigned elapsed=0;elapsed<10000;elapsed+=50){uint32_t rtc=0;
        if(!readRegister(b,0x7044,rtc))return false;
        if((rtc&15U)==2U)return true;
        b.delayUs(b.ctx,50);}
    return false;
}
inline bool doze(const Bus &b){uint32_t sta=0,observed=0;
    return b.write32&&readRegister(b,0x8004,sta)&&b.write32(b.ctx,0x8004,sta|0x40000U)&&
        readRegister(b,0x8004,observed)&&(observed&0x40000U)&&b.write32(b.ctx,0x704c,2U);
}
inline bool clearPM(const Bus &b){uint32_t sta=0;return b.write32&&readRegister(b,0x8004,sta)&&b.write32(b.ctx,0x8004,sta&~0x40000U);}
} }
