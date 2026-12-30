#pragma once
#include "RegulatoryTables.hpp"
#include "../80211/ChannelSpec.hpp"

// Station channel and power policy. Country selection can only restrict the immutable
// EEPROM domain. No beacon/country hint silently expands this decision.
namespace Ath9k { namespace Regulatory {
enum class Result : uint8_t {Ready,InvalidCountry,InvalidEEPROM,UnsupportedBoardCountry,
    UnsupportedCTL,InvalidChannel,PassiveOnly,InvalidPower,InvalidCalibration,MissingCTL,InsufficientPowerBudget};
struct Decision {
    Result result=Result::InvalidEEPROM;
    char country[3]={'0','0',0},boardCountry[3]={'0','0',0};
    uint16_t eepromDomain=0,pair=0,rxMask=0,txMask=0;
    uint32_t rxMask5GHz=0,txMask5GHz=0;
    uint8_t cfgCTL=0xe0,channel=0,countryLimit=0,boardLimit=0,requestedLimit=0,powerLimit=0;
    bool world=false;
};
inline void copyCountry(char out[3],const char *in){out[0]=in[0];out[1]=in[1];out[2]=0;}
inline const Tables::Country *country(const char *name){
    if(!name||!name[0]||!name[1]||name[2])return nullptr;
    for(const auto &row:Tables::countries)
        if(row.alpha2[0]==name[0]&&row.alpha2[1]==name[1])return &row;
    return nullptr;
}
inline const Tables::BoardCountry *boardCountry(uint16_t code){
    for(const auto &row:Tables::boardCountries)if(row.code==code)return &row;
    return nullptr;
}
inline const Tables::Pair *pair(uint16_t value){
    for(const auto &row:Tables::pairs)if(row.value==value)return &row;
    return nullptr;
}
inline uint8_t minimum(uint8_t a,uint8_t b){return a<b?a:b;}
inline const Tables::Pair *resolve(uint16_t eeprom,const char *alpha2,Decision &out,
                                   const Tables::Country *&selected,const Tables::Country *&board){
    out.eepromDomain=eeprom;
    selected=country(alpha2);
    if(!selected){out.result=Result::InvalidCountry;return nullptr;}
    copyCountry(out.country,alpha2);
    // The roaming bit is metadata; it does not override EEPROM country.
    uint16_t rd=eeprom&~0x4000U;
    if(rd==0x8000U)rd=0; // ath_regd_sanitize: empty country flag becomes default.
    if(rd&0x8000U){
        const auto *entry=boardCountry(rd&0x7fffU);
        if(!entry||entry->code==511)return nullptr;
        out.pair=entry->pair;copyCountry(out.boardCountry,entry->alpha2);
    }else if(!rd){
        // ath_regd_init_wiphy defaults EEPROM country/domain 0 to US.
        const auto *entry=boardCountry(840);
        if(!entry)return nullptr;
        out.pair=entry->pair;copyCountry(out.boardCountry,entry->alpha2);
    }else{
        const auto *entry=pair(rd);
        if(!entry)return nullptr;
        out.pair=rd;out.world=(rd&0xf0U)==0x60U;
        copyCountry(out.boardCountry,out.world?"00":entry->alpha2);
    }
    board=country(out.boardCountry);
    if(!board){out.result=Result::UnsupportedBoardCountry;return nullptr;}
    return pair(out.pair);
}
inline bool validCTL(unsigned ctl){return ctl==0x10U||ctl==0x30U||ctl==0x40U;}
inline Decision decide(uint16_t eeprom,const char *alpha2,unsigned channel,unsigned requested){
    Decision out;
    const Tables::Country *selected=nullptr,*board=nullptr;
    const auto *mapping=resolve(eeprom,alpha2,out,selected,board);
    if(!mapping)return out;
    if(!out.world){
        if(!validCTL(mapping->ctl)){out.result=Result::UnsupportedCTL;return out;}
        out.cfgCTL=uint8_t(mapping->ctl);
    }
    uint16_t boardRX=board->rxMask,boardTX=board->txMask;
    if(out.world){
        // World SKU 64/66/69 omit 12/13 altogether. Other world SKUs
        // permit passive reception there; this port never lifts NO-IR.
        if(out.pair==0x64U||out.pair==0x66U||out.pair==0x69U)boardRX&=0x7ffU;
        boardTX&=0x7ffU;
    }
    out.rxMask=selected->rxMask&boardRX;out.txMask=selected->txMask&boardTX;
    if(channel<1||channel>13){out.result=Result::InvalidChannel;return out;}
    out.channel=uint8_t(channel);const uint16_t bit=uint16_t(1U<<(channel-1));
    out.countryLimit=selected->eirpTwiceDb[channel-1];out.boardLimit=board->eirpTwiceDb[channel-1];
    if(!(out.rxMask&bit)){out.result=Result::InvalidChannel;return out;}
    if(!(out.txMask&bit)){out.result=Result::PassiveOnly;return out;}
    // 63 selects the full hardware range. Only the intersected value may
    // reach the channel planner, which applies antenna, CTL and rate limits.
    if(!requested||requested>63){out.result=Result::InvalidPower;return out;}
    out.requestedLimit=uint8_t(requested);
    out.powerLimit=minimum(uint8_t(requested),minimum(out.countryLimit,out.boardLimit));
    out.result=out.powerLimit?Result::Ready:Result::PassiveOnly;return out;
}
inline Decision decide(uint16_t eeprom,const char *alpha2,const ChannelSpec &spec,unsigned requested){
    auto out=decide(eeprom,alpha2,spec.primary,requested);
    if(!spec.valid2GHz()){out.result=Result::InvalidChannel;return out;}
    if(!spec.wide()||out.result!=Result::Ready)return out;
    const auto ext=decide(eeprom,alpha2,spec.extensionChannel(),requested);
    const auto *selected=country(alpha2),*board=country(out.boardCountry);
    const unsigned bit=1U<<(spec.primary-1);
    if(!selected||!board||ext.result!=Result::Ready||
       !((spec.secondary>0?selected->ht40Plus:selected->ht40Minus)&bit)||
       !((spec.secondary>0?board->ht40Plus:board->ht40Minus)&bit)){
        out.result=Result::InvalidChannel;return out;}
    out.countryLimit=minimum(out.countryLimit,ext.countryLimit);
    out.boardLimit=minimum(out.boardLimit,ext.boardLimit);
    out.powerLimit=minimum(out.powerLimit,ext.powerLimit);return out;
}

constexpr uint32_t dfsMask5GHz(){
    uint32_t mask=0;
    for(unsigned i=0;i<Ath9kChannels5GHz;++i)
        if(Ath9kChannelIsDFS(Ath9kChannelAt(Ath9kChannels2GHz+i)))mask|=1U<<i;
    return mask;
}
inline Decision decide5GHz(uint16_t eeprom,const char *alpha2,const ChannelSpec &spec,unsigned requested,bool client=false){
    Decision out;
    const Tables::Country *selected=nullptr,*board=nullptr;
    const auto *mapping=resolve(eeprom,alpha2,out,selected,board);
    if(!mapping)return out;
    if(!out.world&&!validCTL(mapping->ctl5)){
        out.result=Result::UnsupportedCTL;
        return out;
    }
    const auto &local=selected->band5;
    const auto &factory=board->band5;
    out.rxMask5GHz=local.rxMask&factory.rxMask;
    // The corresponding world EEPROM rules in ath9k omit the middle band.
    // World NO-IR is retained throughout this static policy.
    if(out.world&&(out.pair==0x63||out.pair==0x64||out.pair==0x65))
        out.rxMask5GHz&=~0x7ff00U;
    if(!out.world){
        out.cfgCTL=uint8_t(mapping->ctl5);
        out.txMask5GHz=local.txMask&factory.txMask&out.rxMask5GHz&~dfsMask5GHz(); // Keep 52–140 passive even with stale tables.
    }
    const int index=Ath9kChannelIndex5GHz(spec.primary);
    if(index<0||!spec.valid()||!(out.rxMask5GHz&(1U<<index))){
        out.result=Result::InvalidChannel;
        return out;
    }
    out.channel=spec.primary;
    out.countryLimit=local.eirpTwiceDb[index];
    out.boardLimit=factory.eirpTwiceDb[index];
    const uint32_t bit=1U<<index;
    // The optional client verdict is for a single BSS. Never relax NO-IR,
    // admit a world SKU, combine DFS regions, or infer indoor operation.
    const bool managed=client&&(eeprom&0x3fffU)&&!out.world&&!spec.wide()&&selected->dfs&&selected->dfs==board->dfs&&
        (bit&dfsMask5GHz()&local.dfsClient&factory.dfsClient);
    if(!(out.txMask5GHz&bit)&&!managed){out.result=Result::PassiveOnly;return out;}
    if(!requested||requested>63){out.result=Result::InvalidPower;return out;}
    if(spec.wide()){
        const int other=Ath9kChannelIndex5GHz(spec.extensionChannel());
        const auto widths=spec.secondary>0?local.ht40Plus&factory.ht40Plus:local.ht40Minus&factory.ht40Minus;
        if(other<0||!(widths&bit)||!(out.txMask5GHz&(1U<<other))){
            out.result=Result::InvalidChannel;
            return out;
        }
        out.countryLimit=minimum(out.countryLimit,local.eirpTwiceDb[other]);
        out.boardLimit=minimum(out.boardLimit,factory.eirpTwiceDb[other]);
    }
    out.requestedLimit=uint8_t(requested);
    out.powerLimit=minimum(out.requestedLimit,minimum(out.countryLimit,out.boardLimit));
    if(managed)out.powerLimit=minimum(out.powerLimit,20); // 10 dBm lab ceiling
    out.result=out.powerLimit?Result::Ready:Result::PassiveOnly;
    return out;
}
inline const char *name(Result r){
    switch(r){
    case Result::Ready:return "country-eeprom-intersection-ready";
    case Result::InvalidCountry:return "unknown-country";
    case Result::InvalidEEPROM:return "invalid-eeprom-regulatory-domain";
    case Result::UnsupportedBoardCountry:return "unsupported-eeprom-country";
    case Result::UnsupportedCTL:return "unsupported-eeprom-ctl";
    case Result::InvalidChannel:return "channel-outside-country-or-eeprom";
    case Result::PassiveOnly:return "channel-passive-only";
    case Result::InvalidPower:return "invalid-development-power-ceiling";
    case Result::InvalidCalibration:return "invalid-regulatory-calibration-profile";
    case Result::MissingCTL:return "eeprom-country-ctl-missing";
    case Result::InsufficientPowerBudget:return "eirp-below-two-chain-minimum";
    }
    return "invalid-regulatory-state";
}
} }
