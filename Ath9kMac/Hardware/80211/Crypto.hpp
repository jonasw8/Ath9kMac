#pragma once
#include "WPA2Security.hpp"
#define CBC 0
#define CTR 0
extern "C" {
#include "TinyAES/aes.h"
}
// SHA-1/HMAC for WPA2 descriptor v2. Not used for passwords or signatures.
// PMK derivation stays in the configuration utility outside kernel context.
namespace Ath9k { namespace Crypto {
inline uint32_t rotate(uint32_t x,unsigned n){return (x<<n)|(x>>(32-n));}
struct SHA1 {
    uint32_t state[5]={0x67452301,0xefcdab89,0x98badcfe,0x10325476,0xc3d2e1f0};
    uint64_t bytes=0;uint8_t block[64]={};size_t used=0;
    void transform(){
        uint32_t w[80];for(unsigned i=0;i<16;++i)w[i]=(uint32_t(block[i*4])<<24)|
            (uint32_t(block[i*4+1])<<16)|(uint32_t(block[i*4+2])<<8)|block[i*4+3];
        for(unsigned i=16;i<80;++i)w[i]=rotate(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);
        uint32_t a=state[0],b=state[1],c=state[2],d=state[3],e=state[4];
        for(unsigned i=0;i<80;++i){uint32_t f,k;
            if(i<20){f=(b&c)|(~b&d);k=0x5a827999;}
            else if(i<40){f=b^c^d;k=0x6ed9eba1;}
            else if(i<60){f=(b&c)|(b&d)|(c&d);k=0x8f1bbcdc;}
            else{f=b^c^d;k=0xca62c1d6;}
            const uint32_t v=rotate(a,5)+f+e+k+w[i];e=d;d=c;c=rotate(b,30);b=a;a=v;
        }
        state[0]+=a;state[1]+=b;state[2]+=c;state[3]+=d;state[4]+=e;AthSecurity::wipe(w,sizeof(w));
    }
    void update(const uint8_t *p,size_t n){bytes+=n;while(n--){block[used++]=*p++;if(used==64){transform();used=0;}}}
    void finish(uint8_t out[20]){
        const uint64_t bits=bytes*8;const uint8_t end=0x80,zero=0;update(&end,1);
        while(used!=56)update(&zero,1);
        uint8_t len[8];for(unsigned i=0;i<8;++i)len[7-i]=uint8_t(bits>>(i*8));update(len,8);
        for(unsigned i=0;i<5;++i)for(unsigned j=0;j<4;++j)out[i*4+j]=uint8_t(state[i]>>(24-8*j));
        AthSecurity::wipe(this,sizeof(*this));
    }
};
inline bool hmac(const uint8_t *k,size_t kl,const uint8_t *p,size_t n,uint8_t out[20]){
    if(!k||!p||!out)return false;
    uint8_t pad[64]={},digest[20];if(kl>64){SHA1 s;s.update(k,kl);s.finish(pad);}else AthSecurity::copy(pad,k,kl);
    for(auto &v:pad)v^=0x36;
    SHA1 inner;inner.update(pad,64);inner.update(p,n);inner.finish(digest);
    for(auto &v:pad)v^=0x36^0x5c;
    SHA1 outer;outer.update(pad,64);outer.update(digest,20);outer.finish(out);
    AthSecurity::wipe(pad,sizeof(pad));AthSecurity::wipe(digest,sizeof(digest));return true;
}
inline bool decrypt(const uint8_t *key,const uint8_t *in,uint8_t *out){
    AES_ctx ctx;AES_init_ctx(&ctx,key);AthSecurity::copy(out,in,16);AES_ECB_decrypt(&ctx,out);
    AthSecurity::wipe(&ctx,sizeof(ctx));return true;
}
// AES-CCM (CCMP-128), 13-byte nonce, 8-byte MIC, 2-byte length.
// Callers supply exact 802.11 AAD, receiver/type checks and per-key PN gates.
inline void cbc(const AES_ctx &ctx,uint8_t state[16],const uint8_t block[16]){
    for(unsigned i=0;i<16;++i)state[i]^=block[i];
    AES_ECB_encrypt(&ctx,state);
}
inline bool ccm(bool encrypt,const uint8_t key[16],const uint8_t nonce[13],
                const uint8_t *aad,size_t aadLength,const uint8_t *in,size_t n,
                uint8_t *out,uint8_t tag[8]){
    if(!key||!nonce||!aad||!in||!out||!tag||n>8192||aadLength>30)return false;
    AES_ctx ctx;AES_init_ctx(&ctx,key);uint8_t auth[16]={},b[16]={};
    b[0]=0x59;AthSecurity::copy(b+1,nonce,13);b[14]=uint8_t(n>>8);b[15]=uint8_t(n);cbc(ctx,auth,b);
    AthSecurity::wipe(b,16);b[0]=uint8_t(aadLength>>8);b[1]=uint8_t(aadLength);
    size_t at=0;for(unsigned i=2;i<16&&at<aadLength;++i)b[i]=aad[at++];cbc(ctx,auth,b);
    while(at<aadLength){AthSecurity::wipe(b,16);for(unsigned i=0;i<16&&at<aadLength;++i)b[i]=aad[at++];cbc(ctx,auth,b);}
    uint8_t counter[16]={},stream[16],plain[16];counter[0]=1;AthSecurity::copy(counter+1,nonce,13);
    at=0;unsigned index=1;
    while(at<n){counter[14]=uint8_t(index>>8);counter[15]=uint8_t(index++);AthSecurity::copy(stream,counter,16);AES_ECB_encrypt(&ctx,stream);
        const size_t count=n-at>16?16:n-at;AthSecurity::wipe(plain,16);
        for(size_t i=0;i<count;++i){plain[i]=encrypt?in[at+i]:uint8_t(in[at+i]^stream[i]);out[at+i]=encrypt?uint8_t(plain[i]^stream[i]):plain[i];}
        cbc(ctx,auth,plain);at+=count;
    }
    counter[14]=counter[15]=0;AES_ECB_encrypt(&ctx,counter);
    uint8_t mic[8];for(unsigned i=0;i<8;++i)mic[i]=auth[i]^counter[i];
    const bool valid=encrypt||AthSecurity::equal(mic,tag,8);
    if(encrypt)AthSecurity::copy(tag,mic,8);else if(!valid)AthSecurity::wipe(out,n);
    AthSecurity::wipe(&ctx,sizeof(ctx));AthSecurity::wipe(auth,16);AthSecurity::wipe(b,16);
    AthSecurity::wipe(counter,16);AthSecurity::wipe(stream,16);AthSecurity::wipe(plain,16);AthSecurity::wipe(mic,8);return valid;
}
} }
