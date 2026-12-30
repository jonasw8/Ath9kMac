/* SPDX-License-Identifier: GPL-2.0-only
 * Handle-scoped coexistence, following the ath9k MCI agent protocol. */
#pragma once
#include "ath9k/ar9003_mci.h"
// Share the Linux GPIO thresholds, with elapsed-time gates on the macOS
// work loop. A delayed timer never invents samples for the missed periods.
struct AthWireActivity {
    uint64_t window,period;
    unsigned samples,hits;
    bool started,priority,scanning,released;
};
static inline bool ath_wire_due(const struct AthWireActivity *s,uint64_t now)
{
    return !s->started||now<s->period||now-s->period>=ATH_BTCOEX_DEF_BT_PERIOD;
}
static inline void ath_wire_sample(struct AthWireActivity *s,uint64_t now,bool high)
{
    if(!s->started||now<s->period||now-s->period>=ATH_BT_PRIORITY_TIME_THRESHOLD){
        s->samples=s->hits=0;s->priority=s->scanning=false;s->window=now;
    }
    s->period=now;s->started=true;s->released=false;
    ++s->samples;
    if(high)++s->hits;
    if(now-s->window>=ATH_BT_PRIORITY_TIME_THRESHOLD){
        s->scanning=s->hits>=ATH_BT_CNT_SCAN_THRESHOLD;
        s->priority=s->hits>=ATH_BT_CNT_THRESHOLD;
        s->samples=s->hits=0;s->window=now;
    }
}
static inline bool ath_wire_release(const struct AthWireActivity *s,uint64_t now)
{
    const unsigned share=s->scanning?ATH_BTCOEX_BTSCAN_DUTY_CYCLE:ATH_BTCOEX_DEF_DUTY_CYCLE;
    return !s->released&&!ath_wire_due(s,now)&&now-s->period>=ATH_BTCOEX_DEF_BT_PERIOD*(100-share)/100;
}
// The sampling edge and the release edge both have to wake an idle
// worker. Return a relative delay without altering the sampling window.
static inline unsigned ath_wire_delay(const struct AthWireActivity *s,uint64_t now)
{
    if(ath_wire_due(s,now)||ath_wire_release(s,now))return 1;
    const unsigned share=s->scanning?ATH_BTCOEX_BTSCAN_DUTY_CYCLE:ATH_BTCOEX_DEF_DUTY_CYCLE;
    const unsigned edge=s->released?ATH_BTCOEX_DEF_BT_PERIOD:ATH_BTCOEX_DEF_BT_PERIOD*(100-share)/100;
    return edge-(unsigned)(now-s->period);
}
struct AthMCIActivity {
    uint8_t profile[8],critical[8];
    uint64_t expiry[8];
    bool priority;
};
static inline bool ath_mci_event(struct AthMCIActivity *a,const uint8_t *msg,uint64_t now)
{
    const unsigned id=msg[MCI_GPM_COEX_B_PROFILE_LINKID];
    const unsigned type=msg[MCI_GPM_COEX_B_PROFILE_TYPE];
    const unsigned state=msg[MCI_GPM_COEX_B_PROFILE_STATE];
    if(id>=8||state>1)return false;
    if(MCI_GPM_OPCODE(msg)==MCI_GPM_COEX_BT_PROFILE_INFO){
        if(!type||type>=MCI_GPM_COEX_PROFILE_MAX)return false;
        if(!state&&a->profile[id]!=type)return false;
        a->profile[id]=state?type:0;
        a->critical[id]=0;
    }else if(MCI_GPM_OPCODE(msg)==MCI_GPM_COEX_BT_STATUS_UPDATE){
        if(type||a->profile[id])return false;
        a->critical[id]=(uint8_t)state;
    }else return false;
    a->expiry[id]=now+(a->profile[id]?30000U:3000U);
    return true;
}
static inline unsigned ath_mci_realtime(const struct AthMCIActivity *a,uint64_t now)
{
    unsigned mask=0;
    for(unsigned i=0;i<8;++i)if(now<a->expiry[i]&&
        (a->critical[i]||a->profile[i]==MCI_GPM_COEX_PROFILE_VOICE||
         a->profile[i]==MCI_GPM_COEX_PROFILE_A2DPVO))mask|=1U<<i;
    return mask;
}
static inline unsigned ath_mci_priority(struct AthMCIActivity *a,uint64_t now,unsigned *mask)
{
    unsigned audio=0;
    *mask=0;
    for(unsigned i=0;i<8;++i){
        if(now>=a->expiry[i])a->profile[i]=a->critical[i]=0;
        const unsigned p=a->profile[i];
        if(p||a->critical[i])*mask|=1U<<i;
        if(a->critical[i]||p==MCI_GPM_COEX_PROFILE_A2DP||p==MCI_GPM_COEX_PROFILE_VOICE||
           p==MCI_GPM_COEX_PROFILE_A2DPVO)audio|=1U<<i;
    }
    return audio;
}
