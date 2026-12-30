#pragma once
#include <stdint.h>
#include "../../RX/AR9002RXPreflight.hpp"

// Minimal AR9287 HT20 2x2 NF bootstrap. Mirrors the CCA register load and
// AGC NF transfer handshake in Linux ath9k/calib.c. Only the control-channel
// chains are used for HT20; extension-chain readings do not apply.
// AR9287-specific limits from Linux ar9002_phy.h. NF measurements are signed
// nine-bit dBm; the low CCA load field uses twice that value.
namespace Ath9k { namespace AR9002NoiseFloor {
constexpr uint32_t kCCA0 = 0x9864U;
constexpr uint32_t kCCA1 = 0xa864U;
constexpr uint32_t kAGC = 0x9860U;
constexpr uint32_t kNF = 0x00000002U;
constexpr uint32_t kEnableNF = 0x00008000U;
constexpr uint32_t kNoUpdateNF = 0x00020000U;
constexpr int16_t kFallbackNominalDbm = -112;
constexpr int16_t kMinimumGoodDbm = -127;
constexpr int16_t kMaximumGoodDbm = -97;
constexpr unsigned kHistorySize = 5;
constexpr int16_t kNextMeasurementMaxDbm = -50;
constexpr uint32_t kInitialLoadWaitUs = 1000;
constexpr uint32_t kLoadPollUs = 10;
struct Bus { void *ctx; bool (*read32)(void *,uint32_t,uint32_t *); bool (*write32)(void *,uint32_t,uint32_t); void (*delayUs)(void *,uint32_t); bool ht40=false;const int16_t *extension=nullptr;uint8_t rxMask=3; };
struct Report { bool loaded = false; bool maxCCAProgrammed = false; bool started = false; uint32_t writes = 0; uint32_t polls = 0; uint32_t failureOffset = 0; };
enum class Result { OK, InvalidInput, ReadFailure, WriteFailure, LoadTimeout };
enum class UpdateMode { Initial, Periodic };
inline uint32_t packNF(int16_t dbm) { return (static_cast<uint32_t>(static_cast<int32_t>(dbm) * 2) & 0x1ffU); }
inline Result requestFilteredLoad(const Bus &bus, bool authorized, const int16_t (&dbm)[2], Report &r) {
    r = Report();
    if (!authorized || (bus.rxMask!=1&&bus.rxMask!=3) || !bus.ctx || !bus.read32 || !bus.write32 || !bus.delayUs ||
        (bus.ht40&&(!bus.extension||bus.extension[0]<-127||bus.extension[0]>-40||bus.extension[1]<-127||bus.extension[1]>-40)) ||
        dbm[0] < -127 || dbm[0] > -40 || dbm[1] < -127 || dbm[1] > -40)
        return Result::InvalidInput;
    const uint32_t regs[] = {kCCA0, kCCA1,0x99bc,0xa9bc};
    for (unsigned i=0;i<(bus.ht40?4U:2U);++i) {
        if((i&1U)&&bus.rxMask==1)continue;
        uint32_t value=0;
        r.failureOffset=regs[i];
        if (!bus.read32(bus.ctx,regs[i],&value) || Ath9k::AR9002RXPreflight::suspicious(value)) return Result::ReadFailure;
        if (!bus.write32(bus.ctx,regs[i],(value & ~0x1ffU)|packNF(i<2?dbm[i]:bus.extension[i-2]))) return Result::WriteFailure;
        ++r.writes;
    }
    uint32_t control=0;
    r.failureOffset=kAGC;
    if (!bus.read32(bus.ctx,kAGC,&control) || Ath9k::AR9002RXPreflight::suspicious(control)) return Result::ReadFailure;
    // A set NF trigger must be cleared before requesting the load, as in
    // ath9k_hw_loadnf(). Starting the next measurement below is explicit.
    if (control & kNF) {
        control &= ~kNF;
        if (!bus.write32(bus.ctx,kAGC,control)) return Result::WriteFailure;
        ++r.writes;
    }
    if (!bus.write32(bus.ctx,kAGC,(control & ~(kEnableNF|kNoUpdateNF)) | kNF)) return Result::WriteFailure;
    ++r.writes;
    return Result::OK;
}
// Caller must have observed NF clear for this load before entering here.
inline Result completeFilteredLoad(const Bus &bus,Report &r,UpdateMode mode) {
    const uint32_t regs[]={kCCA0,kCCA1,0x99bc,0xa9bc};uint32_t control=0;
    r.loaded=true;
    // Linux re-arms maxCCAPower to -50 dBm only AFTER the filtered NF load
    // completes. Leaving it at the loaded median caps the next measurement.
    // Do not perform these writes after a timeout or a failed load.
    for (unsigned i=0;i<(bus.ht40?4U:2U);++i) {
        if((i&1U)&&bus.rxMask==1)continue;
        uint32_t value=0;
        r.failureOffset=regs[i];
        if (!bus.read32(bus.ctx,regs[i],&value) || Ath9k::AR9002RXPreflight::suspicious(value)) return Result::ReadFailure;
        if (!bus.write32(bus.ctx,regs[i],(value & ~0x1ffU)|packNF(kNextMeasurementMaxDbm))) return Result::WriteFailure;
        ++r.writes;
    }
    r.maxCCAProgrammed=true;
    // Linux start_nfcal(update=false) preserves the loaded filtered BB
    // reference during periodic measurement. Only bootstrap updates BB.
    r.failureOffset=kAGC;
    if (!bus.read32(bus.ctx,kAGC,&control) || Ath9k::AR9002RXPreflight::suspicious(control)) return Result::ReadFailure;
    const uint32_t next=control|kEnableNF|kNF;
    if (!bus.write32(bus.ctx,kAGC,mode==UpdateMode::Initial ? next&~kNoUpdateNF : next|kNoUpdateNF))
        return Result::WriteFailure;
    ++r.writes;
    r.started=true;
    r.failureOffset=0;
    return Result::OK;
}
inline Result loadAndStartFiltered(const Bus &bus, bool authorized, const int16_t (&dbm)[2], Report &r,
                                   UpdateMode mode=UpdateMode::Initial) {
    const auto requested=requestFilteredLoad(bus,authorized,dbm,r);
    if(requested!=Result::OK)return requested;
    uint32_t control=0;
    for(uint32_t i=0;i<kInitialLoadWaitUs/kLoadPollUs;++i){
        if(!bus.read32(bus.ctx,kAGC,&control)||AR9002RXPreflight::suspicious(control))return Result::ReadFailure;
        ++r.polls;
        if(!(control&kNF))return completeFilteredLoad(bus,r,mode);
        bus.delayUs(bus.ctx,kLoadPollUs);
    }
    return Result::LoadTimeout;
}
// A live load may wait for the end of an RX/TX frame. Unlike bootstrap,
// 1 ms is not a valid fatal timeout. Poll from the workloop timer without
// blocking traffic; NEVER program maxCCA=-50 while this transfer is pending.
struct PeriodicLoad {
    bool pending=false,deferred=false;
    uint64_t startedMs=0,elapsedMs=0;
    uint32_t lastAGC=0;
    Report report;
};
constexpr uint64_t kPeriodicDeferredMs=250;
enum class LoadProgress { Pending, Deferred, Complete, ReadFailure, WriteFailure, InvalidTime };
inline Result beginPeriodicLoad(const Bus &bus,const int16_t (&dbm)[2],uint64_t now,PeriodicLoad &s){
    if(s.pending)return Result::InvalidInput;
    s=PeriodicLoad();const auto result=requestFilteredLoad(bus,true,dbm,s.report);
    if(result==Result::OK){s.pending=true;s.startedMs=now;}
    return result;
}
inline LoadProgress pollPeriodicLoad(const Bus &bus,uint64_t now,PeriodicLoad &s){
    if(!s.pending||now<s.startedMs)return LoadProgress::InvalidTime;
    s.elapsedMs=now-s.startedMs;s.report.failureOffset=kAGC;
    if(!bus.read32(bus.ctx,kAGC,&s.lastAGC)||AR9002RXPreflight::suspicious(s.lastAGC))return LoadProgress::ReadFailure;
    ++s.report.polls;
    if(s.lastAGC&kNF){
        s.deferred=s.elapsedMs>=kPeriodicDeferredMs;
        return s.deferred?LoadProgress::Deferred:LoadProgress::Pending;
    }
    const auto result=completeFilteredLoad(bus,s.report,UpdateMode::Periodic);
    if(result!=Result::OK)return result==Result::ReadFailure?LoadProgress::ReadFailure:LoadProgress::WriteFailure;
    s.pending=false;return LoadProgress::Complete;
}
inline Result loadAndStart(const Bus &bus, bool authorized, int16_t nominalDbm, Report &r) {
    const int16_t values[2] = {nominalDbm,nominalDbm};
    auto initial=bus;if(initial.ht40)initial.extension=values;
    return loadAndStartFiltered(initial,authorized,values,r);
}
constexpr int16_t decodeMeasured(uint32_t raw) {
    const uint32_t bits = (raw >> 20) & 0x1ffU;
    return static_cast<int16_t>(bits & 0x100U ? int32_t(bits) - 512 : int32_t(bits));
}
struct History {
    uint16_t frequencyMHz = 0;
    uint32_t resetGeneration = 0;
    int16_t samples[2][kHistorySize] = {},extensionSamples[2][kHistorySize]={};
    int16_t lastExtension[2]={};
    unsigned count = 0;
    unsigned next = 0;
    uint32_t sanitized = 0;
    int16_t lastMeasured[2] = {};
    bool interference = false;
    void reset(uint16_t frequency, uint32_t generation) {
        *this = History(); frequencyMHz = frequency; resetGeneration = generation;
    }
    bool append(const int16_t (&dbm)[2]) {
        for (unsigned i = 0; i < 2; ++i)
            if (dbm[i] < kMinimumGoodDbm || dbm[i] > kMaximumGoodDbm) return false;
        for (unsigned i = 0; i < 2; ++i) samples[i][next] = dbm[i];
        next = (next + 1U) % kHistorySize;
        if (count < kHistorySize) ++count;
        return true;
    }
    int16_t median(unsigned chain) const {
        if (!count || chain >= 4) return kFallbackNominalDbm;
        int16_t sorted[kHistorySize] = {};
        for (unsigned i = 0; i < count; ++i) {
            sorted[i] = chain<2?samples[chain][i]:extensionSamples[chain-2][i];
            for (unsigned j = i; j && sorted[j] < sorted[j-1]; --j) {
                const int16_t v = sorted[j]; sorted[j] = sorted[j-1]; sorted[j-1] = v;
            }
        }
        return sorted[(count-1U)/2U];
    }
    bool ready(uint16_t frequency, uint32_t generation) const {
        return frequencyMHz == frequency && resetGeneration == generation && count == kHistorySize;
    }
};
enum class Measurement : uint8_t { Pending, Complete, ReadFailure, OutOfRange };
inline Measurement collect(const Bus &bus, History &history, int16_t (&measured)[2],
                           uint32_t (&raw)[2], uint32_t &failureOffset) {
    uint32_t agc = 0;
    failureOffset = kAGC;
    if (!bus.ctx || !bus.read32) return Measurement::ReadFailure;
    if (!bus.read32(bus.ctx,kAGC,&agc) || AR9002RXPreflight::suspicious(agc))
        return Measurement::ReadFailure;
    if (agc & kNF) return Measurement::Pending;
    history.interference=false;
    const uint32_t regs[2] = {kCCA0,kCCA1};
    for (unsigned i = 0; i < 2; ++i) {
        if(i&&bus.rxMask==1){measured[i]=kFallbackNominalDbm;raw[i]=0;continue;}
        failureOffset = regs[i];
        if (!bus.read32(bus.ctx,regs[i],&raw[i]) || AR9002RXPreflight::suspicious(raw[i]))
            return Measurement::ReadFailure;
        history.lastMeasured[i] = decodeMeasured(raw[i]);
        measured[i] = history.lastMeasured[i];
        // Keep raw evidence. A noisy signed sample is not a PCI failure.
        if (!measured[i]) {
            measured[i]=kFallbackNominalDbm;++history.sanitized;
        } else if (measured[i] > kMaximumGoodDbm) {
            measured[i]=kMaximumGoodDbm;++history.sanitized;history.interference=true;
        } else if (measured[i] < kMinimumGoodDbm) {
            measured[i]=kFallbackNominalDbm;++history.sanitized;
        }
    }
    if(bus.ht40){const uint32_t extRegs[]={0x99bc,0xa9bc};
        for(unsigned i=0;i<2;++i){
            if(i&&bus.rxMask==1){history.extensionSamples[i][history.next]=kFallbackNominalDbm;continue;}
            uint32_t value=0;failureOffset=extRegs[i];
            if(!bus.read32(bus.ctx,extRegs[i],&value)||AR9002RXPreflight::suspicious(value))return Measurement::ReadFailure;
            const uint32_t bits=(value>>16)&511U;int16_t sample=int16_t(bits&256U?int32_t(bits)-512:int32_t(bits));
            history.lastExtension[i]=sample;
            if(sample<kMinimumGoodDbm||!sample){sample=kFallbackNominalDbm;++history.sanitized;}
            else if(sample>kMaximumGoodDbm){sample=kMaximumGoodDbm;++history.sanitized;history.interference=true;}
            history.extensionSamples[i][history.next]=sample;
        }
    }
    if (!history.append(measured)) return Measurement::OutOfRange;
    failureOffset = 0;
    return Measurement::Complete;
}
} }
