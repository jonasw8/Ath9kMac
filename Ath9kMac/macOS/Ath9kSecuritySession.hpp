#pragma once
#include "../Hardware/80211/CCMP.hpp"
#include "../Hardware/80211/TKIPGroupRX.hpp"
#include "../Hardware/80211/PMF.hpp"
#include "../Hardware/80211/WPA2Supplicant.hpp"
#include <libkern/crypto/rand.h>
#include <IOKit/IOLib.h>
struct Ath9kKernelCrypto {
    static bool random(uint8_t *p,size_t n){return p&&n&&random_buf(p,n)==0;}
    static bool hmac(const uint8_t *k,size_t kl,const uint8_t *p,size_t n,uint8_t *o){return Ath9k::Crypto::hmac(k,kl,p,n,o);}
    static bool decrypt(const uint8_t *k,const uint8_t *p,uint8_t *o){return Ath9k::Crypto::decrypt(k,p,o);}
};
struct Ath9kSecuritySession {
    static void *operator new(size_t bytes) noexcept {return IOMalloc(bytes);}
    static void operator delete(void *p) noexcept {if(p)IOFree(p,sizeof(Ath9kSecuritySession));}
    AthSecurity::Supplicant<Ath9kKernelCrypto> supplicant;
    Ath9k::CCMP::State ccmp;Ath9k::TKIP::GroupRX tkip;Ath9k::PMF::State pmf;bool external=false;
    uint8_t pmk[32]={},receiveFrame[4096]={},transmitFrame[2048]={};
    bool begun=false,authorized=false,waitingM4ACK=false;
    bool pairRekey=false;
    uint64_t deadline=0;
    // Only the negotiated group key may use TKIP. Keep the CCMP TX PN
    // and existing replay state across a group-only rekey.
    bool installNativeKeys(bool groupOnly,bool allowTKIPGroup){
        const auto &keys=supplicant.keys;
        if(external)return false;
        if(keys.groupCipher==AthSecurity::GroupCipher::TKIP){
            if(!allowTKIPGroup||!tkip.install(keys.group))return false;
            if(!groupOnly)ccmp.installPairwise(keys.pairwise);
        }else{
            if(keys.groupCipher!=AthSecurity::GroupCipher::CCMP||keys.group.index>=4)return false;
            ccmp.install(keys,groupOnly);
        }
        return true;
    }
    void reset(){supplicant.reset();ccmp.clear();tkip.clear();pmf.clear();begun=authorized=waitingM4ACK=pairRekey=false;deadline=0;}
    // CPU-only revocation must not depend on a successful DMA stop.
    void forget(){reset();AthSecurity::wipe(pmk,sizeof(pmk));
        AthSecurity::wipe(receiveFrame,sizeof(receiveFrame));AthSecurity::wipe(transmitFrame,sizeof(transmitFrame));}
    ~Ath9kSecuritySession(){reset();AthSecurity::wipe(pmk,sizeof(pmk));AthSecurity::wipe(receiveFrame,sizeof(receiveFrame));AthSecurity::wipe(transmitFrame,sizeof(transmitFrame));}
};
