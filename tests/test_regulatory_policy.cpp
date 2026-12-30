#include <cassert>
#include <initializer_list>
#include <cstdio>
#include "../Ath9kMac/Hardware/Regulatory/RegulatoryPolicy.hpp"
#include "AR9287Fixtures.hpp"
#include "../Ath9kMac/Hardware/80211/DFSClient.hpp"
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287Regulatory.hpp"
namespace R=Ath9k::Regulatory;
int main(){
    const auto highBand=R::decide5GHz(0x10,"BR",{149,1},40);
    assert(highBand.result==R::Result::Ready&&highBand.cfgCTL==0x10&&highBand.powerLimit==40);
    assert(R::decide5GHz(0x10,"BR",{153,1},20).result==R::Result::InvalidChannel);
    assert(R::decide5GHz(0x10,"BR",{52,0},20).result==R::Result::PassiveOnly);
    assert(R::decide5GHz(0x10,"00",{149,0},20).result==R::Result::PassiveOnly);
    assert(R::decide5GHz(0x64,"BR",{100,0},20).result==R::Result::InvalidChannel);
    assert(R::decide5GHz(0x10,"BR",{144,0},20).result==R::Result::InvalidChannel);
    auto p=R::decide(0x809c,"BR",13,20);
    assert(p.result==R::Result::Ready&&p.cfgCTL==0x30&&p.txMask==0x1fff&&p.powerLimit==20);
    assert(p.countryLimit==60&&p.boardLimit==40&&p.pair==0x52);
    assert(R::decide(0xc09c,"BR",13,20).result==R::Result::Ready);
    assert(R::decide(0x809c,"00",13,20).result==R::Result::PassiveOnly);
    assert(R::decide(0x809c,"US",13,20).result==R::Result::InvalidChannel);
    assert(R::decide(0x8348,"BR",13,20).result==R::Result::InvalidChannel); // US EEPROM 840
    assert(R::decide(0,"BR",13,20).result==R::Result::InvalidChannel);
    assert(R::decide(0x8000,"BR",13,20).result==R::Result::InvalidChannel);
    assert(R::decide(0,"BR",1,20).cfgCTL==0x10);
    assert(R::decide(0x60,"BR",13,20).result==R::Result::PassiveOnly);
    assert(R::decide(0x64,"BR",13,20).result==R::Result::InvalidChannel);
    assert(R::decide(0x66,"BR",13,20).result==R::Result::InvalidChannel);
    assert(R::decide(0x69,"BR",13,20).result==R::Result::InvalidChannel);
    assert(R::decide(0xffff,"BR",1,20).result==R::Result::InvalidEEPROM);
    assert(R::decide(0x809c,"ZZ",1,20).result==R::Result::InvalidCountry);
    assert(R::decide(0x809c,nullptr,1,20).result==R::Result::InvalidCountry);
    assert(R::decide(0x809c,"BRX",1,20).result==R::Result::InvalidCountry);
    assert(R::decide(0x809c,"BR",257,20).result==R::Result::InvalidChannel);
    assert(R::decide(0x809c,"JP",14,20).result==R::Result::InvalidChannel);
    assert(R::decide(0x809c,"BR",1,64).result==R::Result::InvalidPower);
    assert(R::decide(0x809c,"BR",1,0).result==R::Result::InvalidPower);
    assert(R::decide(0x809c,"BR",1,63).powerLimit==40);
    assert(R::decide(0x8348,"BR",1,63).powerLimit==60);
    assert(R::decide5GHz(0x10,"BR",{149,1},64).result==R::Result::InvalidPower);
    assert(R::decide5GHz(0x10,"BR",{52,0},63).result==R::Result::PassiveOnly);
    const auto automatic=R::decide5GHz(0x10,"BR",{149,1},63);
    assert(automatic.result==R::Result::Ready&&automatic.powerLimit<=automatic.boardLimit&&
        automatic.powerLimit<=automatic.countryLimit&&automatic.powerLimit>40);
    assert(R::decide(0x809c,"BR",1,40).powerLimit==40);
    auto board=calibratedBoard();board.regulatoryDomain[0]=0x809c;
    R::Decision decision;Ath9k::AR9287PowerControl::Plan plan;
    assert(Ath9k::AR9287Regulatory::prepare(board,"BR",1,20,decision,plan)==R::Result::MissingCTL);
    for(unsigned i=0;i<3;++i)board.ctl[i].index=uint8_t(0x30U|(i==0?1U:i==1?2U:5U));
    assert(Ath9k::AR9287Regulatory::prepare(board,"BR",13,20,decision,plan)==R::Result::Ready);
    for(auto v:plan.ht20)assert(v<=14); // preserved 10-dBm total, minus two-chain correction
    assert(!plan.transmitAllowed); // A valid plan never grants MMIO/DMA authority.
    assert(Ath9k::AR9287Regulatory::prepare(board,"BR",1,40,decision,plan)==R::Result::Ready);
    assert(plan.scaledLimit==34);
    for(auto v:plan.ht20)assert(v==26); // EEPROM target, below requested 34 per chain.
    for(unsigned mode=0;mode<3;++mode)for(unsigned chain=0;chain<2;++chain)
        for(auto &edge:board.ctl[mode].edges[chain])if(edge.channelBin!=0xff)edge.control=0x58; // CTL 24
    assert(Ath9k::AR9287Regulatory::prepare(board,"BR",1,40,decision,plan)==R::Result::Ready);
    for(auto v:plan.ht20)assert(v==24); // CTL remains enforced when the request rises.
    assert(Ath9k::AR9287Regulatory::prepare(board,"BR",1,2,decision,plan)==R::Result::InsufficientPowerBudget);
    assert(!plan.registers.count&&!plan.transmitAllowed&&plan.result!=Ath9k::AR9287PowerControl::Result::OK);
    board.antennaGain[0]=15;
    assert(Ath9k::AR9287Regulatory::prepare(board,"BR",1,20,decision,plan)==R::Result::InsufficientPowerBudget);
    board.antennaGain[0]=0;board.opCapFlags=0;
    assert(Ath9k::AR9287Regulatory::prepare(board,"BR",1,20,decision,plan)==R::Result::InvalidCalibration);
    {
        namespace P=Ath9k::AR9287PowerControl;
        namespace A=Ath9k::AR9287Regulatory;
        A::Coverage coverage;auto b=calibratedBoard();b.regulatoryDomain[0]=0x809c;
        for(unsigned i=0;i<3;++i)b.ctl[i].index=uint8_t(0x30U|(i==0?1U:i==1?2U:5U));
        A::coverage(b,"BR",20,coverage,plan);
        assert(coverage.countryRX==0x1fff&&coverage.countryTX==0x1fff&&coverage.rx==0x1fff&&coverage.tx==0x1fff);
        assert(!coverage.rejectedRX&&!coverage.rejectedTX&&!plan.registers.count&&!plan.transmitAllowed);
        A::coverage(b,"00",20,coverage,plan);assert(coverage.rx==0x1fff&&coverage.tx==0x7ff); // NO-IR remains.
        for(unsigned i=0;i<3;++i){auto *e=b.ctl[i].edges[1];e[1].channelBin=162;e[2].channelBin=e[3].channelBin=0;}
        A::coverage(b,"BR",20,coverage,plan);
        assert(coverage.rx==0x7ff&&coverage.tx==0x7ff&&coverage.rejectedRX==0x1800&&coverage.rejectedTX==0x1800);
        assert(coverage.power[10]==P::Result::OK&&coverage.power[11]==P::Result::InvalidCTL&&coverage.power[12]==P::Result::InvalidCTL);
        assert(!plan.registers.count&&!plan.transmitAllowed); // No stale applyable plan.
        A::coverage(b,"US",20,coverage,plan);assert(coverage.rx==0x7ff&&coverage.tx==0x7ff&&!coverage.rejectedRX);
        A::coverage(b,"ZZ",20,coverage,plan);assert(!coverage.rx&&!coverage.tx&&!coverage.countryRX);
        for(unsigned i=0;i<3;++i)b.ctl[i].edges[1][0].channelBin=0;
        A::coverage(b,"BR",20,coverage,plan);assert(!coverage.rx&&!coverage.tx&&coverage.rejectedRX==0x1fff);
        b=calibratedBoard();b.regulatoryDomain[0]=0x809c; // FCC records, ETSI country domain.
        A::coverage(b,"BR",20,coverage,plan);assert(coverage.rx==0x1fff&&!coverage.tx&&coverage.rejectedTX==0x1fff);
    }
    static_assert(R::dfsMask5GHz()==0x7fff0U,"15 DFS centers");
    assert(!Ath9kChannelIsDFS(1)&&!Ath9kChannelIsDFS(54)&&!Ath9kChannelIsDFS(144));
    assert(Ath9kChannelIsDFS(52)&&Ath9kChannelIsDFS(140)&&!Ath9kChannelIsDFS(149));
    for(auto empty:{0U,0x4000U,0x8000U})
        assert(R::decide5GHz(uint16_t(empty),"BR",{100,0},40,true).result!=R::Result::Ready);
    const auto client=R::decide5GHz(0x10,"BR",{100,0},63,true);
    assert(client.result==R::Result::Ready&&client.powerLimit==20&&!(client.txMask5GHz&R::dfsMask5GHz()));
    assert(R::decide5GHz(0x10,"BR",{100,1},40,true).result!=R::Result::Ready);
    assert(R::decide5GHz(0x10,"BR",{52,0},40,true).result!=R::Result::Ready);
    assert(R::decide5GHz(0x10,"DE",{100,0},40,true).result!=R::Result::Ready);
    assert(R::decide5GHz(0x60,"BR",{100,0},40,true).result!=R::Result::Ready);
    Ath9k::DFSClient::Guard guard;
    guard.tune(100,20,20);
    assert(!guard.live(21)&&guard.renew(23)&&guard.live(24)&&!guard.live(1023)&&!guard.renew(1023));
    guard.vacate(100,1024,"radar",true);
    guard.reset();
    assert(!guard.clear(100,1801023)&&guard.clear(100,1801024)&&guard.clear(104,1024));
    unsigned dfsCases=0;
    for(const auto &country:R::Tables::countries)for(unsigned i=0;i<Ath9kChannels5GHz;++i){
        const auto channel=Ath9kChannelAt(Ath9kChannels2GHz+i);
        if(!Ath9kChannelIsDFS(channel))continue;
        const auto decision=R::decide5GHz(0x10,country.alpha2,{channel,0},63);
        assert(decision.result!=R::Result::Ready&&!(decision.txMask5GHz&(1U<<i)));
        ++dfsCases;
    }
    std::printf("DFS policy: %u passive or unavailable country/channel pairs passed\n",dfsCases);
    unsigned cases=0;
    for(const auto &country:R::Tables::countries)for(unsigned ch=1;ch<=13;++ch)
        for(unsigned power=1;power<=63;++power){
            const auto decision=R::decide(0x809c,country.alpha2,ch,power);
            if(decision.result==R::Result::Ready){
                assert((decision.txMask&(1U<<(ch-1)))&&(decision.rxMask&(1U<<(ch-1))));
                assert(decision.powerLimit<=power&&decision.powerLimit<=decision.countryLimit&&decision.powerLimit<=decision.boardLimit);
                assert((decision.txMask&~country.txMask)==0);
            }
            ++cases;
        }
    std::printf("Regulatory policy: %u country/channel/power intersections, EEPROM country/pair/world, NO-IR, unsupported inputs and preserved ceiling passed\n",cases);
}
