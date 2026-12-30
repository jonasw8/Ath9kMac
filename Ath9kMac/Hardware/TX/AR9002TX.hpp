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
#include "../RX/AR9002RXEngine.hpp"
#include <stddef.h>
// AR5416/AR9287 legacy format and QCU/DCU order from Linux ath9k
// mac.h, ar9002_mac.c, mac.c (2687c848e578). OS owns mapping and sync.
namespace Ath9k { namespace AR9002TX {
struct alignas(4) Descriptor {
    uint32_t link=0,data=0,control[12]={},status[10]={};
};
static_assert(sizeof(Descriptor)==96,"AR9287 TX descriptor ABI");
constexpr uint32_t kNoACK=0x01000000U;
struct Parameters {
    uint32_t bufferDMA=0;
    uint32_t nextDescriptorDMA=0;
    uint16_t length=0;
    uint8_t rate=0x1b, tries=7, power=10, chains=3;
    uint8_t fallbackRates[3]={},fallbackTries[3]={};
    bool noACK=false,interrupt=true,durationUpdate=false,ctsProtect=false,rtsProtect=false;
    uint8_t headerPadding=0;bool shortGI=false,wide=false,aggregate=false,aggregateFirst=false,aggregateLast=false;
    uint8_t sgiSeries=0,wideSeries=0,stbcSeries=0;
    uint16_t aggregateLength=0;uint8_t delimiters=0;
    bool hardwareCCMP=false;uint8_t keyIndex=4;
    uint8_t protectionRate=0;uint16_t durations[4]={};bool protectedSeries[4]={};
};
inline const char *invalidParameters(const Parameters &p) {
    if(!p.bufferDMA||(p.bufferDMA&3U)||(p.nextDescriptorDMA&3U))return "dma-address";
    if(p.length<20||p.length>2048)return "frame-length";
    if(!p.tries||p.tries>15||p.rate>=0x90)return "primary-rate-or-tries";
    if(p.power>63||!p.chains||p.chains>3)return "power-or-chainmask";
    if((p.headerPadding&&p.length<26)||p.headerPadding>2||p.headerPadding==1||unsigned(p.length)+p.headerPadding>2048)
        return "header-padding";
    if((p.shortGI||p.wide||((p.sgiSeries|p.wideSeries)&1U))&&p.rate<0x80)return "ht-flags-on-legacy-rate";
    for(unsigned j=0;j<4;++j)if(p.stbcSeries&(1U<<j)){
        const auto rate=j?p.fallbackRates[j-1]:p.rate;
        if(p.chains!=3||p.noACK||rate<0x80||rate>0x87||(j&&!p.fallbackTries[j-1]))return "invalid-stbc-series";
    }
    if((p.sgiSeries|p.wideSeries|p.stbcSeries)&~15U)return "invalid-ht-series-mask";
    if(p.aggregate){
        if(p.rate<0x80)return "aggregate-legacy-rate";
        if(p.noACK)return "aggregate-no-ack";
        if(!p.headerPadding)return "aggregate-missing-qos-padding";
        // AR_AggrLen is a 16-bit field, unlike the per-MPDU frame length.
        if(!p.aggregateLength||p.aggregateLength<=p.length)return "aggregate-length";
    }else if(p.aggregateFirst||p.aggregateLast||p.aggregateLength||p.delimiters)return "unexpected-aggregate-fields";
    if((p.ctsProtect&&p.rtsProtect)||((p.ctsProtect||p.rtsProtect)&&(!p.protectionRate||p.noACK)))
        return "rts-cts-parameters";
    for(auto duration:p.durations)if(duration>0x7fffU)return "rate-duration";
    bool ended=false;
    for(unsigned i=0;i<3;++i){
        if(((p.sgiSeries|p.wideSeries)&(2U<<i))&&(!p.fallbackTries[i]||p.fallbackRates[i]<0x80))
            return "invalid-ht-fallback-mode";
        if(!p.fallbackTries[i]){ended=true;if(p.fallbackRates[i])return "fallback-rate-without-tries";}
        else if(ended||p.fallbackTries[i]>15||!p.fallbackRates[i]||p.fallbackRates[i]>=0x90)return "fallback-rate-or-tries";
    }
    if(p.hardwareCCMP&&p.keyIndex>=128)return "ccmp-key-index";
    return nullptr;
}
inline bool build(Descriptor &d,const Parameters &p,const char **failure=nullptr) {
    const char *invalid=invalidParameters(p);
    if(failure)*failure=invalid;
    if(invalid)return false;
    d=Descriptor();d.data=p.bufferDMA;d.link=p.nextDescriptorDMA;
    // FrameLen includes the hardware-generated FCS; BufLen excludes it.
    d.control[0]=uint32_t(p.length+4+(p.hardwareCCMP?8:0))|(uint32_t(p.power)<<16)|0x01000000U|(p.interrupt?0x20000000U:0);
    d.control[0]|=p.rtsProtect?0x00400000U:p.ctsProtect?0x80000000U:0;
    d.control[1]=(p.length+p.headerPadding)|(p.noACK?kNoACK:0);
    d.control[2]=(uint32_t(p.tries)<<16)|(p.durationUpdate?0x8000U:0);
    d.control[3]=p.rate;
    d.control[7]=(uint32_t(p.stbcSeries)<<28)|(uint32_t(p.chains)<<2)|(uint32_t(p.protectionRate)<<20);
    for(unsigned j=0;j<4;++j){
        if(j&&!p.fallbackTries[j-1])continue;
        d.control[4+j/2]|=(uint32_t(p.durations[j])|(p.protectedSeries[j]?0x8000U:0))<<(16U*(j%2));
    }
    for(unsigned i=0;i<3;++i)if(p.fallbackTries[i]){
        d.control[2]|=uint32_t(p.fallbackTries[i])<<(20U+4U*i);
        d.control[3]|=uint32_t(p.fallbackRates[i])<<(8U+8U*i);
        d.control[7]|=uint32_t(p.chains)<<(7U+5U*i);
        d.control[9+i]=uint32_t(p.power)<<24;
    }
    for(unsigned j=0;j<4;++j){
        if(j&&!p.fallbackTries[j-1])continue;
        if(p.shortGI||(p.sgiSeries&(1U<<j)))d.control[7]|=2U<<(5U*j);
        if(p.wide||(p.wideSeries&(1U<<j)))d.control[7]|=1U<<(5U*j);
    }
    if(p.aggregate){
        d.control[1]|=0x40000000U|(p.aggregateLast?0:0x20000000U);
        d.control[6]=p.aggregateLast?0:uint32_t(p.delimiters)<<18;
        if(p.aggregateFirst)d.control[6]|=p.aggregateLength;
        else{d.control[2]=d.control[3]=d.control[4]=d.control[5]=d.control[7]=0;
            d.control[9]=d.control[10]=d.control[11]=0;}
    }
    if(p.hardwareCCMP){d.control[0]|=0x40000000U;d.control[1]|=uint32_t(p.keyIndex)<<13;d.control[6]|=0x08000000U;}
    return true;
}
constexpr unsigned kMaximumBatch=32;
inline bool validateSlots(const uint32_t *descriptors,const uint32_t *buffers,unsigned count){
    if(!descriptors||!buffers||!count||count>kMaximumBatch)return false;
    for(unsigned i=0;i<count*2;++i){
        const uint64_t begin=(i&1U)?buffers[i/2]:descriptors[i/2];
        const uint64_t end=begin+((i&1U)?2048U:sizeof(Descriptor));
        if(!begin||(begin&3U)||end>(1ULL<<32))return false;
        for(unsigned j=0;j<i;++j){
            const uint64_t other=(j&1U)?buffers[j/2]:descriptors[j/2];
            const uint64_t otherEnd=other+((j&1U)?2048U:sizeof(Descriptor));
            if(begin<otherEnd&&other<end)return false;
        }
    }
    return true;
}
struct Completion {bool done=false,acked=false,corrupt=false,baPresent=false;
    uint8_t retries=0,rateIndex=0,tid=0;uint16_t sequence=0;uint64_t bitmap=0;uint32_t errors=0;};
inline Completion complete(const Descriptor &d) {
    Completion c;
    for(unsigned index=0;index<2;++index){const uint32_t raw=d.status[index?1:9];
        if(raw==0xffffffffU||raw==0xdeadbeefU||raw==0xbaadf00dU||raw==0xfeeefeeeU){c.corrupt=true;return c;}}
    c.done=(d.status[9]&1U)!=0;
    if (!c.done) return c;
    c.acked=(d.status[1]&1U)!=0;c.retries=uint8_t((d.status[1]>>8)&15U);
    c.rateIndex=uint8_t((d.status[9]>>21)&3U);
    c.errors=d.status[1]&0x000f000eU;
    c.baPresent=(d.status[0]&0x40000000U)!=0;c.sequence=uint16_t((d.status[9]>>1)&4095U);
    c.tid=uint8_t(d.status[9]>>28);c.bitmap=uint64_t(d.status[3])|(uint64_t(d.status[4])<<32);
    return c;
}
using Bus=AR9002RXEngine::Bus;
// AR9287 (two streams), Linux mac.h/hw.c: 64-byte units, 512-byte
// initial threshold, maximum (4096 / 64) - 1. Not the AR9285/9271 limit.
constexpr uint32_t kTXCFG=0x0030,kFIFOTriggerMask=0x3f0,kTXDMAMask=7;
constexpr uint8_t kFIFOInitial=8,kFIFOMaximum=63;
struct FIFOState {
    uint8_t level=kFIFOInitial,pending=0;bool programmed=false;
    uint32_t lastConfig=0,lastStatus=0;
    uint64_t underrunCompletions=0,fifoUnderruns=0,dataUnderruns=0,delimiterUnderruns=0;
    uint64_t programs=0,adjustments=0,atLimit=0,failures=0;
};
inline void observeUnderrun(FIFOState &s,const Completion &c) {
    if(!c.done||c.corrupt)return;
    // Linux only handles FIFO underrun when FrmXmitOK is clear; the data
    // and delimiter flags are handled independently of FrmXmitOK.
    const bool fifo=!c.acked&&(c.errors&4U),data=(c.errors&0x20000U),delim=(c.errors&0x10000U);
    const unsigned increments=unsigned(fifo)+unsigned(data)+unsigned(delim);
    if(!increments)return;
    ++s.underrunCompletions;s.fifoUnderruns+=fifo;s.dataUnderruns+=data;s.delimiterUnderruns+=delim;
    s.lastStatus=c.errors;
    for(unsigned i=0;i<increments;++i){
        if(unsigned(s.level)+s.pending<kFIFOMaximum)++s.pending;else ++s.atLimit;
    }
}
// Linux ath9k_hw_abort_tx_dma(): release a frame stuck in channel/backoff
// arbitration. These bits do not constitute proof that DMA is idle.
inline uint32_t abortMask(uint32_t r) {
    return r==0x8120?0x01040000U:r==0x8048?0x00400000U:r==0x10f0?0x10000000U:0;
}
inline bool writable(uint32_t r) {
    for(unsigned q=1;q<4;++q){const uint32_t arrays[]={0x0800,0x09c0,0x1000,0x1040,0x1080,0x10c0,0x1100};
        for(auto base:arrays)if(r==base+4*q)return true;}
    const uint32_t registers[]={kTXCFG,0x0800,0x0840,0x0880,0x09c0,0x1000,0x1040,0x1080,
        0x10c0,0x1100,0x1070,0x00a4,0x00a8,0x0084,0x0088,0x8000,0x8004,0x8008,0x800c,0x80e0,0x80e4};
    for (auto x:registers) if (x==r) return true;
    return abortMask(r)!=0;
}
inline bool write(const Bus &b,uint32_t r,uint32_t v) {return b.write32&&b.write32(b.ctx,r,v);}
inline bool pending(const Bus &b,uint32_t &packed,uint16_t queues=1){
    packed=0;if(!queues||(queues&~0x3ffU))return false;
    for(unsigned q=0;q<10;++q)if(queues&(1U<<q)){uint32_t value=0;
        if(!AR9002RXEngine::read(b,0x0a00+4*q,value))return false;
        packed|=(value&3U)<<(q*2);}
    return true;
}
inline bool idle(const Bus &b,uint16_t queues=1) {
    uint32_t enabled=0,pending=0;
    return AR9002RXEngine::read(b,0x0840,enabled)&&AR9002TX::pending(b,pending,queues)&&
        !(enabled&queues)&&!pending;
}
inline bool configureFIFO(const Bus &b,FIFOState &s,uint16_t queues=1) {
    uint32_t old=0,observed=0;
    const unsigned next=unsigned(s.level)+s.pending;
    // The caller serializes all TX register access on the workloop. Unlike
    // Linux's live update, defer adaptations until the owned QCU is idle.
    // RX stays running; no descriptor or payload is modified here.
    if(s.level<kFIFOInitial||next>kFIFOMaximum||!idle(b,queues)||
        !AR9002RXEngine::read(b,kTXCFG,old)){++s.failures;s.programmed=false;return false;}
    const uint32_t value=(old&~(kFIFOTriggerMask|kTXDMAMask))|(next<<4)|5U;
    const bool ok=write(b,kTXCFG,value)&&AR9002RXEngine::read(b,kTXCFG,observed)&&observed==value;
    s.lastConfig=observed;s.programmed=ok;
    if(!ok){++s.failures;return false;}
    s.adjustments+=s.pending;s.level=uint8_t(next);s.pending=0;++s.programs;return true;
}
inline bool configure(const Bus &b,const uint8_t mac[6],const uint8_t bssid[6],uint16_t aid=0) {
    if (!mac || !bssid || aid>2007 || !idle(b)) return false;
    const auto low=[](const uint8_t *a){return uint32_t(a[0])|(uint32_t(a[1])<<8)|
        (uint32_t(a[2])<<16)|(uint32_t(a[3])<<24);};
    uint32_t station=0;
    if (!AR9002RXEngine::read(b,0x8004,station)) return false;
    // Match Linux queue reset defaults: CWmin15, CWmax1023, AIFS2,
    // station short retry32/long32, frame short7; immediate data queue.
    return write(b,0x1000,1)&&write(b,0x1040,15U|(1023U<<10)|(2U<<20))&&
        write(b,0x1080,7U|(32U<<8)|(32U<<14))&&write(b,0x09c0,0x800)&&
        write(b,0x1100,0x1102)&&write(b,0x10c0,0)&&
        write(b,0x00a4,0x00010001)&&write(b,0x00a8,0x00010001)&&
        write(b,0x8000,low(mac))&&
        write(b,0x8004,(station&~0x3007ffffU)|0x30080000U|mac[4]|(uint32_t(mac[5])<<8))&&
        write(b,0x80e0,0xffffffffU)&&write(b,0x80e4,0xffffU)&&
        write(b,0x8008,low(bssid))&&write(b,0x800c,bssid[4]|(uint32_t(bssid[5])<<8)|(uint32_t(aid)<<16));
}
inline bool submit(const Bus &b,uint32_t dma,unsigned queue=0,uint16_t queues=1) {
    return queue<4&&(queues&(1U<<queue))&&dma&&!(dma&3U)&&idle(b,queues)&&write(b,0x0880,0)&&
        write(b,0x0800+4*queue,dma)&&write(b,0x0840,1U<<queue);
}
inline bool timing(const Bus &b,unsigned clockMHz,bool shortSlot,bool ofdm,uint16_t queues=1){
    if(!clockMHz||clockMHz>250||!idle(b,queues))return false;
    // Linux bss_info_changed(): 9 us only when the BSS advertises short
    // slots; legacy CCK uses CWmin31, OFDM uses CWmin15.
    return write(b,0x1070,(shortSlot?9U:20U)*clockMHz)&&
        write(b,0x1040,(ofdm?15U:31U)|(1023U<<10)|(2U<<20));
}
inline bool edca(const Bus &b,uint16_t cwMin,uint16_t cwMax,uint8_t aifs,unsigned queue=0,uint16_t txop=0,uint16_t queues=1){
    if(queue>=4||!idle(b,queues)||cwMin>cwMax||cwMax>1023||!aifs||aifs>15)return false;
    const uint32_t micros=uint32_t(txop)*32U,limited=micros>0xfffffU?0xfffffU:micros;
    return write(b,0x1040+4*queue,uint32_t(cwMin)|(uint32_t(cwMax)<<10)|(uint32_t(aifs)<<20))&&
        write(b,0x10c0+4*queue,limited?(limited|0x100000U):0);
}
inline bool configureWMM(const Bus &b){
    if(!idle(b,15))return false;
    for(unsigned q=1;q<4;++q)
        if(!write(b,0x1000+4*q,1U<<q)||!write(b,0x1080+4*q,7U|(32U<<8)|(32U<<14))||
           !write(b,0x09c0+4*q,0x800)||!write(b,0x1100+4*q,0x1102)||!write(b,0x10c0+4*q,0))return false;
    return write(b,0x00a4,0x000f000f)&&write(b,0x00a8,0x000f000f);
}
struct StopReport {
    bool quietAttempted=false,quietSucceeded=false,quietRestored=false,queueSnapshotValid=false,pendingTimedOut=false;
    uint32_t normalPolls=0,abortPolls=0,lastEnabled=0,lastPending=0,failedOffset=0;
    const char *failure="none";
    uint16_t queues=1;
};
inline bool resettablePending(const StopReport &s) {
    // Exact 0.0.51 signature, after a clean but unsuccessful quiet abort.
    // Access/readback/restore faults and enabled DMA queues are excluded.
    return s.quietAttempted&&s.quietRestored&&s.queueSnapshotValid&&
        s.failedOffset==0x0a00&&s.pendingTimedOut&&
        !(s.lastEnabled&0x3ffU)&&s.lastPending==1;
}
inline void stopFailure(StopReport &s,uint32_t r,const char *op) {
    if(s.failedOffset)return;
    s.failedOffset=r;s.failure=op;
}
inline bool stopRead(const Bus &b,StopReport &s,uint32_t r,uint32_t &v) {
    if(AR9002RXEngine::read(b,r,v))return true;
    stopFailure(s,r,"read-or-poison");return false;
}
inline bool stopWrite(const Bus &b,StopReport &s,uint32_t r,uint32_t v) {
    if(write(b,r,v))return true;
    stopFailure(s,r,"write");return false;
}
inline bool stopIdle(const Bus &b,StopReport &s,bool &empty) {
    s.queueSnapshotValid=false;
    if(!stopRead(b,s,0x0840,s.lastEnabled))return false;
    s.lastPending=0;
    for(unsigned q=0;q<4;++q)if(s.queues&(1U<<q)){uint32_t value=0;
        if(!stopRead(b,s,0x0a00+4*q,value))return false;
        s.lastPending|=(value&3U)<<(2*q);}
    s.queueSnapshotValid=true;
    empty=!(s.lastEnabled&s.queues)&&!s.lastPending;return true;
}
inline bool stopExpect(const Bus &b,StopReport &s,uint32_t r,uint32_t mask,uint32_t bits) {
    uint32_t v=0;if(!stopRead(b,s,r,v))return false;
    if((v&mask)==(bits&mask))return true;
    stopFailure(s,r,"readback");return false;
}
inline bool finishStop(const Bus &b,StopReport &s) {
    bool empty=false;
    const bool ok=stopWrite(b,s,0x0880,0)&&stopExpect(b,s,0x0880,s.queues,0)&&stopIdle(b,s,empty);
    if(ok&&empty)return true;
    if(ok)stopFailure(s,0x0a00,"pending-after-stop");
    // A failed proof must leave the queue disabled, never eligible for reuse.
    (void)stopWrite(b,s,0x0880,s.queues);return false;
}
inline bool stop(const Bus &b,StopReport *report=nullptr,uint16_t queues=1) {
    StopReport local;auto &s=report?*report:local;s=StopReport();
    if(!queues||(queues&~15U))return false;
    s.queues=queues;
    if(!stopWrite(b,s,0x0880,queues))return false;
    // The normal queue stop follows ath9k_hw_stop_dma_queue (1 ms).
    for(unsigned i=0;i<10;++i){
        if(i&&b.delayUs)b.delayUs(b.ctx,100);
        bool empty=false;++s.normalPolls;
        if(!stopIdle(b,s,empty))return false;
        if(empty)return finishStop(b,s);
    }
    const uint32_t regs[]={0x8120,0x8048,0x10f0};uint32_t before[3]={};
    for(unsigned i=0;i<3;++i)if(!stopRead(b,s,regs[i],before[i]))return false;
    s.quietAttempted=true;bool configured=true;
    for(unsigned i=0;i<3;++i){
        const uint32_t mask=abortMask(regs[i]);
        if(!stopWrite(b,s,regs[i],before[i]|mask)||!stopExpect(b,s,regs[i],mask,mask)){
            configured=false;break;
        }
    }
    bool empty=false,accessible=configured;
    if(configured)for(unsigned i=0;i<1000;++i){
        if(i&&b.delayUs)b.delayUs(b.ctx,5);
        ++s.abortPolls;
        if(!stopIdle(b,s,empty)){accessible=false;break;}
        if(empty)break;
    }
    if(accessible&&!empty){s.pendingTimedOut=true;stopFailure(s,0x0a00,"pending-timeout");}
    // Restore only our three masks, in reverse order, on EVERY outcome.
    // In particular preserve RX abort/disable, ACK policy and software CCMP.
    bool restored=true;
    for(unsigned j=3;j;--j){
        const unsigned i=j-1;const uint32_t mask=abortMask(regs[i]);uint32_t current=0;
        const bool ok=stopRead(b,s,regs[i],current)&&
            stopWrite(b,s,regs[i],(current&~mask)|(before[i]&mask))&&
            stopExpect(b,s,regs[i],mask,before[i]);
        restored=ok&&restored;
    }
    s.quietRestored=restored;
    if(!accessible||!empty||!restored)return false;
    s.quietSucceeded=finishStop(b,s);return s.quietSucceeded;
}
} }
