#include <initializer_list>
#include <cassert>
#include <cstdio>
#include "HTRateControl.hpp"
#include "DFSClient.hpp"
#include "PowerSave.hpp"
#include "Spectral.hpp"
using namespace Ath9k;
int main(){
    HTRateControl::State ht;
    assert(ht.configure(0xffff,true,true,true));
    HTRateControl::Plan plan{};
    plan.used=1;plan.length=1000;plan.series[0].rate=0x89;plan.series[0].tries=1;
    for(unsigned i=1;i<=4;++i)assert(ht.feedbackBatch(plan,0,3,4,0,i));
    assert(ht.estimatedBytes(3,9,1004,20000)==4016);
    assert(ht.estimatedBytes(3,9,1004,1300)==1300);
    assert(ht.estimatedBytes(0,9,1004,20000)==20000);
    assert(ht.estimatedBytes(3,0,1004,20000)==20000);
    assert(ht.feedbackBatch(plan,0,16,32,0,5,true));
    assert(ht.estimatedBytes(3,9,1004,20000)==4016);
    ht.update(5010);assert(ht.estimatedBytes(3,9,1004,20000)==20000);
    RadioDiscovery::PowerHint hint;
    const uint8_t triplets[]={'B','R',' ',36,1,20,40,1,12,0};
    hint.decode(triplets,sizeof(triplets),36,2);
    assert(hint.ceiling==36&&hint.forWidth(1)==20&&hint.forWidth(-1)==0);
    RadioDiscovery::PowerHint inverse;
    inverse.decode(triplets,sizeof(triplets),40,0);
    assert(inverse.forWidth(-1)==24);
    RadioDiscovery::Cache cache{};
    Ath9kControlBSS ap{};ap.bssid[0]=2;ap.channel=36;ap.seenMs=30;
    cache.observe(ap,nullptr,hint);
    assert(cache.cappedPower(ap.bssid,36,"BR",40,40,1)==20);
    assert(cache.cappedPower(ap.bssid,36,"BR",40,10,1)==10);
    assert(cache.cappedPower(ap.bssid,36,"US",40,40,1)==40);
    assert(cache.cappedPower(ap.bssid,36,"BR",30031,40,1)==40);
    Spectral::Interleaved split;
    const Spectral::Pattern rule{1,0,0,1,1412,1444,9};
    bool hit=false;
    uint32_t t=UINT32_MAX-3000;
    for(unsigned i=0;i<9;i++){
        hit|=split.sample(rule,t,1);
        if(i<8)assert(!hit);
        if(i>=2&&i<8)assert(!split.sample(rule,t+500+9*i,1));
        t+=1428;
    }
    assert(hit);
    Spectral::Detector radar;radar.begin(1);
    for(unsigned i=0;i<8;++i)assert(!radar.sample(1428*i,1,false));
    assert(!radar.sample(20,1,false));
    assert(!radar.sample(20,1,false));
    for(int side:{0,-1,1})for(int sign:{-1,1}){
        uint8_t raw[285]={};
        const int stride=side?70:31,offset=side?2:0,len=offset+4*stride+3;
        raw[len-1]=1;raw[len-3]=80;
        for(int i=0;i<4;i++){
            const int peak=20+sign*i*3;
            raw[offset+i*stride+(side?(side>0?66:69):30)]=uint8_t(peak<<2);
        }
        assert(Spectral::chirped(raw,len,side));
        assert(!Spectral::chirped(raw,len-1,side));
        radar.begin(1);
        assert(!radar.sample(10,80,false,false));
        auto *match=radar.sample(1510,80,false,true);
        assert(match&&match->id==5);
        radar.begin(3);assert(!radar.sample(10,80,false,true));
        match=radar.sample(1510,80,false,true);assert(match&&match->id==7);
        radar.begin(2);assert(!radar.sample(10,80,false,true));
        raw[offset+stride+(side?(side>0?66:69):30)]=0;
        assert(!Spectral::chirped(raw,len,side));
    }
    radar.begin(0);assert(!radar.sample(1428,1,false));
    PowerSave::ServicePolicy u;
    for(int i=0;i<5;++i)u.delivered(true,false);
    assert(u.delivered(true,false)==400&&u.delivered(true,true)==1);
    assert(u.delivered(false,false)==100);
    u.lost();u.lost();assert(!u.suspended);
    u.lost();assert(u.suspended);
    assert(PowerSave::idleWindow(100,48,108,true,0)==6);
    assert(PowerSave::idleWindow(100,48,101,true,0)==0);
    assert(PowerSave::idleWindow(100,48,0,false,0)==30);
    assert(PowerSave::idleWindow(100,13,0,false,1)==0);
    puts("RC1: HT group sizing, HT40 country limits, radar interleaving and U-APSD fallback passed");
}
