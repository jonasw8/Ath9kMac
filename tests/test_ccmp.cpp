#include "../Ath9kMac/Hardware/80211/CCMP.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <initializer_list>
namespace C=Ath9k::Crypto;
namespace M=Ath9k::CCMP;
int main(){
 // RFC 3610 packet vector 1: an independent authenticated-encryption oracle.
 const uint8_t key[]={0xc0,0xc1,0xc2,0xc3,0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xcb,0xcc,0xcd,0xce,0xcf};
 const uint8_t nonce[]={0,0,0,3,2,1,0,0xa0,0xa1,0xa2,0xa3,0xa4,0xa5};
 uint8_t aad[8],plain[23],cipher[23],tag[8],decoded[23];for(unsigned i=0;i<8;++i)aad[i]=uint8_t(i);
 for(unsigned i=0;i<23;++i)plain[i]=uint8_t(i+8);
 const uint8_t expected[]={0x58,0x8c,0x97,0x9a,0x61,0xc6,0x63,0xd2,0xf0,0x66,0xd0,0xc2,0xc0,0xf9,0x89,0x80,0x6d,0x5f,0x6b,0x61,0xda,0xc3,0x84,0x17,0xe8,0xd1,0x2c,0xfd,0xf9,0x26,0xe0};
 assert(C::ccm(true,key,nonce,aad,8,plain,23,cipher,tag));
 assert(!memcmp(cipher,expected,23)&&!memcmp(tag,expected+23,8));
 assert(C::ccm(false,key,nonce,aad,8,cipher,23,decoded,tag)&&!memcmp(decoded,plain,23));
 tag[0]^=1;assert(!C::ccm(false,key,nonce,aad,8,cipher,23,decoded,tag));for(auto b:decoded)assert(!b);
 // Independent full 802.11 encapsulation vector: IEEE 802.11i D7 I.7.4,
 // MPDU 1 as published in FreeBSD tools/regression/net80211/ccmp/test_ccmp.c
 // (b3e7694832e81d7a904a10f525f8797b753bf0d3). Unlike a local roundtrip,
 // this checks the exact AAD, PN, nonce, ciphertext and MIC together.
 const uint8_t ieeeKey[]={0xc9,0x7c,0x1f,0x67,0xce,0x37,0x11,0x85,0x51,0x4a,0x8a,0x19,0xf2,0xbd,0xd5,0x2f};
 const uint8_t ieeeMPDU[]={
  0x08,0x48,0xc3,0x2c,0x0f,0xd2,0xe1,0x28,0xa5,0x7c,0x50,0x30,0xf1,0x84,0x44,0x08,
  0xab,0xae,0xa5,0xb8,0xfc,0xba,0x80,0x33,0x0c,0xe7,0,0x20,0x76,0x97,0x03,0xb5,
  0xf3,0xd0,0xa2,0xfe,0x9a,0x3d,0xbf,0x23,0x42,0xa6,0x43,0xe4,0x32,0x46,0xe8,0x0c,
  0x3c,0x04,0xd0,0x19,0x78,0x45,0xce,0x0b,0x16,0xf9,0x76,0x23};
 const uint8_t ieeeData[]={0xf8,0xba,0x1a,0x55,0xd0,0x2f,0x85,0xae,0x96,0x7b,0xb6,0x2f,0xb6,0xcd,0xa8,0xeb,0x7e,0x78,0xa0,0x50};
 M::State ieee;ieee.pairwise.install(ieeeKey);ieee.group[0].install(ieeeKey);
 uint8_t ieeePlain[44],ieeeCipher[60];
 assert(M::decrypt(ieee,ieeeMPDU,sizeof(ieeeMPDU),ieeePlain,sizeof(ieeePlain))==44);
 assert(!memcmp(ieeePlain+24,ieeeData,20)&&ieee.groupAccepted==1);
 ieee.txPN=0xb5039776e70bULL;
 assert(M::encrypt(ieee,ieeePlain,sizeof(ieeePlain),ieeeCipher,sizeof(ieeeCipher))==60);
 assert(!memcmp(ieeeCipher,ieeeMPDU,sizeof(ieeeCipher)));
 M::State tx,rx;uint8_t keys[39]={};memcpy(keys,key,16);memcpy(keys+16,key,16);keys[32]=1;tx.install(keys);rx.install(keys);
 uint8_t frame[2048]={0x08,0x01},encrypted[2048]={},result[2048]={};
 const uint8_t dst[]={2,0,0,0,0,1},src[]={2,0,0,0,0,2};
 memcpy(frame+4,dst,6);memcpy(frame+10,src,6);memcpy(frame+16,dst,6);
 for(unsigned n:{32U,63U,64U,65U,128U,1532U}){
  for(unsigned i=24;i<n;++i)frame[i]=uint8_t(i);
  assert(M::encrypt(tx,frame,n,encrypted,sizeof(encrypted))==n+16);
  assert(M::decrypt(rx,encrypted,n+16,result,sizeof(result))==n&&!memcmp(result,frame,n));
  assert(!M::decrypt(rx,encrypted,n+16,result,sizeof(result)));
 }
 const uint64_t pn=tx.txPN;tx.install(keys);rx.install(keys);assert(tx.txPN==pn); // no nonce/replay reset
 assert(M::encrypt(tx,frame,100,encrypted,sizeof(encrypted))==116);
 encrypted[50]^=1;assert(!M::decrypt(rx,encrypted,116,result,sizeof(result))&&rx.micErrors==1);
 encrypted[50]^=1;assert(M::decrypt(rx,encrypted,116,result,sizeof(result))==100); // failed MIC did not consume PN
 encrypted[27]=0;assert(!M::decrypt(rx,encrypted,116,result,sizeof(result)));
 tx.txPN=0xffffffffffffULL;assert(!M::encrypt(tx,frame,100,encrypted,sizeof(encrypted)));
 std::puts("CCMP: IEEE 802.11i full MPDU and RFC3610 independent vectors, data sizes, tamper, replay, failed-MIC PN, key reinstall and PN exhaustion passed");
}
