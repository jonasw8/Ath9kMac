#pragma once
#include "HT20.hpp"
namespace Ath9k { namespace BlockAck {
constexpr uint8_t kCategory=3;
// Per-TID A-MPDU sizing is scoped to one TX agreement. Two consecutive
// loss-heavy first transmissions trigger a reduction. Repeated MPDUs do
// not get a second vote. Use full-size batches again after idle.
struct BatchControl {
    uint64_t last=0,reducedAt=0,lastTraffic=0;
    uint8_t cap=32,bad=0,good=0,retryPressure=0;
    // Only affect retransmissions. A single failed large batch can be
    // transient. Decay the penalty on useful feedback in this agreement.
    void retryFeedback(bool lost){
        if(lost){retryPressure=uint8_t(retryPressure>=4?6:retryPressure+2);}
        else if(retryPressure)--retryPressure;
    }
    void delivery(unsigned sent,unsigned acked){
        if(!sent||acked>sent)return;
        // A sparse bitmap is not evidence of recovery. Count one vote per PPDU.
        if(!acked||(sent>=4&&acked*4<=sent))retryFeedback(true);
        else if(acked*4>=sent*3)retryFeedback(false);
    }
    unsigned retryLimit(unsigned normal,unsigned round)const{
        if(!round||retryPressure<3)return normal;
        const unsigned maximum=round==1?8U:4U;
        return normal<maximum?normal:maximum;
    }
    unsigned limit(unsigned window)const{
        return window/2U<cap?window/2U:cap;
    }
    void refresh(uint64_t now){
        // Traffic without usable feedback is not idle.
        if(now<lastTraffic||now-lastTraffic>2000)*this=BatchControl();
        lastTraffic=now;
    }
    void observe(unsigned window,unsigned sent,unsigned acked,uint64_t now){
        refresh(now);
        if(sent<4||sent>32||acked>sent)return;
        if(now-last>500)bad=good=0;
        last=now;
        const auto current=limit(window);
        if(acked*4U<=sent*3U){
            good=0;
            if(current>8&&++bad>=2){
                cap=uint8_t(current/2U<8?8:current/2U);
                reducedAt=now;bad=0;
            }
        }else{
            bad=0;
            if(acked*10U<sent*9U||sent*2U<current){good=0;return;}
            // Require sustained clean delivery before expanding. Avoid a
            // rapid shrink/grow oscillation under short bursts of loss.
            if(good<4)++good;
            if(cap<window/2U&&good>=4&&now-reducedAt>=250){
                reducedAt=now;
                cap=uint8_t(cap>=16?32:cap*2U);
                good=0;
            }
        }
    }
};
struct TX {
    bool active=false,pending=false,disabled=false;uint8_t token=0,attempts=0,window=HT20::kWindow,backoff=0;
    BatchControl batch;
    bool amsdu=false;
    uint16_t sequence=0,timeoutTU=0;uint64_t deadline=0,lastActivity=0,retryAfter=0;
};
struct RX {bool active=false;uint8_t token=0,window=HT20::kWindow;uint16_t sequence=0,timeoutTU=0;uint64_t lastActivity=0;};
struct State {
    // Validate the entire variable section before changing either BA session.
    static bool validADDBA(const uint8_t *body,size_t n){
        if(!body || n<9)return false;
        bool extension=false;
        size_t offset=9;
        while(offset<n){
            if(n-offset<2)return false;
            const unsigned id=body[offset],length=body[offset+1];
            offset+=2;
            if(length>n-offset)return false;
            if(id==159){
                if(extension||length!=1)return false;
                extension=true;
                // HT does not negotiate the EHT high bits of buffer size.
            }
            offset+=length;
        }
        return true;
    }

    TX tx,otherTX[15];RX rx[16];uint8_t nextToken=0;
    uint64_t requests=0,responses=0,declined=0,delba=0,expiredTX=0,expiredRX=0;
    uint64_t lateResponses=0,requestTimeouts=0,renegotiations=0;
    static void cooldown(TX &t,uint64_t now){
        const uint8_t level=t.backoff;
        t=TX();
        t.disabled=true;
        t.retryAfter=now+(1000ULL<<level);
        t.backoff=level<5?uint8_t(level+1):5;
    }
    TX &transmit(unsigned tid){return tid?otherTX[tid-1]:tx;}
    const TX &transmit(unsigned tid)const{return tid?otherTX[tid-1]:tx;}
    void reset(){tx=TX();for(auto &t:otherTX)t=TX();for(auto &r:rx)r=RX();}
    bool waiting(uint64_t now,unsigned tid=0){
        if(tid>=16)return false;
        auto &t=transmit(tid);
        if(t.pending&&now>=t.deadline){
            ++requestTimeouts;t.pending=false;t.token=0;t.deadline=0;
            if(t.attempts>=3){cooldown(t,now);++declined;}
        }
        if(t.disabled&&t.retryAfter&&now>=t.retryAfter){
            t.disabled=false;t.retryAfter=0;++renegotiations;
        }
        return t.pending;
    }
    size_t request(uint8_t *out,uint16_t sequence,uint64_t now,unsigned tid=0,bool amsdu=false){
        if(!out||tid>=16||sequence>4095)return 0;
        auto &t=transmit(tid);if(waiting(now,tid)||t.active||t.disabled||now<t.retryAfter)return 0;
        t.pending=true;t.amsdu=amsdu;t.sequence=sequence;t.token=++nextToken;if(!t.token)t.token=++nextToken;
        ++t.attempts;++requests;t.deadline=now+200;
        out[0]=3;out[1]=0;out[2]=t.token;HT20::put16(out+3,uint16_t(2U|unsigned(amsdu)|(tid<<2)|(HT20::kWindow<<6)));
        HT20::put16(out+5,0);HT20::put16(out+7,uint16_t(sequence<<4));return 9;
    }
    bool response(const uint8_t *p,size_t n,uint64_t now=0){
        if(!validADDBA(p,n)||p[0]!=3||p[1]!=1)return false;
        const auto parameters=HT20::le16(p+5);const unsigned window=parameters>>6,tid=(parameters>>2)&15U;
        auto &t=transmit(tid);if(!t.pending||p[2]!=t.token)return false;
        if(now>=t.deadline){++lateResponses;(void)waiting(now,tid);return false;}
        t.pending=false;t.deadline=0;++responses;
        const auto status=HT20::le16(p+3);
        if(status){
            ++declined;
            if(status==38){t=TX();t.disabled=true;} // invalid parameters
            else cooldown(t,now);
            return true;
        }
        if(!(parameters&2U)||!window||window>64){t=TX();t.disabled=true;++declined;return true;}
        t.batch=BatchControl();t.attempts=t.backoff=0;t.retryAfter=0;
        t.amsdu=t.amsdu&&(parameters&1U);
        t.window=uint8_t(window>HT20::kWindow?HT20::kWindow:window);t.timeoutTU=HT20::le16(p+7);t.lastActivity=now;t.active=true;return true;
    }
    // Decode a peer-originated immediate ADDBA. Return a response body,
    // with status DECLINED when delayed BA or a bad sequence
    // is requested. A-MSDU-in-A-MPDU is not negotiated in the response. No replay window is reset for an identical retry.
    size_t receiveRequest(const uint8_t *p,size_t n,uint8_t *out,bool &changed,unsigned &tid,uint64_t now=0,
                          unsigned maxWindow=HT20::kWindow){
        changed=false;tid=16;if(!out||!validADDBA(p,n)||p[0]!=3||p[1]!=0||!maxWindow||maxWindow>HT20::kWindow)return 0;
        const auto parameters=HT20::le16(p+3);tid=(parameters>>2)&15U;
        unsigned window=parameters>>6;if(!window)window=64;
        const auto timeout=HT20::le16(p+5);
        const auto sequenceControl=HT20::le16(p+7);const uint16_t sequence=sequenceControl>>4;
        const bool allowed=(parameters&2U)&&!(sequenceControl&15U);
        if(window>maxWindow)window=maxWindow;
        out[0]=3;out[1]=1;out[2]=p[2];HT20::put16(out+3,allowed?0:37);
        HT20::put16(out+5,uint16_t(2U|(tid<<2)|(window<<6)));HT20::put16(out+7,timeout);
        if(allowed){auto &r=rx[tid];changed=!r.active||r.token!=p[2]||r.sequence!=sequence||r.window!=window||r.timeoutTU!=timeout;
            if(changed){r.active=true;r.token=p[2];r.sequence=sequence;r.window=uint8_t(window);r.timeoutTU=timeout;r.lastActivity=now;}}
        else ++declined;
        return 9;
    }
    static bool inactive(uint64_t now,uint64_t last,uint16_t tu){
        return tu&&now>=last&&now-last>=(uint64_t(tu)*1024U+999U)/1000U;
    }
    uint8_t expire(uint64_t now,unsigned tid){
        if(tid>=16)return 0;
        uint8_t result=0;auto &t=transmit(tid);auto &r=rx[tid];
        if(t.active&&inactive(now,t.lastActivity,t.timeoutTU)){t=TX();t.retryAfter=now+1000;++expiredTX;result|=1;}
        if(r.active&&inactive(now,r.lastActivity,r.timeoutTU)){r=RX();++expiredRX;result|=2;}
        return result;
    }
    static void deletion(uint8_t out[6],unsigned tid,bool originator){
        out[0]=3;out[1]=2;HT20::put16(out+2,uint16_t((tid<<12)|(originator?0x800U:0U)));HT20::put16(out+4,39);
    }
    bool receiveDelete(const uint8_t *p,size_t n,unsigned &tid,bool &peerOriginator,uint64_t now=0){
        if(!p||n!=6||p[0]!=3||p[1]!=2)return false;
        const auto parameters=HT20::le16(p+2);tid=parameters>>12;peerOriginator=(parameters&0x800U)!=0;
        if(parameters&0x7ffU)return false;
        if(peerOriginator)rx[tid]=RX();else cooldown(transmit(tid),now);
        ++delba;return true;
    }
};
} }
