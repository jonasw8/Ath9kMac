#pragma once
#include "Crypto.hpp"
#include "Station.hpp"
namespace Ath9k { namespace CCMP {
struct Key {
    bool installed=false;uint8_t bytes[16]={};uint64_t replay[18]={};
    bool install(const uint8_t *p,uint64_t initial=0){
        if(installed&&AthSecurity::equal(bytes,p,16))return false; // Never reset PN on reinstall.
        AthSecurity::copy(bytes,p,16);for(auto &v:replay)v=initial;installed=true;return true;
    }
    void clear(){AthSecurity::wipe(this,sizeof(*this));}
};
struct State {
    Key pairwise,group[4];uint64_t txPN=0,micErrors=0,replayErrors=0,lastVerifiedPN=0;
    uint64_t unicastMICFailures=0,groupMICFailures=0,unicastAccepted=0,groupAccepted=0,missingKeys=0;
    void clear(){pairwise.clear();for(auto &k:group)k.clear();txPN=0;}
    void installPairwise(const uint8_t key[16]){if(pairwise.install(key))txPN=0;}
    void install(const AthSecurity::WPA2Keys &keys,bool groupOnly=false){
        if(keys.groupCipher!=AthSecurity::GroupCipher::CCMP||keys.group.index>=4)return;
        if(!groupOnly)installPairwise(keys.pairwise);
        (void)group[keys.group.index].install(keys.group.bytes,keys.group.rsc);
    }
    void install(const uint8_t keys[39],bool groupOnly=false){
        if(!groupOnly)installPairwise(keys);
        (void)group[keys[32]&3U].install(keys+16,AthSecurity::le48(keys+33));
    }
};
inline size_t aad(const uint8_t *h,size_t n,uint8_t *a,uint8_t nonce[13],uint64_t pn){
    if(n<24||(h[0]&0x0fU)!=8||(h[1]&0x03U)==3)return 0;
    const bool qos=(h[0]&0x80U)!=0;
    if(qos&&(n<26||(h[1]&0x80U)))return 0; // HT control is not negotiated.
    a[0]=h[0]&0x8fU;a[1]=h[1]&0xc7U;AthSecurity::copy(a+2,h+4,18);
    a[20]=h[22]&15U;a[21]=0;
    const uint8_t tid=qos?(h[24]&15U):0;
    if(qos){a[22]=tid;a[23]=0;}
    nonce[0]=tid;AthSecurity::copy(nonce+1,h+10,6);
    for(unsigned i=0;i<6;++i)nonce[7+i]=uint8_t(pn>>(8*(5-i)));
    return qos?24:22;
}
inline size_t encrypt(State &s,const uint8_t *in,size_t n,uint8_t *out,size_t cap){
    if(!in||!out||!s.pairwise.installed||n<32||n>4092||cap<n+16||s.txPN>=0xffffffffffffULL)return 0;
    const size_t h=(in[0]&0x80U)?26:24;if(n<h+8)return 0;
    const uint64_t pn=++s.txPN;AthSecurity::copy(out,in,h);out[1]|=0x40;
    uint8_t a[24]={},nonce[13]={};const size_t al=aad(out,h,a,nonce,pn);if(!al)return 0;
    uint8_t *iv=out+h;iv[0]=uint8_t(pn);iv[1]=uint8_t(pn>>8);iv[2]=0;iv[3]=0x20;
    for(unsigned i=0;i<4;++i)iv[4+i]=uint8_t(pn>>(8*(i+2)));
    if(!Crypto::ccm(true,s.pairwise.bytes,nonce,a,al,in+h,n-h,out+h+8,out+n+8))return 0;
    return n+16;
}
// TX offload: software owns the 48-bit PN and IV; AR9287 emits ciphertext
// and the eight-byte MIC. The buffer length therefore excludes that MIC.
inline size_t hardwareFrame(State &s,const uint8_t *in,size_t n,uint8_t *out,size_t cap){
    if(!in||!out||!s.pairwise.installed||n<32||n>2038||cap<n+8||s.txPN>=0xffffffffffffULL)return 0;
    const size_t h=(in[0]&0x80U)?26:24;uint8_t a[24]={},nonce[13]={};
    const uint64_t pn=s.txPN+1;if(!aad(in,n,a,nonce,pn))return 0;
    AthSecurity::copy(out,in,h);out[1]|=0x40U;auto *iv=out+h;
    iv[0]=uint8_t(pn);iv[1]=uint8_t(pn>>8);iv[2]=0;iv[3]=0x20;
    for(unsigned i=0;i<4;++i)iv[4+i]=uint8_t(pn>>(16+8*i));
    AthSecurity::copy(out+h+8,in+h,n-h);s.txPN=pn;return n+8;
}
inline size_t decryptHardware(State &s,const uint8_t *in,size_t n,uint8_t *out,size_t cap,
                              uint8_t physicalIndex,uint64_t epoch,uint64_t currentEpoch){
    if(!in||!out||!epoch||epoch!=currentEpoch||n<48||n>4092||!(in[1]&0x40U))return 0;
    const size_t h=(in[0]&0x80U)?26:24;if(n<h+16||cap<n-16)return 0;
    uint8_t a[24]={},nonce[13]={};if(!aad(in,h,a,nonce,1))return 0;
    const auto *iv=in+h;const unsigned index=iv[3]>>6;
    const bool group=(in[4]&1U)!=0;
    if(iv[2]||(iv[3]&0x3fU)!=0x20U||(!group&&index)||physicalIndex!=(group?index:4))return 0;
    auto &key=group?s.group[index]:s.pairwise;if(!key.installed){++s.missingKeys;return 0;}
    uint64_t pn=uint64_t(iv[0])|(uint64_t(iv[1])<<8);
    for(unsigned i=0;i<4;++i)pn|=uint64_t(iv[4+i])<<(16+8*i);
    const unsigned tid=(in[0]&0x80U)?in[24]&15U:16;
    if(!pn||pn<=key.replay[tid]){++s.replayErrors;return 0;}
    // Legacy AR9287 preserves the CCMP header and MIC in the RX image.
    AthSecurity::copy(out,in,h);AthSecurity::copy(out+h,in+h+8,n-h-16);out[1]&=~0x40U;
    key.replay[tid]=pn;s.lastVerifiedPN=pn;if(group)++s.groupAccepted;else ++s.unicastAccepted;return n-16;
}
inline size_t decrypt(State &s,const uint8_t *in,size_t n,uint8_t *out,size_t cap){
    if(!in||!out||n<48||n>4092||!(in[1]&0x40U))return 0;
    const size_t h=(in[0]&0x80U)?26:24;if(n<h+16||cap<n-16)return 0;
    const uint8_t *iv=in+h;const uint8_t index=iv[3]>>6;
    if(iv[2]||(iv[3]&0x3fU)!=0x20U)return 0;
    const bool multicast=(in[4]&1U)!=0;
    if(!multicast&&index)return 0;
    Key &key=multicast?s.group[index]:s.pairwise;if(!key.installed){++s.missingKeys;return 0;}
    uint64_t pn=uint64_t(iv[0])|(uint64_t(iv[1])<<8);
    for(unsigned i=0;i<4;++i)pn|=uint64_t(iv[4+i])<<(8*(i+2));
    const unsigned tid=(in[0]&0x80U)?(in[24]&15U):16;
    if(!pn||pn<=key.replay[tid]){++s.replayErrors;return 0;}
    uint8_t a[24]={},nonce[13]={},tag[8];const size_t al=aad(in,h,a,nonce,pn);if(!al)return 0;
    AthSecurity::copy(tag,in+n-8,8);
    if(!Crypto::ccm(false,key.bytes,nonce,a,al,in+h+8,n-h-16,out+h,tag)){
        ++s.micErrors;if(multicast)++s.groupMICFailures;else ++s.unicastMICFailures;return 0;}
    if(multicast)++s.groupAccepted;else ++s.unicastAccepted;
    key.replay[tid]=pn;s.lastVerifiedPN=pn;AthSecurity::copy(out,in,h);out[1]&=~0x40U;return n-16;
}
} }
