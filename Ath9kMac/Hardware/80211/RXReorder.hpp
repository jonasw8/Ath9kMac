#pragma once
#include <stdint.h>
#include <stddef.h>
#include "HT20.hpp"
namespace Ath9k { namespace RXReorder {
struct CryptoTag {uint64_t epoch=0;uint8_t index=0;bool decrypted=false;uint32_t phyRateKbps=0;};
using TaggedDeliver=void(*)(void *,const uint8_t *,size_t,const CryptoTag &);
using Deliver=void(*)(void *,const uint8_t *,size_t);
constexpr unsigned kTIDs=16,kWindow=HT20::kWindow,kFrame=4092;
inline unsigned distance(uint16_t a,uint16_t b){return (a-b)&4095U;}
struct Slot {uint16_t sequence=0,length=0;uint64_t arrived=0;CryptoTag crypto;uint8_t bytes[kFrame]={};};
template <unsigned Slots>
struct InlineStorage {
    Slot slots[Slots];
    bool prepare(){return true;}
};
template <unsigned Slots,typename Storage=InlineStorage<Slots>>
struct WindowedState {
    static_assert(Slots>0&&Slots<=kWindow&&4096U%Slots==0,"Block Ack window must fit the sequence space");
    struct TID {bool active=false;uint16_t head=0;uint8_t window=Slots;Storage storage;};
    TaggedDeliver taggedDeliver=nullptr;
    void emit(void *ctx,const uint8_t *p,size_t n,Deliver deliver,const CryptoTag &tag){if(taggedDeliver)taggedDeliver(ctx,p,n,tag);else if(deliver)deliver(ctx,p,n);}
    TID tids[kTIDs];uint64_t buffered=0,released=0,duplicates=0,old=0,timeouts=0,gaps=0,discarded=0;
    void dropPending(){for(auto &t:tids)if(t.active)clearSlots(t);}
    void clearSlots(TID &t){
        if(auto *slots=t.storage.slots)for(unsigned i=0;i<Slots;++i)
            if(slots[i].length){slots[i].length=0;++discarded;}
    }
    void reset(){dropPending();for(auto &t:tids)t.active=false;}
    bool start(unsigned tid,uint16_t sequence,unsigned window){
        if(tid>=kTIDs||!window||window>Slots||sequence>4095)return false;
        auto &t=tids[tid];if(!t.storage.prepare())return false;clearSlots(t);
        t.active=true;t.head=sequence;t.window=uint8_t(window);return true;
    }
    void stop(unsigned tid){if(tid>=kTIDs)return;auto &t=tids[tid];t.active=false;
        clearSlots(t);}
    void one(TID &t,void *ctx,Deliver deliver){
        auto &s=t.storage.slots[t.head%Slots];
        if(s.length&&s.sequence==t.head){const auto length=s.length;s.length=0;
            t.head=uint16_t((t.head+1)&4095U);++released;emit(ctx,s.bytes,length,deliver,s.crypto);
        }else{t.head=uint16_t((t.head+1)&4095U);++gaps;}
    }
    void advance(TID &t,uint16_t target,void *ctx,Deliver deliver){
        const auto steps=distance(target,t.head);if(steps>=2048)return;
        for(unsigned i=0;i<steps&&i<Slots&&t.active;++i)one(t,ctx,deliver);
        if(steps>Slots){gaps+=steps-Slots;t.head=target;}
    }
    void drain(TID &t,void *ctx,Deliver deliver){
        for(unsigned i=0;i<Slots&&t.active;++i){const auto &s=t.storage.slots[t.head%Slots];
            if(!s.length||s.sequence!=t.head)break;
            one(t,ctx,deliver);}
    }
    bool accept(unsigned tid,const uint8_t *p,size_t n,uint64_t now,void *ctx,Deliver deliver,const CryptoTag &tag=CryptoTag()){
        if(tid>=kTIDs||!p||n<26||n>kFrame||(p[22]&15U)||(p[1]&4U))return false;
        auto &t=tids[tid];if(!t.active)return false;
        const uint16_t sequence=HT20::le16(p+22)>>4;
        auto delta=distance(sequence,t.head);if(delta>=2048){++old;return true;}
        if(delta>=t.window){advance(t,uint16_t((sequence-t.window+1)&4095U),ctx,deliver);if(!t.active)return true;delta=distance(sequence,t.head);}
        if(!delta){t.head=uint16_t((t.head+1)&4095U);++released;emit(ctx,p,n,deliver,tag);drain(t,ctx,deliver);return true;}
        auto &s=t.storage.slots[sequence%Slots];if(s.length){++duplicates;return true;}
        for(size_t i=0;i<n;++i)s.bytes[i]=p[i];
        s.length=uint16_t(n);s.sequence=sequence;s.arrived=now;s.crypto=tag;++buffered;
        return true;
    }
    bool bar(unsigned tid,uint16_t sequence,void *ctx,Deliver deliver){
        if(tid>=kTIDs||!tids[tid].active||sequence>4095)return false;
        auto &t=tids[tid];advance(t,sequence,ctx,deliver);drain(t,ctx,deliver);return true;
    }
    void expireTID(unsigned tid,uint64_t now,void *ctx,Deliver deliver){
        if(tid>=kTIDs||!tids[tid].active)return;
        auto &t=tids[tid];
        // Age the first ready MPDU after each hole, not the oldest packet
        // anywhere in the window. Limit each pass to one window, including wrap.
        for(unsigned remaining=t.window;t.active&&remaining;){
            unsigned skipped=0;
            for(;skipped<remaining;++skipped){
                const auto seq=uint16_t((t.head+skipped)&4095U);
                const auto &slot=t.storage.slots[seq%Slots];
                if(slot.length&&slot.sequence==seq)break;
            }
            if(skipped==remaining)return;
            const auto next=uint16_t((t.head+skipped)&4095U);
            if(skipped){
                const auto arrived=t.storage.slots[next%Slots].arrived;
                if(now<arrived||now-arrived<100)return;
                ++timeouts;advance(t,next,ctx,deliver);
                if(!t.active)return;
            }
            remaining-=skipped+1;
            one(t,ctx,deliver);
        }
    }
    void expire(uint64_t now,void *ctx,Deliver deliver){
        for(unsigned tid=0;tid<kTIDs;++tid)expireTID(tid,now,ctx,deliver);
    }
};
using State=WindowedState<kWindow>;
} }
