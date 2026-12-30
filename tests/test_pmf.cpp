#include <cassert>
#include <cstring>
#include <cstdio>
#include "../Ath9kMac/Hardware/80211/PMF.hpp"
#include "pmf_vectors.inc"
int main(){using namespace Ath9k;uint8_t out[4096]={};
 const uint8_t key[]={0x2b,0x7e,0x15,0x16,0x28,0xae,0xd2,0xa6,0xab,0xf7,0x15,0x88,0x09,0xcf,0x4f,0x3c};
 const uint8_t empty[]={0xbb,0x1d,0x69,0x29,0xe9,0x59,0x37,0x28,0x7f,0xa3,0x7d,0x12,0x9b,0x75,0x67,0x46};
 const uint8_t msg[]={0x6b,0xc1,0xbe,0xe2,0x2e,0x40,0x9f,0x96,0xe9,0x3d,0x7e,0x11,0x73,0x93,0x17,0x2a};
 const uint8_t one[]={0x07,0x0a,0x16,0xb4,0x6b,0x4d,0x41,0x44,0xf7,0x9b,0xdd,0x9d,0xd0,0x4a,0x28,0x7c};
 PMF::CMAC a(key);a.finish(out);assert(!memcmp(out,empty,16));PMF::CMAC b(key);b.update(msg,3);b.update(msg+3,13);b.finish(out);assert(!memcmp(out,one,16));
 CCMP::State state;assert(state.pairwise.install(pmfKey,0));
 assert(PMF::decrypt(state,pmfCipher,sizeof(pmfCipher),out,sizeof(out))==26);
 assert(!PMF::decrypt(state,pmfCipher,sizeof(pmfCipher),out,sizeof(out))&&state.replayErrors==1);
 state.txPN=8;uint8_t encrypted[128];assert(PMF::encrypt(state,out,26,encrypted,sizeof(encrypted))==sizeof(pmfCipher));assert(!memcmp(encrypted,pmfCipher,sizeof(pmfCipher)));
 assert(!PMF::encrypt(state,encrypted,sizeof(pmfCipher),out,sizeof(out))&&state.txPN==9);
 state.pairwise.clear();state.pairwise.install(pmfKey,0);encrypted[sizeof(pmfCipher)-1]^=1;
 assert(!PMF::decrypt(state,encrypted,sizeof(pmfCipher),out,sizeof(out))&&state.pairwise.replay[17]==0);
 PMF::State group;assert(group.install(4,pmfKey,16,0));assert(PMF::verifyGroup(group,pmfGroup,sizeof(pmfGroup),out,sizeof(out))==26);
 assert(group.keys[0].replay==7&&!PMF::verifyGroup(group,pmfGroup,sizeof(pmfGroup),out,sizeof(out)));
 assert(group.install(4,pmfKey,16,0)&&group.keys[0].replay==7);assert(!group.install(6,pmfKey,16,0));
 group.clear();group.install(4,pmfKey,16,0);uint8_t bad[sizeof(pmfGroup)];memcpy(bad,pmfGroup,sizeof(bad));bad[25]^=1;
 assert(!PMF::verifyGroup(group,bad,sizeof(bad),out,sizeof(out))&&group.keys[0].replay==0);
 out[0]=0xd0;out[1]=0;out[24]=4;assert(!PMF::robust(out,26));out[24]=8;assert(PMF::robust(out,26));
 puts("PMF: NIST CMAC, independent CCMP/BIP vectors, MIC tampering, management replay domain and same-key reinstall passed");
}
