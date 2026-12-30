#pragma once
#include "../../Regulatory/RegulatoryPolicy.hpp"
#include "AR9287PowerControl.hpp"

namespace Ath9k { namespace AR9287Regulatory {
inline AR9287PowerControl::Result passive(const AR9287Calibration::Decoded &board,const char *alpha2,
                                         unsigned channel,AR9287PowerControl::Plan &plan){
    const auto decision=Regulatory::decide(board.regulatoryDomain[0],alpha2,channel,20);
    if(decision.result!=Regulatory::Result::Ready&&decision.result!=Regulatory::Result::PassiveOnly){
        plan=AR9287PowerControl::Plan();return plan.result;}
    // Bootstrap and final TX use the same immutable EEPROM CTL domain.
    // World/SD_NO_CTL still considers all groups. Ceiling stays zero and
    // no caller can infer TX permission from this receive-only plan.
    AR9287PowerControl::Policy policy;policy.cfgCtl=decision.cfgCTL;
    return AR9287PowerControl::prepare(board,uint16_t(2407U+5U*channel),policy,plan);
}
inline Regulatory::Result prepare(const AR9287Calibration::Decoded &board,const char *alpha2,
                                 unsigned channel,unsigned requested,Regulatory::Decision &decision,
                                 AR9287PowerControl::Plan &plan,int8_t secondary=0){
    // Reusing a prior plan after a rejected request must not expose its
    // previous MMIO program as a publishable result.
    plan.registers.count=0;plan.result=AR9287PowerControl::Result::UnsupportedMode;
    plan.transmitAllowed=false;
    decision=Regulatory::decide(board.regulatoryDomain[0],alpha2,ChannelSpec{uint8_t(channel),secondary},requested);
    if(decision.result!=Regulatory::Result::Ready)return decision.result;
    const unsigned gain0=static_cast<uint8_t>(board.antennaGain[0]);
    const unsigned gain1=static_cast<uint8_t>(board.antennaGain[1]);
    if(!(board.opCapFlags&2U)||gain0>63||gain1>63)
        return decision.result=Regulatory::Result::InvalidCalibration;
    // Clamping a negative per-chain request to zero would exceed a very
    // small total EIRP budget on a two-chain board. Reject before MMIO.
    if(decision.powerLimit<6U+(gain0>gain1?gain0:gain1))
        return decision.result=Regulatory::Result::InsufficientPowerBudget;
    AR9287PowerControl::Policy policy;
    policy.cfgCtl=decision.cfgCTL;policy.powerLimitTwiceDb=decision.powerLimit;policy.secondary=secondary;
    if(AR9287PowerControl::prepare(board,uint16_t(2407U+5U*channel),policy,plan)!=AR9287PowerControl::Result::OK){
        plan.registers.count=0;return decision.result=Regulatory::Result::InvalidCalibration;}
    for(unsigned i=0;i<plan.ctlCount;++i)if(!plan.ctlMatched[i]){
        plan.registers.count=0;plan.result=AR9287PowerControl::Result::InvalidCTL;
        return decision.result=Regulatory::Result::MissingCTL;}
    return decision.result;
}
// Country permission alone is not proof that the board planner can prepare
// a channel. Use the SAME passive zero-ceiling and TX planners as the runtime,
// before changing channel/resetting hardware. No missing CTL is invented.
struct Coverage {
    uint16_t countryRX=0,countryTX=0,rx=0,tx=0,rejectedRX=0,rejectedTX=0;
    AR9287PowerControl::Result power[13]={};
    Regulatory::Result transmit[13]={};
};
inline void coverage(const AR9287Calibration::Decoded &board,const char *alpha2,
                     unsigned requested,Coverage &out,AR9287PowerControl::Plan &scratch){
    out=Coverage();
    const auto country=Regulatory::decide(board.regulatoryDomain[0],alpha2,1,requested);
    out.countryRX=country.rxMask;out.countryTX=country.txMask;
    for(unsigned ch=1;ch<=13;++ch){
        const uint16_t bit=uint16_t(1U<<(ch-1));
        out.power[ch-1]=AR9287PowerControl::Result::UnsupportedMode;
        out.transmit[ch-1]=Regulatory::Result::InvalidChannel;
        if(!(out.countryRX&bit))continue;
        out.power[ch-1]=passive(board,alpha2,ch,scratch);
        if(out.power[ch-1]!=AR9287PowerControl::Result::OK){
            out.rejectedRX|=bit;
            if(out.countryTX&bit)out.rejectedTX|=bit;
            out.transmit[ch-1]=Regulatory::Result::InvalidCalibration;continue;
        }
        out.rx|=bit;
        if(!(out.countryTX&bit)){out.transmit[ch-1]=Regulatory::Result::PassiveOnly;continue;}
        Regulatory::Decision decision;
        out.transmit[ch-1]=prepare(board,alpha2,ch,requested,decision,scratch);
        if(out.transmit[ch-1]==Regulatory::Result::Ready)out.tx|=bit;
        else out.rejectedTX|=bit;
    }
    // Never leave the scratch program as authority to apply registers.
    scratch.registers.count=0;scratch.transmitAllowed=false;
}
} }
