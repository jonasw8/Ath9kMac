#include "HTRateControl.hpp"
#include "DynAck.hpp"
#include "Spectral.hpp"
#include "BlockAck.hpp"
#include <cassert>
#include <initializer_list>
#include <cstdio>
namespace RC=Ath9k::HTRateControl;
namespace BA=Ath9k::BlockAck;
static RC::State ready(){
    RC::State c{};
    assert(c.configure((1<<7)|(1<<14)|(1<<15),false));
    for(unsigned m:{7u,14u,15u}){
        RC::Plan p{};p.length=1400;p.used=1;p.series[0]={uint8_t(128+m),1};
        assert(c.feedbackBatch(p,0,32,32,0,1));
    }
    c.submitted=129;return c;
}
static void adaptive(){
    // AR9287 0.1.26 measurements, 120 s on channel 1. This is a static
    // prior, not a reconstruction of the over-the-air transmission order.
    const unsigned attempts[]={10982,4624,8122,3391,7933,5662,4829,825,4229,3491,3142,3034,9043,11478,4048,590};
    const unsigned acks[]={5857,2804,5144,2043,4713,3053,2774,360,2642,1844,1870,1731,5711,7077,1772,220};
    RC::State rc{}; assert(rc.configure(65535,false));
    for(unsigned i=0;i<16;++i){
        auto &s=rc.stats[i];s.attempts=attempts[i];s.successes=acks[i];
        s.probability=uint16_t(1024U*acks[i]/attempts[i]);
    }
    const auto plan=rc.select(1400,10,{12000,100});
    assert(plan.used>=2&&plan.series[0].rate==141&&plan.series[1].rate==140);
    assert(rc.configure(65535,false));
    for(auto m:{7,12,15}){
        auto &s=rc.stats[m];s.attempts=100;s.successes=70;s.probability=m==15?700:850;
    }
    auto tx=rc.select(1400,11,{12000,100});
    assert(tx.series[0].rate==143&&tx.series[1].rate==140);
    rc.stats[12].stale=true;
    tx=rc.select(1400,12,{12000,100});
    assert(tx.series[1].rate==135);
    rc.stats[15].probability=540;rc.stats[7].probability=910;
    assert(rc.select(1400,13,{12000,100}).series[0].rate==143);
    rc.sinceProbe=255;
    assert(rc.select(1400,14,{12000,100},false,1).series[0].rate==135);
    assert(!rc.probes);
    for(bool retry:{true,false}){
        auto isolated=ready();auto sample=isolated.select(1400,100);
        assert(!sample.probe&&sample.series[0].rate==143);
        auto extra=sample;extra.probe=!retry;
        for(unsigned i=0;i<30;++i)assert(isolated.feedbackBatch(extra,0,0,1,0,101,retry));
        assert(isolated.feedbackBatch(sample,0,0,1,0,102));
        assert(!isolated.weakResults[0]&&!isolated.weakResults[1]);
        assert(isolated.feedbackBatch(sample,0,0,30,0,103)&&isolated.weakResults[0]==1);
        assert(isolated.feedbackBatch(sample,0,0,1,0,104)&&!isolated.streamFallbacks);
        assert(isolated.feedbackBatch(extra,0,1,1,0,105,retry)&&isolated.weakResults[0]==1);
        assert(isolated.feedbackBatch(sample,0,0,30,0,106)&&isolated.streamFallbacks==1);
    }
    // A retry belonging to the same lost PPDU cannot be a second vote.
    auto c=ready();auto q=c.select(1400,100);
    assert(c.feedbackBatch(q,0,0,32,0,101));
    assert(c.feedbackBatch(q,0,0,32,0,102,true)&&!c.streamFallbacks);
    assert(c.feedbackBatch(q,0,0,32,0,103)&&c.streamFallbacks==1);
    BA::State ba{};
    auto &b=ba.transmit(3).batch;
    b.observe(64,32,24,1);b.observe(64,32,24,600);assert(b.limit(64)==32);
    b.observe(64,32,24,601);assert(b.limit(64)==16&&b.limit(8)==4);
    b.observe(64,16,11,602);b.observe(64,16,12,603);assert(b.limit(64)==8);
    for(unsigned i=0;i<15;++i)b.observe(64,8,0,604+i);
    assert(b.limit(64)==8&&ba.transmit(0).batch.limit(64)==32);
    for(unsigned i=0;i<4;++i)b.observe(64,8,8,650+i);
    assert(b.limit(64)==8);b.observe(64,8,8,853);assert(b.limit(64)==16);
    for(unsigned i=0;i<4;++i)b.observe(64,16,15,1103+i);
    assert(b.limit(64)==32);
    b.observe(64,32,0,1150);b.observe(64,32,0,1151);ba.reset();assert(b.limit(64)==32);
    puts("Adaptive HT: AR9287 MCS prior, retry ranking, NSS and per-TID batch recovery passed");
}
static void rates(){
    for(bool wide:{false,true})for(bool sgi:{false,true}){
        RC::State rc{};
        assert(rc.configure(65535,sgi,wide,true));
        rc.submitted=180;rc.sinceProbe=15;
        for(unsigned t=100;t<130;++t){
            const auto retry=rc.select(128,t,{320,100},false);
            assert(retry.used&&!retry.probe&&rc.sinceProbe==15&&!rc.probes);
            assert(rc.feedbackBatch(retry,0,2,2,0,t));
        }
        assert(rc.select(128,130,{320,100}).probe&&rc.probes==1);
    }
    {
        RC::State rc{};assert(rc.configure((1U<<7)|(1U<<15),false));
        rc.stats[7].successes=rc.stats[15].successes=30;
        rc.stats[7].probability=970;rc.stats[15].probability=650;
        assert(rc.select(100,10,{221,110}).series[0].rate==135);
        assert(rc.select(100,11,{12000,110}).series[0].rate==143);
    }
    for(unsigned n:{30u,31u,32u}){
        auto c=ready(); auto p=c.select(1000,10);
        assert(p.used>=2 && p.series[0].rate==143 && p.series[1].rate==142);
        p.series[0].tries=1;
        assert(c.feedbackBatch(p,1,n,n,0,11));
        assert(c.streamFallbacks==0 && c.streamCeiling>=2);
        assert((c.select(1000,12).series[0].rate&31)==14);
    }
    for(unsigned n:{7u,8u,16u,32u}){
        auto c=ready(); auto p=c.select(200,10);
        c.boundRetries(p,uint16_t(n*212),15,1023);
        assert(c.feedbackBatch(p,1,n,n,0,11));
        assert((c.select(200,12).series[0].rate&31)>=8);
    }
    auto c=ready();auto p=c.select(1000,10);
    assert(!p.probe && c.feedbackBatch(p,0,0,32,0,11));
    assert(c.streamFallbacks==0);
    assert(c.feedbackBatch(p,0,0,32,0,12));
    assert(c.streamCeiling==1 && c.streamFallbacks==1);
    c.select(1000,262);assert(c.streamCeiling==3);
    for(unsigned dt:{0u,1u,5u,20u}){
        auto a=ready();assert(a.configure(65535,false));a.submitted=129;
        unsigned count=0;
        for(unsigned i=0;i<1600;++i){
            auto t=100+i*dt;auto q=a.select(1400,t);count+=q.probe;
            unsigned j=0;
            while(j+1<q.used && (q.series[j].rate&31)>12)++j;
            assert(a.feedback(q,uint8_t(j),(q.series[j].rate&31)<=12,0,t));
        }
        assert(count>0 && count<=100);
    }
}
static void ba(){
    auto check=[](std::initializer_list<uint8_t> extra,bool ok){
        BA::State s{};unsigned tid=0;bool changed=false;
        uint8_t req[20]={},res[20]={};
        assert(s.request(req,0,1)==9);
        unsigned n=9;for(auto b:extra)req[n++]=b;
        auto answer=s.receiveRequest(req,n,res,changed,tid,1);
        assert((answer==9)==ok && bool(s.rx[0].active)==ok);
        res[0]=3;res[1]=1;res[2]=req[2];res[3]=res[4]=0;
        res[5]=2;res[6]=16;res[7]=res[8]=0;
        for(unsigned i=9;i<n;++i)res[i]=req[i];
        assert(bool(s.response(res,n,2))==ok);
        assert(bool(s.tx.active)==ok && bool(s.tx.pending)!=ok);
    };
    check({},true);check({159,1,1},true);check({159,0},false);
    check({159,1},false);check({159,1,1,159,1,1},false);
    check({1,1,2,159,1,1},true);check({159},false);
    check({1,200},false);check({159,2,1,2},false);check({1,0},true);
}
static void timing(){
    Ath9k::DynAck::State s;
    assert(!s.start(80,60,0)&&s.start(64,300,0));
    s.feed(true,100,1);s.feed(false,110,60);assert(s.samples==0);
    for(unsigned i=0;i<8;++i){
        const uint32_t t=0xfffffff0U+i*1500U;
        s.feed(!(i&1),(i&1)?t+90:t,200+i);
        s.feed(i&1,(i&1)?t:t+90,200+i);
    }
    assert(s.samples==8&&s.mean==90&&!s.wanted(999)&&s.wanted(1000)==98);
    s.applied(98,1000);assert(s.wanted(6000)==300);
    s.reset();assert(!s.active&&!s.wanted(7000));
}
static void radioAndRates(){
    RC::State rc{};assert(rc.configure(65535,false));
    // Static evidence from AR9287 0.1.26.1. MCS 0 was heavily retried.
    const unsigned attempts[]={31819,6186,7173,5600,8708,5454,5195,3448,5698,3026,4185,7998,6803,13394,11781,5489};
    const unsigned acks[]={13735,3159,3883,3267,4753,2667,2729,1612,3026,1598,2364,4773,3720,7878,6287,2697};
    for(unsigned i=0;i<16;++i){
        auto &s=rc.stats[i];s.attempts=attempts[i];s.successes=acks[i];
        s.probability=uint16_t(1024U*acks[i]/attempts[i]);
    }
    auto p=rc.select(1400,10,{12000,100});
    assert(p.used>=2&&p.used<=3);
    for(unsigned j=0;j<p.used;++j)assert(p.series[j].rate!=128);
    assert(rc.reliableRate(1400,{12000,100},~0U,0)==11*4);
    p.series[0].tries=2;p.series[1].tries=2;
    RC::Delivery d{};
    const unsigned m=p.series[0].rate&31U,f=p.series[1].rate&31U;
    assert(rc.feedbackBatch(p,1,6,8,1,11,false,&d));
    assert(d.first[m].attempts==8&&!d.first[m].acks&&d.repeat[m].attempts==8);
    assert(d.repeat[f].attempts==16&&d.repeat[f].acks==6&&!d.first[f].attempts);
    assert(rc.feedbackBatch(p,0,2,2,0,12,true,&d));
    assert(d.first[m].attempts==8&&d.repeat[m].attempts==10&&d.repeat[m].acks==2);
    assert(rc.feedbackBatch(p,0,3,4,0,13,false,&d)&&d.first[m].acks==3);
    assert(!rc.feedbackBatch(p,0,5,4,0,13,false,&d)&&d.first[m].attempts==12);
    RC::Load load{};
    assert(load.budget(0,false,1)==6000&&load.budget(2,false,1)==4000);
    for(unsigned i=1;i<=3;++i)load.observe(100,90,15,i*250);
    assert(load.high(760)&&load.budget(0,false,760)==5250&&load.budget(1,false,760)==4250);
    assert(load.budget(2,true,760)==3000&&!load.high(2500));
    for(unsigned i=1;i<=4;++i)load.observe(100,40,35,750+i*125);
    assert(!load.high(1300));load.observe(10,11,0,1400);assert(!load.valid);
    for(unsigned bytes:{256u,1024u,4096u,8192u})for(unsigned us:{3000u,4250u,6000u}){
        auto q=p;rc.boundRetries(q,uint16_t(bytes),15,1023,100,us);
        unsigned spent=0,cw=15,n=0;
        for(unsigned j=0;j<q.used;++j)for(unsigned k=0;k<q.series[j].tries;++k){
            spent+=Ath9k::HT20::duration(q.series[j].rate,uint16_t(bytes))+100+9*cw/2;
            cw=cw<1023?cw*2+1:1023;++n;
        }
        assert(n&&n<=13&&(n==1||spent<=us));
        for(unsigned j=q.used;j<4;++j)assert(!q.series[j].tries);
    }
    assert(rc.configure(1,false)&&rc.select(1500,15).series[0].rate==128);
    Ath9k::DynAck::State timing;assert(timing.start(64,300,0));
    for(unsigned i=0;i<8;++i){
        timing.feed(true,i*1000,10+i);timing.feed(false,i*1000+(i%2?100:80),10+i);
    }
    assert(timing.jitter>0&&timing.wanted(1100)>timing.mean+8&&timing.wanted(1100)<=300);
    timing.feed(true,9000,7000);timing.feed(false,9100,7000);
    assert(timing.mean==100&&!timing.jitter&&timing.count==1);
    Ath9k::Spectral::Detector radar;radar.begin(1);
    for(unsigned i=0;i<8;++i)assert(!radar.sample((i+(i>3?2:0))*1428U,1,false));
    assert(radar.sample(10*1428U,1,false));radar.begin(0);
    for(unsigned i=0;i<15;++i)assert(!radar.sample(i*1428U,1,false));
    puts("Radio 0.1.28: MCS 0, first/repeat delivery, airtime, load, DynACK and DFS gaps passed");
}
int main(){radioAndRates();adaptive();rates();ba();timing();puts("HT + ADDBA + DynACK OK");}
