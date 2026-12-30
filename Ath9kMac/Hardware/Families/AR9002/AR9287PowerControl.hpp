/*
 * Copyright (c) 2008-2011 Atheros Communications Inc.
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
#pragma once
#include "../../Common/RegisterPlan.hpp"
#include "../../EEPROM/AR9287Calibration.hpp"
#include "AR9287RFSetup.hpp"
#include "../../80211/ChannelSpec.hpp"

// AR9287 per-rate limits, open-loop reference power and closed-loop PDADC
// calibration. See Linux ath9k/eeprom_9287.c and ath9k/eeprom.c.
namespace Ath9k { namespace AR9287PowerControl {
constexpr uint32_t kGainBoundary=0xa26cU;
constexpr uint32_t kPDADCTable=0xa280U,kPDADCChainStride=0x1000U;
constexpr unsigned kPDADCWords=32,kPDADCValues=4*kPDADCWords;
enum class Result : uint8_t {
    OK, UnsupportedMode, InvalidPiers, InvalidTargets, InvalidCTL, InvalidGain, InvalidPDADC
};
struct Policy {
    int8_t secondary = 0;
    uint8_t cfgCtl = 0xe0U; // SD_NO_CTL: minimum of all matching EEPROM groups
    uint8_t powerLimitTwiceDb = 0; // passive bringup ceiling; does NOT enable TX
};
struct Plan {
    RegisterPlan registers;
    uint32_t pdadc[2][kPDADCWords] = {};
    Result result = Result::UnsupportedMode;
    int8_t referencePower[2] = {};
    uint8_t initialPDADC = 0;
    uint8_t cck[4] = {}, ofdm[4] = {}, ht20[8] = {};
    uint8_t ht40[8]={},cckExtension=0,ofdmExtension=0,ctlCount=3;
    uint8_t ctlLimit[6] = {};
    bool ctlMatched[6] = {};
    uint8_t scaledLimit = 0;
    int8_t temperatureSlope = 0;
    bool transmitAllowed = false;
    bool closedLoop = false;
};
inline uint8_t minimum(uint8_t a, uint8_t b) { return a < b ? a : b; }
inline bool bins(const uint8_t *v, unsigned count) {
    if (!count || count > 3) return false;
    for (unsigned i = 0; i < count; ++i)
        if (!AR9287Calibration::validBin(v[i]) || (i && v[i] <= v[i-1])) return false;
    return true;
}
inline void bracket(const uint8_t *v, unsigned n, uint8_t target, unsigned &lo, unsigned &hi) {
    lo = hi = 0;
    if (target <= v[0]) return;
    lo = hi = n - 1;
    if (target >= v[n-1]) return;
    for (unsigned i = 1; i < n; ++i) {
        if (target == v[i]) {lo = hi = i; return;}
        if (target < v[i]) {lo = i-1; hi = i; return;}
    }
}
inline bool targets(const AR9287Calibration::Target *t, unsigned count,
                    unsigned rates, uint8_t bin, uint8_t *out) {
    uint8_t channels[3] = {};
    if (!count || count > 3) return false;
    for (unsigned i = 0; i < count; ++i) {
        channels[i] = t[i].channelBin;
        for (unsigned r = 0; r < rates; ++r)
            if (t[i].powerTwiceDb[r] > 63) return false;
    }
    if (!bins(channels, count)) return false;
    unsigned lo = 0, hi = 0;
    bracket(channels, count, bin, lo, hi);
    for (unsigned r = 0; r < rates; ++r) {
        if (lo == hi) out[r] = t[lo].powerTwiceDb[r];
        else out[r] = uint8_t(((bin - channels[lo]) * t[hi].powerTwiceDb[r] +
                    (channels[hi] - bin) * t[lo].powerTwiceDb[r]) /
                    (channels[hi] - channels[lo]));
    }
    return true;
}
inline bool edgePower(const AR9287Calibration::CtlEdge *e, uint8_t bin, uint8_t &power) {
    power = 63;
    for (unsigned i = 0; i < 4 && e[i].channelBin != 0xffU; ++i) {
        if (!AR9287Calibration::validBin(e[i].channelBin) ||
            (i && e[i].channelBin <= e[i-1].channelBin)) return false;
        if (bin == e[i].channelBin) {power = e[i].control & 63U; return true;}
        if (i && bin < e[i].channelBin) {
            if (e[i-1].channelBin < bin && (e[i-1].control >> 6))
                power = e[i-1].control & 63U;
            return true;
        }
    }
    return true;
}
inline bool ctl(const AR9287Calibration::Decoded &b, uint8_t group, uint8_t mode,
                uint8_t bin, uint8_t &power, bool &matched) {
    power = 63; matched = false;
    if (!b.ctlCount || b.ctlCount > AR9287Calibration::kCtlRecords) return false;
    for (unsigned i = 0; i < b.ctlCount; ++i) {
        const uint8_t index = b.ctl[i].index;
        if (!index) return false;
        if (index != uint8_t(group | mode) &&
            uint8_t((index & 15U) | 0xe0U) != uint8_t(group | mode)) continue;
        uint8_t limit = 0;
        // The EEPROM has a separate CTL row for each active TX chain count.
        if (!edgePower(b.ctl[i].edges[b.txMask==1?0:1], bin, limit)) return false;
        matched = true;
        if (group == 0xe0U) power = minimum(power, limit);
        else {power = limit; break;}
    }
    return true;
}
inline uint32_t packed(uint8_t a, uint8_t b, uint8_t c, uint8_t d, unsigned correction=0) {
    // AR9287 fixed -5 dB hardware power-table offset, in half-dB units.
    const auto encode = [correction](uint8_t v) -> uint32_t { return minimum(v+10U+correction,63U); };
    return encode(a) | (encode(b) << 8) | (encode(c) << 16) | (encode(d) << 24);
}
inline unsigned interpolate(unsigned left,unsigned right,unsigned span,unsigned offset) {
    return span ? (left*(span-offset)+right*offset)/span : left;
}
inline bool closedLoopTable(const AR9287Calibration::Decoded &b,unsigned chain,unsigned n,
                            uint8_t center,unsigned lo,unsigned hi,unsigned overlap,unsigned shift,
                            uint32_t (&table)[kPDADCWords],uint32_t &boundaries) {
    unsigned power[4]={},detector[4]={};
    const auto *left=b.calibration[chain][lo].raw;
    const auto *right=b.calibration[chain][hi].raw;
    const unsigned span=b.pierBins[hi]-b.pierBins[lo];
    const unsigned offset=span?center-b.pierBins[lo]:0;
    for(unsigned i=0;i<n;++i){
        // The closed-loop EEPROM union has one intercept per gain, followed
        // by one detector sample per gain. Interpolate that single anchor
        // across frequency and extend either side at one count per step.
        if(left[i]>126||right[i]>126||
           (!left[i]&&!left[i+4])||(!right[i]&&!right[i+4]))return false;
        power[i]=interpolate(left[i],right[i],span,offset);
        detector[i]=interpolate(left[i+4],right[i+4],span,offset);
    }
    uint8_t values[kPDADCValues]={};
    unsigned used=0,lastBoundary=0;
    boundaries=overlap;
    for(unsigned i=0;i<n;++i){
        const unsigned boundary=(i+1==n)?power[i]/2:(power[i]+power[i+1])/4;
        const int first=i?int(lastBoundary)-int(overlap)+1:0;
        const int last=int(boundary+overlap);
        if(boundary<lastBoundary||last<first)return false;
        for(int step=first;step<=last&&used<kPDADCValues-1;++step){
            const int value=int(detector[i])+step-int(power[i]/2);
            values[used++]=uint8_t(value<0?0:value>255?255:value);
        }
        boundaries|=boundary<<(4U+6U*i);
        lastBoundary=boundary;
    }
    if(!used)return false;
    for(unsigned i=n;i<4;++i)boundaries|=lastBoundary<<(4U+6U*i);
    for(unsigned i=used;i<kPDADCValues;++i)values[i]=values[used-1];
    for(unsigned i=0;i<kPDADCValues;++i){
        const unsigned index=i+shift<kPDADCValues?i+shift:kPDADCValues-1;
        table[i/4]|=uint32_t(values[index])<<(8U*(i%4));
    }
    return true;
}
inline Result prepare(const AR9287Calibration::Decoded &b, uint16_t mhz,
                      const Policy &policy, Plan &out) {
    out = Plan();
    const ChannelSpec spec{uint8_t((mhz-2407U)/5U),policy.secondary};
    if (!spec.valid2GHz() || spec.controlMHz()!=mhz || (spec.wide() && (b.opCapFlags&8U)) || (b.txMask!=1&&b.txMask!=3) || (b.rxMask!=1&&b.rxMask!=3) ||
        !AR9287RFSetup::supportedFrequency(mhz)) return out.result;
    if (!bins(b.pierBins, b.pierCount)) return out.result = Result::InvalidPiers;
    const uint8_t bin = uint8_t(mhz - 2300);
    if (!targets(b.cck,b.cckCount,4,bin,out.cck) ||
        !targets(b.ofdm,b.ofdmCount,4,bin,out.ofdm) ||
        !targets(b.ht20,b.ht20Count,8,bin,out.ht20))
        return out.result = Result::InvalidTargets;
    const uint8_t group = policy.cfgCtl & 0xf0U;
    const uint8_t modes[3] = {1,2,5};
    for (unsigned i = 0; i < 3; ++i)
        if (!ctl(b,group,modes[i],bin,out.ctlLimit[i],out.ctlMatched[i]))
            return out.result = Result::InvalidCTL;
    if(spec.wide()){
        const uint8_t center=uint8_t(spec.centerMHz()-2300),extension=uint8_t(spec.extensionMHz()-2300);
        uint8_t cckExt[4]={},ofdmExt[4]={};
        if(!targets(b.ht40,b.ht40Count,8,center,out.ht40)||
           !targets(b.cck,b.cckCount,4,extension,cckExt)||!targets(b.ofdm,b.ofdmCount,4,extension,ofdmExt))
            return out.result=Result::InvalidTargets;
        out.cckExtension=cckExt[0];out.ofdmExtension=ofdmExt[0];out.ctlCount=6;
        if(!ctl(b,group,1,extension,out.ctlLimit[3],out.ctlMatched[3])||
           !ctl(b,group,2,extension,out.ctlLimit[4],out.ctlMatched[4])||
           !ctl(b,group,7,center,out.ctlLimit[5],out.ctlMatched[5]))return out.result=Result::InvalidCTL;
    }
    // Same two-chain correction and antenna-gain reduction as Linux.
    const uint8_t gain0 = static_cast<uint8_t>(b.antennaGain[0]);
    const uint8_t gain1 = static_cast<uint8_t>(b.antennaGain[1]);
    const unsigned reduction = b.txMask==1?gain0:(gain0 > gain1 ? gain0 : gain1) + 6U;
    out.scaledLimit = policy.powerLimitTwiceDb > reduction ?
        minimum(uint8_t(policy.powerLimitTwiceDb - reduction),63) : 0;
    for (unsigned i = 0; i < 4; ++i) {
        out.cck[i] = minimum(out.cck[i],minimum(out.scaledLimit,out.ctlLimit[0]));
        out.ofdm[i] = minimum(out.ofdm[i],minimum(out.scaledLimit,out.ctlLimit[1]));
    }
    for (unsigned i = 0; i < 8; ++i)
        out.ht20[i] = minimum(out.ht20[i],minimum(out.scaledLimit,out.ctlLimit[2]));
    if(spec.wide()){
        for(auto &value:out.ht40)value=minimum(value,minimum(out.scaledLimit,out.ctlLimit[5]));
        out.cckExtension=minimum(out.cckExtension,minimum(out.scaledLimit,out.ctlLimit[3]));
        out.ofdmExtension=minimum(out.ofdmExtension,minimum(out.scaledLimit,out.ctlLimit[4]));
    }
    auto &p = out.registers;
    unsigned gains[4] = {}, n = 0;
    if (b.xpdGain & 0xf0U) return out.result = Result::InvalidGain;
    for (int i = 3; i >= 0; --i) if (b.xpdGain & (1U << i)) gains[n++] = unsigned(i);
    if (!n) return out.result = Result::InvalidGain;
    const uint8_t center=uint8_t(spec.centerMHz()-2300);
    unsigned lo=0,hi=0;
    bracket(b.pierBins,b.pierCount,center,lo,hi);
    uint32_t boundary=0;
    unsigned ht40Correction=0;
    if(!b.openLoop){
        const unsigned overlap=b.eepromMinor>=2?b.pdGainOverlap:6U; // AR9287 INI TPCRG5 field.
        const int shift=2*(int(b.powerTableOffsetDb)+5);
        ht40Correction=b.eepromMinor>=2?b.ht40PowerIncForPdadc:2U;
        uint32_t secondBoundary=0;
        if(overlap>15||shift<0||shift>=int(kPDADCValues)||ht40Correction>63||
           !closedLoopTable(b,0,n,center,lo,hi,overlap,unsigned(shift),out.pdadc[0],boundary)||
           (b.txMask==3&&!closedLoopTable(b,1,n,center,lo,hi,overlap,unsigned(shift),out.pdadc[1],secondBoundary)))
            return out.result=Result::InvalidPDADC;
    }
    if (!p.add(0xa258U,0x003fc000U,((n-1U)<<14)|(gains[0]<<16)|(gains[1]<<18)|(gains[2]<<20)))
        return out.result = Result::InvalidGain;
    if(b.openLoop){
        for (unsigned chain = 0; chain < (b.txMask==1?1U:2U); ++chain) {
            const int left = static_cast<int8_t>(b.calibration[chain][lo].raw[0]);
            const int right = static_cast<int8_t>(b.calibration[chain][hi].raw[0]);
            out.referencePower[chain] = int8_t(lo == hi ? left : (left+right)/2);
            if (!p.add(0xa270U + chain*0x1000U,0x03000000U,0x03000000U) ||
                !p.add(0xa398U + chain*0x1000U,0x00ff0000U,
                       uint32_t(static_cast<uint8_t>(out.referencePower[chain]))<<16))
                return out.result = Result::InvalidGain;
        }
        out.initialPDADC = b.calibration[0][0].raw[10];
        out.temperatureSlope = b.eepromMinor >= 2 ? b.temperatureSlope : 0;
    }else if(!p.put(kGainBoundary,boundary)){
        return out.result=Result::InvalidPDADC;
    }
    if (!p.put(0x9934,packed(out.ofdm[0],out.ofdm[0],out.ofdm[0],out.ofdm[0])) ||
        !p.put(0x9938,packed(out.ofdm[0],out.ofdm[1],out.ofdm[2],out.ofdm[3])) ||
        !p.put(0xa234,packed(out.cck[0],out.ofdm[0],out.cck[1],out.cck[1])) ||
        !p.put(0xa238,packed(out.cck[2],out.cck[2],out.cck[3],out.cck[3])) ||
        !p.put(0xa38c,packed(out.ht20[0],out.ht20[1],out.ht20[2],out.ht20[3])) ||
        !p.put(0xa390,packed(out.ht20[4],out.ht20[5],out.ht20[6],out.ht20[7])) ||
        !p.put(0x993c,63U)) return out.result = Result::InvalidTargets;
    if(spec.wide()&&(!p.put(0xa3cc,packed(out.ht40[0],out.ht40[1],out.ht40[2],out.ht40[3],ht40Correction))||
        !p.put(0xa3d0,packed(out.ht40[4],out.ht40[5],out.ht40[6],out.ht40[7],ht40Correction))||
        !p.put(0xa3d4,packed(out.ht40[0],out.ht40[0],out.cckExtension,out.ofdmExtension))))return out.result=Result::InvalidTargets;
    out.closedLoop=!b.openLoop;
    return out.result = Result::OK;
}
inline bool temperature(uint8_t initialPDADC, int8_t slope, uint32_t rawPDADC, RegisterPlan &p, int32_t &delta) {
    p = RegisterPlan(); delta = 0;
    const int current = int((rawPDADC & 0x1feU) >> 1);
    // No transmitted frame yet: Linux intentionally does not compensate.
    if (!initialPDADC || !current) return true;
    if (slope) delta = ((current - initialPDADC)*4) / slope;
    return p.add(0xa398U,0xfc00U,(uint32_t(delta)&63U)<<10) &&
           p.add(0xb398U,0xfc00U,(uint32_t(delta)&63U)<<10);
}
inline bool temperature(const Plan &power, uint32_t rawPDADC, RegisterPlan &p, int32_t &delta) {
    return temperature(power.initialPDADC,power.temperatureSlope,rawPDADC,p,delta);
}
inline bool writable(uint32_t off,bool closedLoop=false) {
    if(closedLoop&&!(off&3U)&&(off==kGainBoundary||
       (off>=kPDADCTable&&off<kPDADCTable+kPDADCValues)||
       (off>=kPDADCTable+kPDADCChainStride&&off<kPDADCTable+kPDADCChainStride+kPDADCValues)))return true;
    constexpr uint32_t regs[] = {0xa258,0xa270,0xb270,0xa398,0xb398,
        0x9934,0x9938,0xa234,0xa238,0xa38c,0xa390,0x993c,0xa3cc,0xa3d0,0xa3d4};
    for (uint32_t r : regs) if (off == r) return true;
    return false;
}
inline const char *name(Result r,bool closedLoop=false) {
    switch(r) {
    case Result::OK: return closedLoop?"clpc-pdadc-prepared":"olpc-ht20-programmed-tx-disabled";
    case Result::UnsupportedMode: return "unsupported-power-mode-or-chainmask";
    case Result::InvalidPiers: return "invalid-power-calibration-piers";
    case Result::InvalidTargets: return "invalid-power-targets";
    case Result::InvalidCTL: return "invalid-ctl-edges";
    case Result::InvalidGain: return "invalid-xpd-gain";
    case Result::InvalidPDADC: return "invalid-closed-loop-pdadc";
    }
    return "unknown-power-error";
}
} }
