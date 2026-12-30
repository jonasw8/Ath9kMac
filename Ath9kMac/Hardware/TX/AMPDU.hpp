#pragma once
#include "../80211/HT20.hpp"
#include "../80211/LegacyRateControl.hpp"
namespace Ath9k { namespace AMPDU {
struct Layout {unsigned frames=0;uint16_t bytes=0;uint8_t delimiters[32]={};};
inline Layout prepare(const uint16_t *lengths,unsigned count,const LegacyRateControl::Plan &plan,
                      uint16_t maximum,uint8_t density,bool shortGI,unsigned window,bool wide=false,unsigned txopUs=0,bool legacyHardwareKey=false,
                      unsigned seriesOverhead=0,unsigned cwMin=15,unsigned cwMax=1023,bool boundSegment=false){
    Layout out;if(!lengths||!count||count>32||!plan.used||plan.used>4||!window||window>64||plan.probe)return out;
    const unsigned budget=txopUs&&txopUs<4000U?txopUs:4000U;
    unsigned padding=0;
    for(unsigned i=0;i<count&&i<window;++i){
        const unsigned frame=unsigned(lengths[i])+4U;if(frame<30||frame>2050)break;
        const unsigned total=unsigned(out.bytes)+padding+4U+frame;if(total>maximum||total>HT20::kMaximumAggregate)break;
        HT20::RetrySegment segment(cwMin,cwMax);
        bool fits=true;
        for(unsigned j=0;j<plan.used;++j){
            const unsigned duration=HT20::duration(plan.series[j].rate,uint16_t(total),
                plan.htVariants?plan.sgi(j):shortGI,plan.htVariants?plan.wide(j):wide,plan.stbc);
            if(!duration||duration>budget||(boundSegment&&!segment.add(duration+seriesOverhead)))fits=false;
        }
        if(!fits)break;
        out.delimiters[i]=HT20::delimiters(uint16_t(frame),plan.series[0].rate,
            plan.htVariants?plan.sgi(0):shortGI,density,plan.htVariants?plan.wide(0):wide,legacyHardwareKey);
        padding=((4U-frame%4U)%4U)+4U*out.delimiters[i];out.bytes=uint16_t(total);++out.frames;
    }
    return out;
}
// Keep at least two rates when possible, as on the EDMA path. A very
// slow last fallback (often MCS0) must not cap a fast aggregate at that
// rate's 4 ms payload. Single MPDUs retain the complete retry chain.
inline Layout prepareTX(const uint16_t *lengths,unsigned count,LegacyRateControl::Plan &plan,
                        uint16_t maximum,uint8_t density,bool shortGI,unsigned window,bool wide,
                        unsigned txopUs,unsigned overheadUs,bool legacyHardwareKey=false,
                        unsigned cwMin=15,unsigned cwMax=1023){
    const unsigned budget=txopUs&&txopUs<4000U?txopUs:4000U;
    if(overheadUs>=budget||plan.used>4)return {};
    for(unsigned i=0;i<plan.used;++i)if(!HT20::rate(plan.series[i].rate))return {};
    auto candidate=plan;
    Layout best;
    for(;;){
        const auto layout=prepare(lengths,count,candidate,maximum,density,shortGI,window,wide,budget-overheadUs,legacyHardwareKey,overheadUs,cwMin,cwMax,true);
        if(layout.frames>best.frames){
            best=layout;
            if(best.frames>=2)plan=candidate;
        }
        if(best.frames>=count||candidate.used<=2)break;
        --candidate.used;
        const auto mask=uint8_t((1U<<candidate.used)-1U);
        candidate.sgiSeries&=mask;candidate.wideSeries&=mask;
        candidate.series[candidate.used]=LegacyRateControl::Series();
    }
    return best;
}
inline bool acknowledged(uint16_t sequence,uint16_t start,uint64_t bitmap){
    const unsigned bit=(sequence-start)&4095U;return bit<64&&((bitmap>>bit)&1U);
}
} }
