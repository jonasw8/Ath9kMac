#pragma once
#include "CCMP.hpp"
namespace Ath9k { namespace PMF {
struct CMAC {
    AES_ctx aes;uint8_t state[16]={},block[16]={};size_t used=0;
    explicit CMAC(const uint8_t key[16]){AES_init_ctx(&aes,key);}
    void update(const uint8_t *p,size_t n){for(size_t i=0;i<n;++i){if(used==16){Crypto::cbc(aes,state,block);used=0;}block[used++]=p[i];}}
    static void twice(uint8_t k[16]){const bool high=k[0]&128U;for(unsigned i=0;i<16;++i)k[i]=uint8_t((k[i]<<1)|(i<15?k[i+1]>>7:0));if(high)k[15]^=0x87;}
    void finish(uint8_t out[16]){
        uint8_t key[16]={};AES_ECB_encrypt(&aes,key);twice(key);
        if(used!=16){twice(key);block[used++]=0x80;while(used<16)block[used++]=0;}
        for(unsigned i=0;i<16;++i)block[i]^=key[i];
        Crypto::cbc(aes,state,block);AthSecurity::copy(out,state,16);AthSecurity::wipe(key,sizeof(key));AthSecurity::wipe(this,sizeof(*this));
    }
};
struct GroupKey {bool installed=false;uint8_t bytes[16]={};uint64_t replay=0;};
struct State {
    bool negotiated=false;GroupKey keys[2];uint64_t micErrors=0,replays=0,unprotected=0,accepted=0;
    void clear(){AthSecurity::wipe(keys,sizeof(keys));negotiated=false;}
    bool install(unsigned index,const uint8_t *key,size_t n,uint64_t sequence){
        if(index<4||index>5||!key||n!=16||sequence>0xffffffffffffULL)return false;
        auto &k=keys[index-4];if(k.installed&&AthSecurity::equal(k.bytes,key,16))return true;
        AthSecurity::copy(k.bytes,key,16);k.replay=sequence;k.installed=true;return true;
    }
};
inline bool robust(const uint8_t *p,size_t n){
    if(!p||n<26||(p[0]&15U))return false;
    if(p[0]==0xc0||p[0]==0xa0)return true;
    if(p[0]!=0xd0)return false;
    if(p[1]&0x40U)return true;
    const auto category=p[24];return category!=4&&category!=7&&category!=11&&category!=15&&category!=127;
}
inline size_t managementAAD(const uint8_t *p,uint8_t out[24],uint8_t nonce[13],uint64_t pn){
    if((p[0]&15U)||(p[1]&0x87U)||(Station::le16(p+22)&15U))return 0;
    out[0]=p[0];out[1]=uint8_t((p[1]&0xc7U)|0x40U);AthSecurity::copy(out+2,p+4,18);out[20]=out[21]=0;
    nonce[0]=0x10;AthSecurity::copy(nonce+1,p+10,6);for(unsigned i=0;i<6;++i)nonce[7+i]=uint8_t(pn>>(40U-8U*i));return 22;
}
inline size_t encrypt(CCMP::State &keys,const uint8_t *p,size_t n,uint8_t *out,size_t capacity){
    if(!robust(p,n)||!out||(p[1]&0x40U)||(p[4]&1U)||!keys.pairwise.installed||n>2032||capacity<n+16||keys.txPN>=0xffffffffffffULL)return 0;
    uint8_t aad[24]={},nonce[13]={};const auto pn=keys.txPN+1;
    if(!managementAAD(p,aad,nonce,pn))return 0;
    AthSecurity::copy(out,p,24);out[1]|=0x40;auto *iv=out+24;iv[0]=uint8_t(pn);iv[1]=uint8_t(pn>>8);iv[2]=0;iv[3]=0x20;
    for(unsigned i=0;i<4;++i)iv[4+i]=uint8_t(pn>>(16+8*i));
    if(!Crypto::ccm(true,keys.pairwise.bytes,nonce,aad,22,p+24,n-24,out+32,out+n+8))return 0;
    keys.txPN=pn;return n+16;
}
inline size_t decrypt(CCMP::State &keys,const uint8_t *p,size_t n,uint8_t *out,size_t capacity){
    if(!p||!out||n<42||n>4092||capacity<n-16||!(p[1]&0x40U)||(p[4]&1U)||!keys.pairwise.installed)return 0;
    const auto *iv=p+24;if(iv[2]||iv[3]!=0x20)return 0;
    uint64_t pn=uint64_t(iv[0])|(uint64_t(iv[1])<<8);for(unsigned i=0;i<4;++i)pn|=uint64_t(iv[i+4])<<(16+8*i);
    if(!pn||pn<=keys.pairwise.replay[17]){++keys.replayErrors;return 0;}
    uint8_t aad[24]={},nonce[13]={},tag[8];if(!managementAAD(p,aad,nonce,pn))return 0;
    AthSecurity::copy(tag,p+n-8,8);
    if(!Crypto::ccm(false,keys.pairwise.bytes,nonce,aad,22,p+32,n-40,out+24,tag)){++keys.micErrors;return 0;}
    AthSecurity::copy(out,p,24);out[1]&=~0x40U;if(!robust(out,n-16))return 0;
    keys.pairwise.replay[17]=pn;return n-16;
}
inline size_t decryptHardware(CCMP::State &keys,const uint8_t *p,size_t n,uint8_t *out,size_t capacity,
                              uint8_t index,uint64_t epoch,uint64_t currentEpoch){
    if(!p||!out||index!=4||!epoch||epoch!=currentEpoch||n<42||n>4092||capacity<n-16||
       !(p[1]&0x40U)||(p[4]&1U)||!keys.pairwise.installed)return 0;
    const auto *iv=p+24;if(iv[2]||iv[3]!=0x20)return 0;
    uint64_t pn=uint64_t(iv[0])|(uint64_t(iv[1])<<8);for(unsigned i=0;i<4;++i)pn|=uint64_t(iv[i+4])<<(16+8*i);
    if(!pn||pn<=keys.pairwise.replay[17]){++keys.replayErrors;return 0;}
    uint8_t aad[24]={},nonce[13]={};if(!managementAAD(p,aad,nonce,pn))return 0;
    AthSecurity::copy(out,p,24);AthSecurity::copy(out+24,p+32,n-40);out[1]&=~0x40U;
    if(!robust(out,n-16))return 0;
    keys.pairwise.replay[17]=pn;return n-16;
}
inline size_t verifyGroup(State &s,const uint8_t *p,size_t n,uint8_t *out,size_t capacity){
    if(!robust(p,n)||!out||n<44||n>4092||capacity<n-18||!(p[4]&1U))return 0;
    const auto *mmie=p+n-18;const unsigned index=Station::le16(mmie+2);
    if(mmie[0]!=76||mmie[1]!=16||index<4||index>5)return 0;
    auto &key=s.keys[index-4];if(!key.installed)return 0;
    uint64_t pn=0;for(unsigned i=0;i<6;++i)pn|=uint64_t(mmie[4+i])<<(8*i);
    if(!pn||pn<=key.replay){++s.replays;return 0;}
    uint8_t aad[20],mic[16],zero[8]={};aad[0]=p[0];aad[1]=p[1]&0xc7U;AthSecurity::copy(aad+2,p+4,18);
    CMAC cmac(key.bytes);cmac.update(aad,sizeof(aad));cmac.update(p+24,n-32);cmac.update(zero,8);cmac.finish(mic);
    const bool valid=AthSecurity::equal(mic,p+n-8,8);AthSecurity::wipe(mic,sizeof(mic));
    if(!valid){++s.micErrors;return 0;}
    key.replay=pn;++s.accepted;AthSecurity::copy(out,p,n-18);out[1]&=~0x40U;return n-18;
}
} }
