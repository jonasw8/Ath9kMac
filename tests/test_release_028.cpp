#include <initializer_list>
#include <cassert>
#include <cstdio>
#include "HTRateControl.hpp"
#include "DFSClient.hpp"
#include "Spectral.hpp"
#include "DynAck.hpp"
#include "BlockAck.hpp"
using namespace Ath9k::HTRateControl;

static void result(State& s, unsigned mcs, unsigned ok, unsigned sent, unsigned t) {
    Plan p{};
    p.length=1000;p.used=1;p.series[0].rate=uint8_t(0x80+mcs);p.series[0].tries=1;
    assert(s.feedbackBatch(p,0,ok,sent,0,t));
}
static int cacheChecks();
static void sessionCheck();
int main(){
    Ath9k::DFSClient::Guard guard;
    guard.vacate(52,10000,"radar",true);guard.vacate(52,1,"old",true);
    guard.reset();assert(!guard.clear(52,1800002)&&guard.clear(52,1810000));
    Ath9k::Spectral::Staggered train;
    const Ath9k::Spectral::Pattern pattern{2,5,2,5,300,600,5};
    for(unsigned i=0;i<12;++i)assert(!train.sample(pattern,i*400,1));
    assert(!train.started&&!train.used);
    Load load;
    for(unsigned i=0;i<4;++i)load.observe(1000,900,20,250*i,800);
    assert(!load.high(800)&&load.busy==8);
    load.observe(1000,900,20,1000,1100);assert(!load.valid);
    Ath9k::DynAck::State dyn;
    assert(dyn.start(40,300,100)&&!dyn.silent(5099)&&dyn.silent(5100));
    dyn.feed(false,160,5101);dyn.feed(true,100,5101);
    assert(!dyn.silent(5102)&&dyn.count==1&&dyn.mean==60);
    dyn.reset();assert(!dyn.silent(100000));
    sessionCheck();
    cacheChecks();
    for(unsigned ok:{7u,8u}){
        State s{};assert(s.configure(0xff,false));
        result(s,0,0,32,10);
        result(s,7,ok,32,11);
        for(unsigned round=0;round<=2;round++){
            auto plan=s.select(1000,15,{},true,round);
            assert(plan.used&&!plan.probe);
            unsigned mcs=plan.series[0].rate&31;
            printf("release28 MCS0=0/32 MCS7=%u/32 round=%u primary=MCS%u used=%u\n",ok,round,mcs,plan.used);
            assert(mcs==7);
        }
    }
    Ath9k::BlockAck::BatchControl b{};
    b.observe(64,32,16,10);b.observe(64,32,16,30);
    assert(b.limit(64)==16);
    for(unsigned t=130;t<=2130;t+=100)b.refresh(t);
    assert(b.limit(64)==16);
    printf("release28 cap after 2100 ms without eligible feedback = %u\n",b.limit(64));
    b.refresh(4131);assert(b.limit(64)==32);
}

#include "RadioDiscovery.hpp"
static int cacheChecks(){
    using namespace Ath9k::RadioDiscovery;
    Cache c{};
    Ath9kControlBSS a{};
    a.ssidLength=1;a.ssid[0]='x';a.bssid[0]=2;a.bssid[5]=1;a.channel=1;a.rssi=-40;a.seenMs=100;
    PowerHint h{};const uint8_t ie[]={'B','R',' ',1,11,15};
    h.decode(ie,sizeof(ie),1,3);assert(h.ceiling==24);
    c.observe(a,nullptr,h);
    auto apLimit=[&]{return c.cappedPower(a.bssid,1,"BR",105,40);};
    assert(apLimit()==24);
    a.seenMs=101;c.observe(a);
    assert(apLimit()==24);
    assert(c.cappedPower(a.bssid,1,"BR",30101,40)==40);
    printf("release28 cache ceiling with hint=24, absent on next observation=%u (half-dBm)\n",apLimit());
    Ath9kControlRequest q{};q.ssidLength=1;q.ssid[0]='x';q.bssid[0]=2;q.bssid[5]=1;
    Ath9kControlBSS b=a;b.seenMs=22100;b.bssid[5]=2;b.rssi=-50;
    c.observe(b);
    RoamGuard guard;
    assert(!guard.ready(&b,-80,22100)&&!guard.ready(&b,-80,22150));
    for(unsigned i=0;i<5;++i)assert(!guard.ready(&b,-80,22600));
    b.seenMs+=250;assert(!guard.ready(&b,-80,22600));
    b.seenMs+=250;assert(guard.ready(&b,-80,22600));
    assert(!guard.ready(&b,-55,22700)&&!guard.observations);
    assert(!guard.ready(&b,-80,25000));
    const auto *first=c.best(q,Ath9kChannelBit(1),22100,true);
    const auto *later=c.best(q,Ath9kChannelBit(1),30102);
    assert(first&&later&&same(first->bssid,b.bssid,6)&&same(later->bssid,b.bssid,6));
    printf("release28 roaming candidate at 22100 ms=%u, at 30102 ms=%u\n",first->bssid[5],later->bssid[5]);
    b.seenMs=30200;c.observe(b,nullptr,h);
    b.channel=6;b.seenMs++;c.observe(b);
    assert(c.cappedPower(b.bssid,6,"BR",30202,40)==40);
    b.seenMs++;h.ceiling=0;c.observe(b,nullptr,h);
    q.powerLimitTwiceDb=40;
    assert(!c.best(q,Ath9kChannelBit(6),30203,true,"BR"));
    c.clear();assert(!c.count);
    return 0;
}

static void sessionCheck(){
    using BA=Ath9k::BlockAck::State;
    BA b{};uint8_t q[9]={};
    assert(b.request(q,0,10)==9);
    uint8_t a[9]={3,1,q[2],0,0,2,16,0,0};
    assert(!b.response(a,9,500)&&!b.tx.pending&&!b.tx.active);
    assert(b.request(q,0,510)==9);
    assert(!b.response(a,9,511));a[2]=q[2];
    assert(b.response(a,9,515));
    assert(b.tx.active);
    uint8_t del[6]={};BA::deletion(del,0,false);
    unsigned tid=0;bool origin=true;
    assert(b.receiveDelete(del,6,tid,origin,520));
    assert(!origin&&!b.tx.active&&b.tx.disabled);
    assert(!b.request(q,1,1519));
    assert(b.request(q,1,1520)&&b.renegotiations==1);
    a[2]=q[2];a[3]=37;
    assert(b.response(a,9,1521)&&!b.request(q,1,3520)&&b.request(q,1,3521));
    a[2]=q[2];a[3]=38;
    assert(b.response(a,9,3522)&&!b.request(q,1,60000));
    printf("release28 late ADDBA rejected, peer DELBA cooldown, transient and permanent refusals passed\n");
}
