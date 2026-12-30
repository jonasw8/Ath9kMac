#include <cassert>
#include <cstdio>
#include <cstring>
#include <random>
#include "AR9287Fixtures.hpp"
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287PowerControl.hpp"
#include "linux_reference/AR9287Reference.hpp"
namespace R=Ath9k::AR9287RFSetup;
namespace P=Ath9k::AR9287PowerControl;
namespace L=LinuxAR9287Reference;
static void apply(uint32_t *regs,const Ath9k::RegisterPlan &p) {
    for (size_t i=0;i<p.count;++i) {
        const auto &o=p.entries[i];assert(o.offset<65536);
        regs[o.offset/4]=Ath9k::RegisterPlan::apply(regs[o.offset/4],o);
    }
}
static int getSpur(L::ath_hw *a,int i,bool) {return a->spurs[i];}
static int getEEP(L::ath_hw *a,int) {return a->tempSlope;}
static void compare(const uint32_t *ours,const uint32_t *ref,unsigned sample) {
    for (unsigned i=0;i<16384;++i) if (ours[i]!=ref[i]) {
        fprintf(stderr,"Linux mismatch sample=%u reg=0x%x ours=%08x ref=%08x\n",sample,i*4,ours[i],ref[i]);
        assert(false);
    }
}
static void copyBoard(L::ar9287_eeprom &e,const Ath9k::AR9287Calibration::Decoded &b) {
    for (unsigned i=0;i<3;++i) {
        e.calTargetPowerCck[i].bChannel=b.cck[i].channelBin;
        e.calTargetPower2G[i].bChannel=b.ofdm[i].channelBin;
        e.calTargetPower2GHT20[i].bChannel=b.ht20[i].channelBin;
        for (unsigned j=0;j<8;++j) {
            if (j<4) {e.calTargetPowerCck[i].tPow2x[j]=b.cck[i].powerTwiceDb[j];e.calTargetPower2G[i].tPow2x[j]=b.ofdm[i].powerTwiceDb[j];}
            e.calTargetPower2GHT20[i].tPow2x[j]=b.ht20[i].powerTwiceDb[j];
        }
    }
    for (unsigned i=0;i<b.ctlCount;++i) {
        e.ctlIndex[i]=b.ctl[i].index;
        for (unsigned c=0;c<2;++c) for (unsigned j=0;j<4;++j) {
            e.ctlData[i].ctlEdges[c][j].bChannel=b.ctl[i].edges[c][j].channelBin;
            e.ctlData[i].ctlEdges[c][j].ctl=b.ctl[i].edges[c][j].control;
        }
    }
}
static uint32_t packed(const int16_t *rates,unsigned a,unsigned b,unsigned c,unsigned d) {
    return uint32_t((rates[a]+10)&63) | (uint32_t((rates[b]+10)&63)<<8) |
        (uint32_t((rates[c]+10)&63)<<16) | (uint32_t((rates[d]+10)&63)<<24);
}
int main() {
    std::mt19937 rng(928740);L::Ops ops{getSpur,getEEP};
    unsigned rfCases=0,powerCases=0;
    for (unsigned ch=1;ch<=13;++ch) for (int offset=-12;offset<=12;++offset) {
        auto b=calibratedBoard();const uint16_t mhz=Ath9k::AR9287ChannelPlan::frequencyMHz(uint8_t(ch));
        b.spurCount=1;b.spurs[0].channel=uint16_t((mhz-2300+offset)*10);
        L::ath_hw ref;ref.eep_ops=&ops;
        uint32_t ours[16384];for (unsigned i=0;i<16384;++i) ref.regs[i]=ours[i]=rng();
        for (unsigned i=0;i<5;++i) ref.spurs[i]=b.spurs[i].channel;
        L::ath9k_channel channel{mhz};
        L::ar5008_hw_set_delta_slope(&ref,&channel);L::ar9002_hw_spur_mitigate(&ref,&channel);
        R::Plan p;assert(R::prepare(b,mhz,p));apply(ours,p.registers);compare(ours,ref.regs,rfCases++);
        assert(p.spurSelected==(offset>-10 && offset<10));
    }
    for (uint8_t revision=1;revision<=4;++revision) {
        L::ath_hw ref;ref.revision=revision;uint32_t ours[16384];
        for (unsigned i=0;i<16384;++i) ref.regs[i]=ours[i]=rng();
        L::ar9002_hw_enable_async_fifo(&ref);
        Ath9k::RegisterPlan p;assert(R::prepareAsyncFIFO(revision,p));apply(ours,p);compare(ours,ref.regs,rfCases++);
        assert(R::clockMHz(revision)==(revision>=3 ? 117U : 44U));
        assert(R::prepareMAC(revision,0x12e0002b,44U*363U,p));
        apply(ours,p);
        const uint32_t clk=R::clockMHz(revision);
        assert(ours[0x1030/4]==8U*clk && ours[0x1070/4]==9U*clk);
        assert((ours[0x8014/4]&0x3fff)==64U*clk);
        assert(((ours[0x8014/4]>>16)&0x3fff)==48U*clk);
        assert((ours[0x801c/4]&127)==clk-1);
        assert(ours[0x10b0/4]==363U*clk);
    }
    for (unsigned sample=0;sample<260;++sample) {
        auto b=calibratedBoard();const uint16_t mhz=uint16_t(2412+5*(sample%13));
        b.antennaGain[0]=int8_t(rng()%6);b.antennaGain[1]=int8_t(rng()%6);
        b.temperatureSlope=int8_t((sample%2) ? 8 : -8);
        for (unsigned i=0;i<3;++i) {
            for (unsigned r=0;r<8;++r) {
                if (r<4) {b.cck[i].powerTwiceDb[r]=uint8_t(16+rng()%28);b.ofdm[i].powerTwiceDb[r]=uint8_t(16+rng()%28);}
                b.ht20[i].powerTwiceDb[r]=uint8_t(16+rng()%28);
            }
            for (unsigned c=0;c<2;++c) b.calibration[c][i].raw[0]=uint8_t(int(rng()%48)-16);
            b.ctl[i].edges[1][0].control=uint8_t((rng()%2 ? 64 : 0)|(10+rng()%32));
            b.ctl[i].edges[1][1].control=uint8_t(10+rng()%32);
        }
        P::Policy policy;policy.cfgCtl=sample%2 ? 0xe0 : 0x10;policy.powerLimitTwiceDb=uint8_t(rng()%51);
        P::Plan p;assert(P::prepare(b,mhz,policy,p)==P::Result::OK);assert(!p.transmitAllowed);
        L::ath_hw ref;ref.eep_ops=&ops;copyBoard(ref.eeprom.map9287,b);
        L::ath9k_channel channel{mhz};int16_t rates[L::Ar5416RateSize]={};
        const uint8_t antenna=uint8_t(b.antennaGain[0]>b.antennaGain[1] ? b.antennaGain[0] : b.antennaGain[1]);
        L::ath9k_hw_set_ar9287_power_per_rate_table(&ref,&channel,rates,policy.cfgCtl,antenna,policy.powerLimitTwiceDb);
        for (unsigned i=0;i<4;++i) {assert(p.cck[i]==rates[i==0?L::rate1l:(i==1?L::rate2l:(i==2?L::rate5_5l:L::rate11l))]);}
        for (unsigned i=0;i<8;++i) assert(p.ht20[i]==rates[L::rateHt20_0+i]);
        uint32_t ours[16384];for (unsigned i=0;i<16384;++i) ref.regs[i]=ours[i]=rng();
        apply(ours,p.registers);
        // Original Linux OLPC reference power and chain enable writes.
        L::cal_data_op_loop_ar9287 raw[3];
        for (unsigned c=0;c<2;++c) {
            for (unsigned i=0;i<3;++i) std::memcpy(&raw[i],b.calibration[c][i].raw,40);
            int8_t power=0;L::ar9287_eeprom_get_tx_gain_index(&ref,&channel,raw,b.pierBins,3,&power);
            assert(power==p.referencePower[c]);L::ar9287_eeprom_olpc_set_pdadcs(&ref,power,uint16_t(c));
        }
        ref.regs[0xa258/4]=(ref.regs[0xa258/4]&~0x003fc000U)|0x00014000U; // xpdGain=3 => gains 1,0; n=2
        ref.regs[0x9934/4]=packed(rates,L::rate6mb,L::rate9mb,L::rate12mb,L::rate18mb);
        ref.regs[0x9938/4]=packed(rates,L::rate24mb,L::rate36mb,L::rate48mb,L::rate54mb);
        ref.regs[0xa234/4]=packed(rates,L::rate1l,L::rateXr,L::rate2l,L::rate2s);
        ref.regs[0xa238/4]=packed(rates,L::rate5_5l,L::rate5_5s,L::rate11l,L::rate11s);
        ref.regs[0xa38c/4]=packed(rates,L::rateHt20_0,L::rateHt20_1,L::rateHt20_2,L::rateHt20_3);
        ref.regs[0xa390/4]=packed(rates,L::rateHt20_4,L::rateHt20_5,L::rateHt20_6,L::rateHt20_7);
        ref.regs[0x993c/4]=63;compare(ours,ref.regs,sample);
        const uint32_t average=(rng()%250)<<1;
        ref.initPDADC=p.initialPDADC;ref.tempSlope=p.temperatureSlope;ref.regs[0xa264/4]=ours[0xa264/4]=average;
        L::ar9287_hw_olc_temp_compensation(&ref);
        Ath9k::RegisterPlan temp;int32_t delta=0;assert(P::temperature(p,average,temp,delta));apply(ours,temp);compare(ours,ref.regs,sample);
        ++powerCases;
    }
    auto bad=calibratedBoard();P::Plan p;P::Policy policy;
    bad.openLoop=false;
    assert(P::prepare(bad,2412,policy,p)==P::Result::InvalidPDADC&&!p.registers.count);
    bad=closedLoopBoard();
    policy.powerLimitTwiceDb=30;
    assert(P::prepare(bad,2412,policy,p)==P::Result::OK&&p.closedLoop&&!p.initialPDADC);
    assert(p.pdadc[0][0]==0x21201f1eU&&p.pdadc[1][0]==0x2b2a2928U);
    assert(p.pdadc[0][31]==0x4d4d4d4dU&&p.pdadc[1][31]==0x57575757U);
    assert(p.registers.entries[1].offset==P::kGainBoundary);
    assert(p.registers.entries[1].bits==(3U|(20U<<4)|(30U<<10)|(30U<<16)|(30U<<22)));
    assert(p.scaledLimit==24&&p.ht20[0]==24&&!p.transmitAllowed);
    bad.powerTableOffsetDb=-4;
    assert(P::prepare(bad,2412,policy,p)==P::Result::OK&&p.pdadc[0][0]==0x23222120U);
    assert(P::prepare(bad,2422,policy,p)==P::Result::OK&&p.pdadc[0][0]==0x25242322U);
    bad.powerTableOffsetDb=-6;
    assert(P::prepare(bad,2412,policy,p)==P::Result::InvalidPDADC&&!p.closedLoop);
    assert(P::writable(P::kPDADCTable,true)&&!P::writable(P::kPDADCTable));
    assert(!P::writable(P::kPDADCTable+P::kPDADCValues,true));
    bad=calibratedBoard();bad.xpdGain=0;assert(P::prepare(bad,2412,policy,p)==P::Result::InvalidGain);
    bad=calibratedBoard();bad.pierBins[1]=100;assert(P::prepare(bad,2412,policy,p)==P::Result::InvalidPiers);
    bad=calibratedBoard();bad.ht20[0].powerTwiceDb[7]=255;assert(P::prepare(bad,2412,policy,p)==P::Result::InvalidTargets);
    bad=calibratedBoard();bad.ctl[0].edges[1][1].channelBin=100;assert(P::prepare(bad,2417,policy,p)==P::Result::InvalidCTL);
    R::Plan rf;assert(!R::prepare(calibratedBoard(),2484,rf));
    printf("Linux reference: %u RF/FIFO cases and %u power/OLPC/temperature cases matched.\n",rfCases,powerCases);
}
