#include <cassert>
#include <cstring>
#include <vector>
#include "../Ath9kMac/Hardware/80211/Crypto.hpp"
#include "../Ath9kMac/Hardware/80211/TKIPGroupRX.hpp"
#include "../Ath9kMac/Hardware/80211/WPA2Supplicant.hpp"
#include "security_vectors.inc"
#include "rekey_vectors.inc"
#include "mixed_rsn_vectors.inc"
struct PortableCrypto {
 static bool random(uint8_t *p,size_t n){for(size_t i=0;i<n;++i)p[i]=uint8_t(i+51);return true;}
 static bool hmac(const uint8_t *k,size_t kl,const uint8_t *p,size_t n,uint8_t *o){return Ath9k::Crypto::hmac(k,kl,p,n,o);}
 static bool decrypt(const uint8_t *k,const uint8_t *p,uint8_t *o){return Ath9k::Crypto::decrypt(k,p,o);}
};
using S=AthSecurity::Supplicant<PortableCrypto>;
static void start(S &s){assert(s.begin(v_pmk,v_snonce,v_sta,v_ap,v_rsn,sizeof(v_rsn)));}
static void rekeyTests(){
 S s;start(s);assert(s.receive(v_m1,sizeof(v_m1))==S::Reply);assert(s.receive(v_m3,sizeof(v_m3))==S::Keys);
 assert(s.receive(r_group_new,sizeof(r_group_new))==S::GroupKeys);
 assert(!memcmp(s.keys.group.bytes,r_new_gtk,16) && s.keys.group.index==2 && s.keys.group.rsc==9);
 assert(s.outputLength==sizeof(r_group_new_ack) && !memcmp(s.output,r_group_new_ack,sizeof(r_group_new_ack)));
 for(unsigned i=0;i<10;++i)assert(s.receive(r_group_new,sizeof(r_group_new))==S::Reply);
 assert(s.receive(v_group,sizeof(v_group))==S::Ignore);
 assert(s.receive(r_group_same,sizeof(r_group_same))==S::Reply);
 // Same replay with changed payload/MIC cannot cause a reinstall or an ACK.
 std::vector<uint8_t> changed(r_group_same,r_group_same+sizeof(r_group_same));changed.back()^=1;
 assert(s.receive(changed.data(),changed.size())==S::Ignore);
 assert(s.receive(r_group_other_index,sizeof(r_group_other_index))==S::Fatal);
 start(s);assert(s.receive(v_m1,sizeof(v_m1))==S::Reply);assert(s.receive(v_m3,sizeof(v_m3))==S::Keys);
 assert(s.receive(r_pair1,sizeof(r_pair1))==S::Reply && s.pairwisePending());
 assert(s.outputLength==sizeof(r_pair2) && !memcmp(s.output,r_pair2,sizeof(r_pair2)));
 assert(s.receive(r_pair1,sizeof(r_pair1))==S::Reply);
 changed.assign(r_pair3,r_pair3+sizeof(r_pair3));changed[95]^=1;
 assert(s.receive(changed.data(),changed.size())==S::Ignore && s.pairwisePending());
 s.cancelPairwiseAttempt();assert(!s.pairwisePending());
 // Forged M1 timeout restores established keys: an authentic GTK rekey still works.
 assert(s.receive(r_group_new,sizeof(r_group_new))==S::GroupKeys);
 assert(s.receive(r_pair1,sizeof(r_pair1))==S::Reply);
 assert(s.receive(r_pair3,sizeof(r_pair3))==S::PairKeys && !s.pairwisePending());
 assert(!memcmp(s.keys.pairwise,r_new_ptk+32,16) && !memcmp(s.keys.group.bytes,r_new_gtk,16));
 assert(s.outputLength==sizeof(r_pair4) && !memcmp(s.output,r_pair4,sizeof(r_pair4)));
 for(unsigned i=0;i<10;++i)assert(s.receive(r_pair3,sizeof(r_pair3))==S::Reply);
 assert(s.receive(v_m3,sizeof(v_m3))==S::Ignore);
 assert(s.receive(r_group_after_pair,sizeof(r_group_after_pair))==S::GroupKeys);
 s.reset();assert(s.receive(r_pair1,sizeof(r_pair1))==S::Ignore);
}

static void mixedRSNTests(){
 using AthSecurity::GroupCipher;
 namespace TKIP=Ath9k::TKIP;
 // IEEE 802.11i H.1.1, with a low TSC, then an IV16 rollover.
 const uint8_t firstKey[]={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
 const uint8_t firstTA[]={0x10,0x22,0x33,0x44,0x55,0x66};
 const uint8_t firstSeed[]={0x00,0x20,0x01,0x90,0xff,0xdc,0x31,0x43,0x89,0xa9,0xd9,0xd0,0x74,0xfd,0x20,0xaa};
 const uint8_t nextKey[]={0x63,0x89,0x3b,0x25,0x08,0x40,0xb8,0xae,0x0b,0xd0,0xfa,0x7e,0x61,0xd2,0x78,0x3e};
 const uint8_t nextTA[]={0x64,0xf2,0xea,0xed,0xdc,0x25};
 const uint8_t nextSeed[]={0x00,0x20,0x00,0x49,0x8c,0xa4,0x71,0xfc,0xfb,0xfa,0xa1,0x6e,0x36,0x10,0xf0,0x05};
 uint8_t seed[16];
 TKIP::Detail::mixKey(firstKey,firstTA,1,seed);assert(!memcmp(seed,firstSeed,sizeof(seed)));
 TKIP::Detail::mixKey(nextKey,nextTA,0x20dcfd440000ULL,seed);assert(!memcmp(seed,nextSeed,sizeof(seed)));

 S s;
 assert(!s.begin(v_pmk,v_snonce,v_sta,v_ap,mixed_rsn,sizeof(mixed_rsn)));
 const auto begin=[&]{
  assert(s.begin(v_pmk,v_snonce,v_sta,v_ap,mixed_rsn,sizeof(mixed_rsn),true));
  assert(s.receive(v_m1,sizeof(v_m1))==S::Reply);
  assert(s.outputLength==sizeof(mixed_m2)&&!memcmp(s.output,mixed_m2,sizeof(mixed_m2)));
 };
 begin();
 assert(s.receive(mixed_short_m3,sizeof(mixed_short_m3))==S::Fatal&&s.keys.groupCipher==GroupCipher::Unsupported);
 begin();
 assert(s.receive(mixed_m3,sizeof(mixed_m3))==S::Keys);
 assert(s.keys.groupCipher==GroupCipher::TKIP&&s.keys.group.index==1&&s.keys.group.rsc==5);
 assert(!memcmp(s.keys.pairwise,v_ptk+32,16)&&!memcmp(s.keys.group.bytes,mixed_gtk,sizeof(mixed_gtk)));
 assert(s.outputLength==sizeof(v_m4)&&!memcmp(s.output,v_m4,sizeof(v_m4)));
 TKIP::GroupRX group;
 assert(group.install(s.keys.group));
 uint8_t plain[256]={};
 auto result=TKIP::decryptGroup(group,mixed_before_rsc,sizeof(mixed_before_rsc),plain,sizeof(plain));
 assert(!result.length&&!result.micFailure);
 result=TKIP::decryptGroup(group,mixed_group_data,sizeof(mixed_group_data),plain,sizeof(plain));
 assert(result.length==82&&!result.micFailure&&plain[1]==2&&plain[32]==0x31);
 assert(s.receive(mixed_m3,sizeof(mixed_m3))==S::Reply);
 assert(group.install(s.keys.group)); // Duplicate installs cannot reset replay.
 assert(!TKIP::decryptGroup(group,mixed_group_data,sizeof(mixed_group_data),plain,sizeof(plain)).length);
 auto wrongIndex=s.keys.group;
 wrongIndex.index=3;
 assert(!group.install(wrongIndex));

 assert(s.receive(mixed_group1,sizeof(mixed_group1))==S::GroupKeys);
 assert(s.keys.group.rsc==9&&s.keys.group.index==2&&!memcmp(s.keys.group.bytes,mixed_new_gtk,sizeof(mixed_new_gtk)));
 assert(s.outputLength==sizeof(mixed_group2)&&!memcmp(s.output,mixed_group2,sizeof(mixed_group2)));
 assert(group.install(s.keys.group));
 result=TKIP::decryptGroup(group,mixed_rekey_data,sizeof(mixed_rekey_data),plain,sizeof(plain));
 assert(result.length==84&&!result.micFailure&&plain[24]==5&&plain[34]==0x32);
 assert(s.receive(mixed_group_retry,sizeof(mixed_group_retry))==S::Reply&&s.keys.group.rsc==9);
 assert(!TKIP::decryptGroup(group,mixed_rekey_data,sizeof(mixed_rekey_data),plain,sizeof(plain)).length);

 uint8_t damaged[sizeof(mixed_bad_mic1)];
 memcpy(damaged,mixed_bad_mic1,sizeof(damaged));
 damaged[sizeof(damaged)-1]^=1;
 result=TKIP::decryptGroup(group,damaged,sizeof(damaged),plain,sizeof(plain));
 assert(!result.length&&!result.micFailure); // ICV errors never cause a Michael report.
 result=TKIP::decryptGroup(group,mixed_bad_mic1,sizeof(mixed_bad_mic1),plain,sizeof(plain));
 assert(!result.length&&result.micFailure&&group.slots[2].replay[0]==9);
 result=TKIP::decryptGroup(group,mixed_bad_mic1,sizeof(mixed_bad_mic1),plain,sizeof(plain));
 assert(!result.length&&!result.micFailure); // Same TSC retry counts once.
 const auto report=s.groupMICFailure(plain,sizeof(plain));
 assert(report==113&&AthSecurity::be16(plain+19)==0x0f02&&AthSecurity::be64(plain+23)==0);
 uint8_t digest[20],expected[16];
 memcpy(expected,plain+95,sizeof(expected));memset(plain+95,0,sizeof(expected));
 assert(PortableCrypto::hmac(v_ptk,16,plain+14,report-14,digest)&&!memcmp(expected,digest,16));
 assert(s.groupMICFailure(plain,sizeof(plain))==113&&AthSecurity::be64(plain+23)==1);
 assert(s.receive(mixed_group_same_other_index,sizeof(mixed_group_same_other_index))==S::Fatal);
 group.clear();s.reset();
 assert(!group.slots[1].installed&&!group.slots[2].installed&&s.keys.groupCipher==GroupCipher::Unsupported);
}

int main(){
 rekeyTests();
 mixedRSNTests();
 S s;start(s);
 assert(s.receive(v_m1,sizeof(v_m1))==S::Reply);
 assert(s.outputLength==sizeof(v_m2)&&!memcmp(s.output,v_m2,sizeof(v_m2)));
 assert(s.receive(v_m1,sizeof(v_m1))==S::Reply); // retry M1, same SNonce
 assert(s.receive(v_m3,sizeof(v_m3))==S::Keys);
 assert(!memcmp(s.keys.pairwise,v_ptk+32,16)&&!memcmp(s.keys.group.bytes,v_gtk,16)&&s.keys.group.index==1);
 assert(s.outputLength==sizeof(v_m4)&&!memcmp(s.output,v_m4,sizeof(v_m4)));
 for(int i=0;i<10;++i)assert(s.receive(v_m3,sizeof(v_m3))==S::Reply); // no key reinstall
 assert(s.receive(v_retry,sizeof(v_retry))==S::Reply);
 assert(s.outputLength==sizeof(v_retry4) && !memcmp(s.output,v_retry4,sizeof(v_retry4)));
 assert(s.receive(v_m3,sizeof(v_m3))==S::Ignore); // older counter after valid retry
 assert(s.receive(v_group,sizeof(v_group))==S::Reply); // identical GTK acknowledged without reinstall
 start(s);assert(s.receive(v_m3,sizeof(v_m3))==S::Ignore);
 for(size_t n=0;n<sizeof(v_m1);++n)assert(s.receive(v_m1,n)==S::Ignore);
 for(size_t n=0;n<sizeof(v_rsn);++n)assert(!AthSecurity::supportsWPA2(v_rsn,n));
 uint8_t rsn[sizeof(v_rsn)];memcpy(rsn,v_rsn,sizeof(rsn));rsn[20]=0x40;assert(!AthSecurity::supportsWPA2(rsn,sizeof(rsn)));
 memcpy(rsn,v_rsn,sizeof(rsn));rsn[7]=2;assert(!AthSecurity::supportsWPA2(rsn,sizeof(rsn))); // TKIP group
 for(unsigned offset:{19u,31u,95u,125u}){
  start(s);assert(s.receive(v_m1,sizeof(v_m1))==S::Reply);
  std::vector<uint8_t> p(v_m3,v_m3+sizeof(v_m3));p[offset]^=1;
  auto result=s.receive(p.data(),p.size());assert(result==S::Ignore||result==S::Fatal);
 }
 start(s);assert(s.receive(v_m1,sizeof(v_m1))==S::Reply);assert(s.receive(v_bad_rsn,sizeof(v_bad_rsn))==S::Fatal);
 uint8_t badPMK[32]{};assert(s.begin(badPMK,v_snonce,v_sta,v_ap,v_rsn,sizeof(v_rsn)));
 assert(s.receive(v_m1,sizeof(v_m1))==S::Reply);assert(s.receive(v_m3,sizeof(v_m3))==S::Fatal);
 s.reset();assert(s.receive(v_m1,sizeof(v_m1))==S::Ignore);
}
