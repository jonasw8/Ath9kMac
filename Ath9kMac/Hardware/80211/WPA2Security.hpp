#pragma once
#include <stdint.h>
#include <stddef.h>
namespace AthSecurity {
inline void wipe(void *p,size_t n){volatile uint8_t *b=(volatile uint8_t *)p;while(n--)*b++=0;}
inline bool equal(const uint8_t *a,const uint8_t *b,size_t n){uint8_t d=0;for(size_t i=0;i<n;++i)d|=a[i]^b[i];return d==0;}
inline uint16_t le16(const uint8_t *p){return static_cast<uint16_t>(p[0]|(uint16_t(p[1])<<8));}
inline uint16_t be16(const uint8_t *p){return static_cast<uint16_t>((uint16_t(p[0])<<8)|p[1]);}
inline void put16(uint8_t *p,uint16_t n){p[0]=static_cast<uint8_t>(n>>8);p[1]=static_cast<uint8_t>(n);}
inline uint64_t be64(const uint8_t *p){uint64_t n=0;for(unsigned i=0;i<8;++i)n=(n<<8)|p[i];return n;}
inline uint64_t le48(const uint8_t *p){uint64_t n=0;for(unsigned i=0;i<6;++i)n|=uint64_t(p[i])<<(8*i);return n;}
inline void copy(uint8_t *a,const uint8_t *b,size_t n){for(size_t i=0;i<n;++i)a[i]=b[i];}
enum class GroupCipher : uint8_t { Unsupported=0, TKIP=2, CCMP=4 };
struct GroupKey {
 uint8_t bytes[32]={};
 uint64_t rsc=0;
 uint8_t index=0;
};
struct WPA2Keys {
 uint8_t pairwise[16]={};
 GroupCipher groupCipher=GroupCipher::Unsupported;
 GroupKey group;
};
// The station always selects CCMP for pairwise data and PSK for the AKM.
static constexpr uint8_t stationRSN[]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
inline void writeStationRSN(uint8_t *out,GroupCipher group){
 copy(out,stationRSN,sizeof(stationRSN));out[7]=static_cast<uint8_t>(group);
}
inline bool suite(const uint8_t *p,uint8_t type){return !p[0]&&p[1]==15&&p[2]==172&&p[3]==type;}
// Strict bounds on every optional field; accept PSK+CCMP among advertised suites.
inline GroupCipher selectWPA2Group(const uint8_t *ie,size_t n,bool allowTKIP=false){
 const auto unsupported=GroupCipher::Unsupported;
 if(!ie||n<20||n>257||ie[0]!=48||size_t(ie[1])+2!=n||le16(ie+2)!=1)return unsupported;
 const auto group=suite(ie+4,4)?GroupCipher::CCMP:allowTKIP&&suite(ie+4,2)?GroupCipher::TKIP:unsupported;
 if(group==unsupported)return unsupported;
 size_t p=8;bool pair=false,psk=false;
 for(unsigned section=0;section<2;++section){
  if(n-p<2)return unsupported;
  unsigned count=le16(ie+p);p+=2;
  if(!count||count>(n-p)/4)return unsupported;
  for(unsigned i=0;i<count;++i,p+=4){if(suite(ie+p,section?2:4)){if(section)psk=true;else pair=true;}}
 }
 if(n>p){if(n-p<2)return unsupported;uint16_t caps=le16(ie+p);p+=2;
  if(caps&((1u<<6)|(1u<<9)|(1u<<13)))return unsupported; // MFPR, PeerKey, extended key ID
 }
 if(n>p){if(n-p<2)return unsupported;
  unsigned count=le16(ie+p);p+=2;if(count>(n-p)/16)return unsupported;p+=16*count;}
 if(n>p&&n-p!=4)return unsupported;
 return pair&&psk?group:unsupported;
}
inline bool supportsWPA2(const uint8_t *ie,size_t n){
 return selectWPA2Group(ie,n)==GroupCipher::CCMP;
}
}
