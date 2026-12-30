#include "../Ath9kMac/Hardware/80211/Spectral.hpp"
#include "../Ath9kMac/Hardware/80211/HTRateControl.hpp"
#include "../Ath9kMac/Hardware/TX/AMPDU.hpp"
#include <cassert>
#include <cstdio>
int main(){
    using namespace Ath9k;
    uint8_t wide[138]={};wide[137]=0x10;wide[130]=0xfc;wide[133]=8;wide[134]=4;
    Spectral::Detector radar;
    radar.begin(1);
    for(unsigned i=0;i<8;++i)assert(!radar.sample(0xfffff000U+i*1428,1,false));
    const auto *fcc=radar.sample(0xfffff000U+8*1428,1,false);
    assert(fcc&&fcc->id==0&&fcc->region==1);
    radar.begin(3);
    for(unsigned i=0;i<5;++i)assert(!radar.sample(i*3846,3,true));
    const auto *jp=radar.sample(5*3846,3,true);assert(jp&&jp->id==1);
    radar.begin(2);
    for(unsigned i=0;i<40;++i)assert(!radar.sample(i*10000,2,true));
    radar.begin(1);
    for(unsigned i=0;i<8;++i)assert(!radar.sample((i+(i>3))*1428U,1,false));
    assert(radar.sample(9*1428U,1,false));
    radar.begin(2);
    for(unsigned cycle=2;cycle<=3;++cycle){
        radar.begin(2);uint32_t stamp=0;
        bool hit=false;
        for(unsigned i=0;i<10;++i){
            if(auto *p=radar.sample(stamp,1,false))hit|=p->id==5;
            stamp+=2600+200*(i%cycle);
        }
        assert(hit);
    }
    radar.begin(0);
    for(unsigned i=0;i<40;++i)assert(!radar.sample(i*1428,1,true));
    Spectral::Spectrum bins;uint8_t sample[138]={0xde,0xad};
    bins.capture(sample,138,123);assert(bins.sequence==1&&bins.hex[255]=='0'&&!bins.hex[256]);
    bins.capture(sample,62,321);assert(bins.sequence==1&&bins.timestamp==123);
    bins.capture(sample,63,456);assert(bins.sequence==2&&bins.hex[0]=='d'&&!bins.hex[112]);
    Spectral::WidePeak wp;
    assert(!Spectral::ht40(38,wide,137,wp)&&!Spectral::ht40(38,wide,139,wp));
    assert(Spectral::ht40(38,wide,138,wp)&&wp.lower.bin==63&&wp.upper.bin==66&&wp.lower.exponent==4);
    uint8_t packet[66]={};Spectral::Peak peak;
    assert(!Spectral::ht20(38,nullptr,63,peak));
    for(unsigned n=0;n<62;++n)assert(!Spectral::ht20(5,packet,n,peak));
    packet[56]=0xc0;packet[57]=1;packet[58]=0xfc;packet[59]=0x12;packet[62]=0x10;
    assert(Spectral::ht20(38,packet,63,peak)&&peak.magnitude==7&&peak.bin==27&&peak.exponent==2);
    assert(!Spectral::ht20(4,packet,63,peak)&&!Spectral::primaryPulse(5,packet,63));
    packet[58]=0x70;assert(!Spectral::ht20(38,packet,63,peak));
    packet[60]=8;packet[62]=1;
    assert(Spectral::primaryPulse(5,packet,63)==8&&!Spectral::primaryPulse(5,packet,2));
    assert(!Spectral::ht20(5,packet,63,peak));

    assert(HT20::kbps(0x97,true,true)==450000&&!HT20::kbps(0x98,true,true));
    HTRateControl::State rc;
    assert(!rc.configure(1U<<24,true)&&rc.configure(0x800001,true,true,true));
    auto p=rc.select(1200,1);p.used=1;p.series[0]={0x97,1};p.sgiSeries=p.wideSeries=1;
    assert(rc.feedbackBatch(p,0,32,32,0,10)&&rc.best==23&&rc.bestKbps()==450000);
    assert(rc.feedbackBatch(p,0,0,32,0,100)&&rc.previous[3][23]==1024);
    assert(rc.stats[23].windows==2&&rc.stats[23].probability<1024);
    p.series[0].rate=0x98;assert(!rc.feedback(p,0,true,0,111));
    p.series[0].rate=0x8f;
    uint16_t lengths[32];for(auto &n:lengths)n=700;
    assert(AMPDU::prepare(lengths,32,p,65535,0,true,64).frames==32);
    assert(AMPDU::prepare(lengths,32,p,65535,0,true,7).frames==7);
    assert(AMPDU::prepare(lengths,32,p,8191,0,true,64).frames==11);
    assert(!AMPDU::prepare(lengths,33,p,65535,0,true,64).frames);
    WMM::Scheduler q;uint32_t control[8]={};control[2]=2U<<16;control[4]=(250U<<16)|150U;
    q.charge(0,control,1,1);assert(q.airtimeUs[0]==1000&&q.choose(3)==1);
    q.charge(1,control,1,1);assert(q.choose(3)==0);
    uint8_t wmm[]={0,0x50,0xf2,2,1,1,0x80,0,3,0xa4,0,0,0x27,0xa4,0,0,0x42,0x43,94,0,0x62,0x32,47,0};
    HT20::Peer peer;assert(peer.parameters(wmm,sizeof(wmm))&&peer.uapsd);
    puts("Station parity: MCS23 IIR, aggregate bounds, airtime, U-APSD and passive RF metadata passed");
}
