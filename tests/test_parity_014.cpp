// Testes locais de comportamento, sem hardware. Compilar com -I<caminho de Ath9kMac>.
#include "../Ath9kMac/Hardware/80211/HTRateControl.hpp"
#include "../Ath9kMac/Hardware/80211/RadioDiscovery.hpp"
#include <cstdio>
#include "../Ath9kMac/Hardware/80211/Station.hpp"
#include <cstring>
#include <cassert>
#include <initializer_list>
using namespace Ath9k;
static void rates(bool sgi,unsigned mask,unsigned top){
    HTRateControl::State rc{};
    assert(rc.configure(mask,sgi));
    unsigned count[24]={},n=0;unsigned chosen=0;
    // Primeira fase: somente os MCS 0..top têm confirmação.
    // Segunda fase: preservar esse modelo e contar a cobertura da amostragem.
    for(unsigned k=1;k<=12000;k++){
        auto p=rc.select(1400,k);
        assert(p.used);
        if(k>2400 && p.probe){count[p.series[0].rate&31]++;n++;}
        if(k==2400)chosen=rc.best;
        unsigned last=0;
        while(last+1<p.used && (p.series[last].rate&31U)>top)last++;
        assert(rc.feedback(p,last,(p.series[last].rate&31U)<=top,0,k));
    }
    if(mask==255&&top==3)assert(n==9600/20&&count[5]&&count[6]&&count[7]);
    printf("HT20 mask=%04x SGI=%d threshold=%u best=%u->%u probes=%u",mask,sgi,top,chosen,rc.best,n);
    for(unsigned i=0;i<24;i++)if(count[i])printf(" MCS%u=%u",i,count[i]);
    puts("");
}
int main(){
    rates(false,255,3);rates(true,255,3);rates(true,255,5);rates(true,65535,7);
    uint8_t p[256]={}; p[0]=0x80;std::memset(p+4,255,6);p[10]=p[16]=2;p[15]=p[21]=9;p[32]=100;p[34]=0x11;
    const uint8_t ies[]={0,3,'a','b','c',1,4,0x82,0x84,0x8b,0x96,5,4,0,2,0,0,
       48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0,3,1,6};
    std::memcpy(p+36,ies,sizeof(ies));
    RadioDiscovery::Announcement a{};
    for(auto n:{sizeof(ies),sizeof(ies)-3}){
        const bool ok=RadioDiscovery::parse(p,36+n,6,-48,1000,a);
        assert(ok&&a.bss.channel==6&&a.missingChannel==(n<sizeof(ies)));
        assert(bool(a.bss.flags&Ath9kBSSChannelProvisional)==a.missingChannel);
        printf("WPA2-CCMP, tuned=6 DS=%d HTop=0 visible=%d missingChannel=%d adjacent=%d\n",
          n==sizeof(ies),ok,a.missingChannel,a.adjacent);
    }
    // Country + power constraint. Ignore stale, foreign and provisional hints.
    const uint8_t country[]={7,6,'B','R',' ',1,13,14,32,1,3};
    p[35]=1;std::memcpy(p+36+sizeof(ies),country,sizeof(country));
    assert(RadioDiscovery::parse(p,36+sizeof(ies)+sizeof(country),6,-48,1000,a));
    RadioDiscovery::Cache cache;
    cache.observe(a.bss,nullptr,a.power);
    assert(cache.cappedPower(p+16,6,"BR",1000,40)==22);
    assert(cache.cappedPower(p+16,6,"BR",1000,18)==18);
    assert(cache.cappedPower(p+16,6,"BR",31001,40)==40);
    assert(cache.cappedPower(p+16,6,"US",1000,40)==40);
    assert(cache.cappedPower(p+16,5,"BR",1000,40)==40);
    p[35]=0;
    // Beacon de laboratório com RSNE SAE/CCMP, PMF e RSNXE H2E.
    const uint8_t sae[]={0,3,'a','b','c',1,4,0x82,0x84,0x8b,0x96,3,1,6,5,4,0,2,0,0,
        48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,8,0xc0,0,244,1,0x20,50,1,0xfb};
    std::memcpy(p+36,sae,sizeof(sae));
    for(bool selected:{false,true})for (auto n:{sizeof(sae)-3,sizeof(sae)}) {
        Station::State st{};st.config.secure=st.config.enabled=st.config.externalMLME=true;
        st.config.externalSAE=selected;st.config.channel=6;st.config.ssidLength=3;
        std::memcpy(st.config.bssid,p+16,6);std::memcpy(st.config.ssid,"abc",3);st.enable();
        const bool visible=RadioDiscovery::parse(p,36+n,6,-48,1000,a);
        const bool ok=st.beacon(p,36+n,1000);
        assert(visible && ok==(selected||n<sizeof(sae)));
        if(ok)assert(st.rateCount==4);
        printf("SAE, H2E-only selector=%d visible=%d acceptedByStation=%d rateCount=%u\n",
            n==sizeof(sae),visible,ok,unsigned(st.rateCount));
    }
    std::memcpy(p+36,ies,sizeof(ies));
    for(int extended:{0,1}) {
        const uint8_t csa[]={37,3,1,11,2};
        const uint8_t ecsa[]={60,4,1,81,11,2};
        const size_t add=extended?sizeof(ecsa):sizeof(csa);
        std::memcpy(p+36+sizeof(ies),extended?ecsa:csa,add);
        assert(RadioDiscovery::parse(p,36+sizeof(ies)+add,6,-48,1000,a));
        assert(a.csa&&a.nextChannel==11&&a.quiet&&a.count==2);
        printf("Channel change IE=%u parsed=%d target=%u quiet=%d count=%u\n",
              extended?60:37,a.csa,unsigned(a.nextChannel),a.quiet,unsigned(a.count));
    }
    // Ethernet IPv4, DSCP EF, sem TSPEC. AC_VI continua livre nos dois casos.
    Station::State sta{};sta.phase=Station::Phase::Associated;sta.wmmActive=true;
    uint8_t ip[64]={},wire[100]={};ip[0]=0x02;ip[6]=sta.config.mac[0]=0x02;
    ip[11]=sta.config.mac[5]=3;ip[12]=8;ip[14]=0x45;ip[15]=46U<<2;
    sta.htPeer.ac[WMM::VO].admission=true;
    for(int require:{0,1}){
        sta.htPeer.ac[WMM::BE].admission=sta.htPeer.ac[WMM::BK].admission=bool(require);
        const size_t n=sta.encapsulate(ip,sizeof(ip),wire,sizeof(wire));
        assert(n&&wire[24]==5);
        printf("WMM VO ACM=1 VI ACM=0 BE/BK ACM=%d initialTid=%u selectedTid=%d encodedBytes=%zu\n",
               require,unsigned(WMM::classify(ip,sizeof(ip))),n?int(wire[24]):-1,n);
    }
}
