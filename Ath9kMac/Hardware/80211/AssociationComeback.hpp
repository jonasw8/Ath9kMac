#pragma once
#include <stddef.h>
#include <stdint.h>
inline bool Ath9kAssociationComebackInterval(const uint8_t *ies,size_t length,uint32_t &tu){
    constexpr uint8_t kTimeoutInterval=56,kAssociationComeback=3;
    // Match the supplicant's bound for this unauthenticated IE.
    constexpr uint32_t kMaxComebackTU=60000;
    bool found=false;
    while(length){
        if(length<2||ies[1]>length-2)return false;
        const auto bytes=size_t(ies[1])+2;
        if(ies[0]==kTimeoutInterval){
            if(found||bytes!=7||ies[2]!=kAssociationComeback)return false;
            tu=uint32_t(ies[3])|(uint32_t(ies[4])<<8)|(uint32_t(ies[5])<<16)|(uint32_t(ies[6])<<24);
            if(tu>kMaxComebackTU)return false;
            found=true;
        }
        ies+=bytes;length-=bytes;
    }
    return found;
}
