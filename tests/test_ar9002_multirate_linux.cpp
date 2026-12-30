#include "../Ath9kMac/Hardware/TX/AR9002TX.hpp"
#include "../Ath9kMac/Hardware/80211/LegacyRateControl.hpp"
#include "../Ath9kMac/Hardware/80211/HT20.hpp"
#include "linux_reference/AR9002TXReference.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <initializer_list>
namespace T=Ath9k::AR9002TX;
namespace R=Ath9k::LegacyRateControl;
namespace L=LinuxTXReference;
static void match(const T::Parameters &p){
    T::Descriptor actual;assert(T::build(actual,p));
    L::ar5416_desc expected={};L::ath_hw hw;L::ath_tx_info info={};
    info.is_first=info.is_last=true;info.buf_addr[0]=p.bufferDMA;info.buf_len[0]=p.length+p.headerPadding;
    info.pkt_len=p.length+4;info.link=p.nextDescriptorDMA;
    info.flags=(p.interrupt?ATH9K_TXDESC_INTREQ:0)|ATH9K_TXDESC_CLRDMASK|(p.noACK?ATH9K_TXDESC_NOACK:0);
    if(p.aggregate){info.aggr=p.aggregateFirst?L::AGGR_BUF_FIRST:p.aggregateLast?L::AGGR_BUF_LAST:L::AGGR_BUF_MIDDLE;
        info.aggr_len=p.aggregateLength;info.ndelim=p.delimiters;}
    info.keyix=0xff;info.dur_update=p.durationUpdate;info.rtscts_rate=p.protectionRate;
    if(p.rtsProtect)info.flags|=ATH9K_TXDESC_RTSENA;
    if(p.ctsProtect)info.flags|=ATH9K_TXDESC_CTSENA;
    for(unsigned j=0;j<4;++j){const auto tries=j?p.fallbackTries[j-1]:p.tries;
        if(!tries)continue;
        info.rates[j].Tries=tries;info.rates[j].Rate=j?p.fallbackRates[j-1]:p.rate;
        info.rates[j].ChSel=p.chains;info.txpower[j]=p.power;
        info.rates[j].PktDuration=p.durations[j];
        info.rates[j].RateFlags=(p.protectedSeries[j]?ATH9K_RATESERIES_RTS_CTS:0)|(p.shortGI?ATH9K_RATESERIES_HALFGI:0);}
    L::ar9002_set_txdesc(&hw,&expected,&info);assert(!memcmp(&actual,&expected,sizeof(actual)));
    for(unsigned j=0;j<4;++j)if(j==0||p.fallbackTries[j-1]){
        actual.status[9]=1U|(j<<21);actual.status[1]=0x301;
        const auto c=T::complete(actual);assert(c.done&&c.acked&&c.rateIndex==j&&c.retries==3);}
}
int main(){
    unsigned cases=0;
    for(uint16_t length:{uint16_t(24),uint16_t(64),uint16_t(1532),uint16_t(2048)})
        for(unsigned a=3;a<12;++a)for(unsigned b=2;b<a;++b)for(unsigned c=1;c<b;++c)for(unsigned d=0;d<c;++d)
            for(uint8_t chains:{uint8_t(1),uint8_t(3)}){
                T::Parameters p;p.bufferDMA=0x40000;p.length=length;p.rate=R::codes[a];p.tries=2;p.chains=chains;
                p.fallbackRates[0]=R::codes[b];p.fallbackRates[1]=R::codes[c];p.fallbackRates[2]=R::codes[d];
                p.fallbackTries[0]=2;p.fallbackTries[1]=2;p.fallbackTries[2]=1;
                for(bool interrupt:{false,true})for(uint32_t next:{0U,0x50000U}){
                    p.power=uint8_t(cases%64);p.interrupt=interrupt;p.nextDescriptorDMA=next;
                    for(unsigned policy=0;policy<3;++policy){
                        p.durationUpdate=true;p.rtsProtect=policy==1;p.ctsProtect=policy==2;
                        p.protectionRate=policy?0x1b:0;
                        for(unsigned j=0;j<4;++j){const auto code=j?p.fallbackRates[j-1]:p.rate;
                            p.durations[j]=Ath9k::LegacyTXPolicy::duration(code,uint16_t(p.length+4));
                            p.protectedSeries[j]=policy==1||(policy==2&&!Ath9k::LegacyTXPolicy::cck(code));}
                        match(p);++cases;
                    }
                }
            }
    for(uint16_t length:{uint16_t(34),uint16_t(128),uint16_t(1550)})for(unsigned m=0;m<16;++m)
        for(bool sgi:{false,true})for(unsigned kind=0;kind<4;++kind){
            T::Parameters p;p.length=length;p.bufferDMA=0x40000;p.rate=uint8_t(0x80+m);p.tries=2;p.headerPadding=2;p.shortGI=sgi;
            p.fallbackRates[0]=0x80;p.fallbackTries[0]=2;p.durationUpdate=true;
            p.durations[0]=Ath9k::HT20::duration(p.rate,uint16_t(length+4),sgi);p.durations[1]=Ath9k::HT20::duration(0x80,uint16_t(length+4),sgi);
            p.aggregate=kind!=0;p.aggregateFirst=kind==1;p.aggregateLast=kind==3;p.aggregateLength=p.aggregate?4096:0;p.delimiters=p.aggregate?60:0;
            p.nextDescriptorDMA=kind==3?0:0x50000;match(p);++cases;
        }
    for(unsigned bytes:{16384U,24576U,32767U,65535U}){
        T::Parameters p;p.length=1510;p.bufferDMA=0x40000;p.rate=0x8f;p.tries=2;p.headerPadding=2;
        p.aggregate=p.aggregateFirst=true;p.aggregateLength=uint16_t(bytes);p.nextDescriptorDMA=0x50000;match(p);
    }
    T::Descriptor descriptor;T::Parameters bad;bad.bufferDMA=0x40000;bad.length=64;
    bad.rate=0x87;bad.aggregate=true;bad.aggregateLength=128;
    const char *failure=nullptr;
    assert(!T::build(descriptor,bad,&failure)&&failure&&!strcmp(failure,"aggregate-missing-qos-padding"));
    bad.headerPadding=2;bad.noACK=true;
    assert(!T::build(descriptor,bad,&failure)&&failure&&!strcmp(failure,"aggregate-no-ack"));
    bad.noACK=false;assert(T::build(descriptor,bad,&failure)&&!failure);
    bad=T::Parameters();bad.bufferDMA=0x40000;bad.length=64;
    bad.fallbackTries[1]=2;bad.fallbackRates[1]=0x1b;assert(!T::build(descriptor,bad));
    bad=T::Parameters();bad.bufferDMA=0x40000;bad.length=64;bad.fallbackTries[0]=16;bad.fallbackRates[0]=0x1b;
    assert(!T::build(descriptor,bad));bad.fallbackTries[0]=2;bad.fallbackRates[0]=0;assert(!T::build(descriptor,bad));
    bad=T::Parameters();bad.bufferDMA=0x40000;bad.length=64;bad.nextDescriptorDMA=3;assert(!T::build(descriptor,bad));
    uint32_t dma[T::kMaximumBatch],buf[T::kMaximumBatch];
    for(unsigned i=0;i<T::kMaximumBatch;++i){dma[i]=0x10000+i*4096;buf[i]=dma[i]+2048;}
    assert(T::validateSlots(dma,buf,T::kMaximumBatch));
    assert(!T::validateSlots(nullptr,buf,1)&&!T::validateSlots(dma,buf,0)&&!T::validateSlots(dma,buf,T::kMaximumBatch+1));
    auto old=buf[5];buf[5]=dma[4];assert(!T::validateSlots(dma,buf,16));buf[5]=old;
    old=dma[0];dma[0]=0xffffffc0;assert(!T::validateSlots(dma,buf,1));dma[0]=old;
    buf[0]=0xfffff800;assert(T::validateSlots(dma,buf,1));buf[0]=0xfffff804;assert(!T::validateSlots(dma,buf,1));
    std::printf("Linux original ar9002_set_txdesc: %u complete four-rate images with null/linked tails and interrupt flags matched; final-series, malformed fallback/link, mapping alias and 4-GiB guards passed\n",cases);
}
