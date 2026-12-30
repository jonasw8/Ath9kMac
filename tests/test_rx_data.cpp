#include "../Ath9kMac/Hardware/80211/RXData.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
namespace D=Ath9k::RXData;
namespace W=Ath9k::Station;
static unsigned delivered=0;
static void receive(void *,const uint8_t *p,size_t n){assert(n==64&&p[12]==8);++delivered;}
int main(){
 const uint8_t local[]={2,1,2,3,4,5},peer[]={2,6,7,8,9,10};
 uint8_t p[4096]={8,6};memcpy(p+4,local,6);memcpy(p+10,peer,6);memcpy(p+16,peer,6);p[22]=0x70;
 for(unsigned i=24;i<100;++i)p[i]=uint8_t(i);
 D::Fragments f;const uint8_t *result=nullptr;
 assert(!f.accept(p,100,true,1,100,result));p[22]=0x71;p[1]=2;
 assert(f.accept(p,100,true,2,110,result)==176&&f.completed==1);
 assert(!(result[1]&4U)&&!(result[22]&15U));
 p[22]=0x80;p[1]=6;assert(!f.accept(p,100,true,3,120,result));p[22]=0x81;p[1]=2;
 assert(!f.accept(p,100,true,5,130,result)&&f.dropped); // nonconsecutive authenticated PN
 p[22]=0x90;p[1]=6;assert(!f.accept(p,100,false,0,140,result));p[22]=0x91;p[1]=2;
 assert(!f.accept(p,100,false,0,1200,result)); // expired fragment context
 memset(p,0,sizeof(p));p[0]=0x88;p[1]=2;p[24]=0x80;memcpy(p+4,local,6);memcpy(p+10,peer,6);
 const uint8_t snap[]={0xaa,0xaa,3,0,0,0,8,0};
 for(unsigned i=0;i<2;++i){const size_t at=26+i*72;memcpy(p+at,local,6);memcpy(p+at+6,peer,6);
  p[at+13]=58;memcpy(p+at+14,snap,8);}
 uint8_t scratch[1514];assert(D::amsdu(p,170,local,peer,scratch,nullptr,receive)&&delivered==2);
 delivered=0;p[26+72+13]=250;assert(!D::amsdu(p,170,local,peer,scratch,nullptr,receive)&&!delivered);
 p[26+72+13]=58;p[26]=0xaa;assert(!D::amsdu(p,170,local,peer,scratch,nullptr,receive)&&!delivered);
 std::puts("RX: fragment identity/timeout/consecutive PN and complete A-MSDU validation, malformed tail and LLC reinterpretation guards passed");
}
