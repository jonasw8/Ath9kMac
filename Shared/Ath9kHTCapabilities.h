/* Shared station RX contract. SPDX-License-Identifier: BSD-3-Clause */
#pragma once
#include <stddef.h>
#include <stdint.h>
#define ATH9K_HT_AMPDU_PARAMETERS 0x1dU
#define ATH9K_HT_EDMA_PARAMETERS  0x1bU

/* Additive bits in Ath9kAdvancedReply.capabilities. The fixed-size channel
 * plan continues to describe permitted bands and widths separately. */
enum Ath9kHTProfileFlags {
    Ath9kHTProfilePresent=1U<<15, Ath9kHTSecondRXStream=1U<<16,
    Ath9kHTShortGI=1U<<17, Ath9kHTEDMAReceive=1U<<18, Ath9kHTThirdRXStream=1U<<19,
    Ath9kHTTXShift=21, Ath9kHTShortGI40=1U<<23,
    Ath9kHTRXLDPC=1U<<24, Ath9kHTRXSTBC=1U<<25
};
typedef struct Ath9kHTProfile {
    uint8_t streams, shortGI, ampdu, txStreams, shortGI40, rxLDPC, rxSTBC;
} Ath9kHTProfile;
static inline Ath9kHTProfile Ath9kHTBoardProfile(unsigned rxMask,int shortGI,int enhanced){
    Ath9kHTProfile result;
    result.streams=enhanced&&(rxMask&7U)==7U?3:(rxMask&(rxMask-1U))?2:1;
    result.shortGI=shortGI!=0;
    result.ampdu=enhanced?ATH9K_HT_EDMA_PARAMETERS:ATH9K_HT_AMPDU_PARAMETERS;
    result.txStreams=result.streams;
    result.shortGI40=result.shortGI;
    result.rxLDPC=result.rxSTBC=0;
    return result;
}
static inline Ath9kHTProfile Ath9kHTRadioProfile(unsigned rx,unsigned tx,int sgi20,int enhanced,
                                              int largeRX,int ldpc,int stbc){
    Ath9kHTProfile result=Ath9kHTBoardProfile(rx,sgi20,enhanced);
    result.txStreams=Ath9kHTBoardProfile(tx,sgi20,enhanced).streams;
    result.shortGI40=1;
    result.rxLDPC=ldpc!=0;result.rxSTBC=stbc!=0;
    if(largeRX)result.ampdu=ATH9K_HT_EDMA_PARAMETERS;
    return result;
}
static inline uint32_t Ath9kHTProfileBits(Ath9kHTProfile profile){
    uint32_t flags=Ath9kHTProfilePresent;
    if(profile.streams>=2)flags|=Ath9kHTSecondRXStream;
    if(profile.streams==3)flags|=Ath9kHTThirdRXStream;
    if(profile.shortGI)flags|=Ath9kHTShortGI;
    if(profile.ampdu==ATH9K_HT_EDMA_PARAMETERS)flags|=Ath9kHTEDMAReceive;
    flags|=(uint32_t)(profile.txStreams&3U)<<Ath9kHTTXShift;
    if(profile.shortGI40)flags|=Ath9kHTShortGI40;
    if(profile.rxLDPC)flags|=Ath9kHTRXLDPC;
    if(profile.rxSTBC)flags|=Ath9kHTRXSTBC;
    return flags;
}
static inline Ath9kHTProfile Ath9kHTDecodeProfile(uint32_t flags){
    /* Earlier drivers did not identify their RX chains. */
    if(!(flags&Ath9kHTProfilePresent))return Ath9kHTBoardProfile(1,0,0);
    Ath9kHTProfile result=Ath9kHTBoardProfile((flags&Ath9kHTSecondRXStream)?((flags&Ath9kHTThirdRXStream)?7U:3U):1U,
        flags&Ath9kHTShortGI,flags&Ath9kHTEDMAReceive);
    const uint8_t tx=(flags>>Ath9kHTTXShift)&3U;
    if(tx){ /* zero indicates the original symmetric profile */
        result.txStreams=tx;
        result.shortGI40=(flags&Ath9kHTShortGI40)!=0;
        result.rxLDPC=(flags&Ath9kHTRXLDPC)!=0;
        result.rxSTBC=(flags&Ath9kHTRXSTBC)!=0;
    }
    return result;
}
static inline uint16_t Ath9kHTCapability(Ath9kHTProfile profile,int wide){
    return (uint16_t)(0x000cU|(wide?2U:0U)|(profile.shortGI?0x20U:0U)|
        ((wide&&profile.shortGI40)?0x40U:0U)|(profile.rxLDPC?1U:0U)|(profile.rxSTBC?0x100U:0U)|
        (profile.rxSTBC&&profile.txStreams>=2?0x80U:0U));
}
static inline void Ath9kHTMCS(uint8_t *mcs,Ath9kHTProfile profile){
    for(unsigned i=0;i<16;++i)mcs[i]=0;
    mcs[0]=255;mcs[1]=profile.streams>=2?255:0;mcs[2]=profile.streams==3?255:0;mcs[12]=1;
    if(profile.txStreams&&profile.txStreams!=profile.streams)
        mcs[12]=(uint8_t)(3U|((profile.txStreams-1U)<<2));
}
static inline size_t Ath9kHTElements(uint8_t *p,size_t capacity,int wide,Ath9kHTProfile profile) {
    static const uint8_t wmm[9]={221,7,0,0x50,0xf2,2,0,1,0};
    if(!p||capacity<37||!profile.streams||profile.streams>3)return 0;
    for(unsigned i=0;i<9;++i)p[i]=wmm[i];
    p[9]=45;p[10]=26;for(unsigned i=11;i<37;++i)p[i]=0;
    const uint16_t cap=Ath9kHTCapability(profile,wide);p[11]=(uint8_t)cap;p[12]=(uint8_t)(cap>>8);
    p[13]=profile.ampdu;Ath9kHTMCS(p+14,profile);
    return 37;
}
