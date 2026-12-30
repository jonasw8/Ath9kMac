#include "../Ath9kMac/Hardware/80211/LegacyRateControl.hpp"
#include <cassert>
#include <cstdio>
namespace R=Ath9k::LegacyRateControl;
static void validate(const R::State &s,const R::Plan &p){
    assert(p.used>=1&&p.used<=4);unsigned tries=0;int previous=12;
    for(unsigned i=0;i<p.used;++i){const int index=R::index(p.series[i].rate);
        assert(index>=0&&index<previous&&(s.supported&(1U<<index)));
        assert(p.series[i].tries&&p.series[i].tries<=7);tries+=p.series[i].tries;previous=index;}
    assert(tries>=p.used&&tries<=7&&p.series[p.used-1].rate==R::codes[s.base]);
}
static unsigned finishAt(const R::Plan &p,uint32_t maximum){
    for(unsigned i=0;i<p.used;++i)if(R::kbps(p.series[i].rate)<=maximum)return i;
    assert(false);return 0;
}
int main(){
    assert(R::kbps(0x18)==11000&&R::kbps(0x0c)==54000&&R::kbps(0x80)==0);
    assert(R::airtime(0x0c,1500)<R::airtime(0x18,1500));
    R::State s;assert(s.configure(R::values,12,0x1b));
    for(unsigned i=0;i<128;++i){const auto p=s.select(1500);validate(s,p);assert(s.feedback(p,0,true,0));}
    assert(R::kbps(R::codes[s.best])==54000&&s.probeACKs&&s.probes<64);
    // A sudden loss of high rates must use the same-frame fallback and
    // adapt the best rate; do not keep counting a fallback ACK as primary.
    for(unsigned i=0;i<256;++i){const auto p=s.select(1500);validate(s,p);
        assert(s.feedback(p,uint8_t(finishAt(p,12000)),true,0));}
    assert(R::kbps(R::codes[s.best])<=12000&&s.fallbackACKs);
    for(unsigned i=0;i<512;++i){const auto p=s.select(1500);validate(s,p);assert(s.feedback(p,0,true,0));}
    assert(R::kbps(R::codes[s.best])==54000); // sampling recovers after interference
    const uint8_t cck[]={0x82,0x84,0x8b,0x96};
    assert(s.configure(cck,4,0x1b)&&!s.probes&&!s.submitted);
    for(unsigned i=0;i<128;++i){const auto p=s.select(64);validate(s,p);
        for(unsigned j=0;j<p.used;++j)assert(p.series[j].rate>=0x18);
        assert(s.feedback(p,0,true,0));}
    assert(R::kbps(R::codes[s.best])==11000);
    const uint8_t ofdm[]={0x8c,0x98,0xb0,108};assert(s.configure(ofdm,4,0x0b));
    for(unsigned i=0;i<128;++i){const auto p=s.select(1500);validate(s,p);
        for(unsigned j=0;j<p.used;++j)assert(p.series[j].rate<0x18);
        assert(s.feedback(p,0,true,0));}
    assert(R::kbps(R::codes[s.best])==54000);
    const auto p=s.select(1500);assert(!s.feedback(p,p.used,true,0));
    auto bad=p;bad.series[0].rate=0x80;assert(!s.feedback(bad,0,true,0));
    assert(!s.select(0).used&&!s.select(4096).used);
    R::State invalid;const uint8_t ht[]={0x80};assert(!invalid.configure(ht,1,0x80));
    assert(!invalid.configure(nullptr,0,0x1b));
    std::puts("Legacy rate control: peer-only 1-54 Mbps, 7-attempt bounded fallback, good-link promotion, interference fallback/recovery, CCK/OFDM-only BSS and invalid completion guards passed");
}
