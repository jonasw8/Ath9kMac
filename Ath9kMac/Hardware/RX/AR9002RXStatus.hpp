#pragma once
#include "AR9002LegacyRX.hpp"
#include <stddef.h>
#include <stdint.h>

// Linux ath9k/mac.c ath9k_hw_rxprocdesc() (legacy AR5416 descriptor).
// Firmware/PCU writes the first 9 ds_hw[] RX words. This parser MUST be
// called only after the OS DMA mapping has been synchronised for the CPU.
namespace Ath9k { namespace AR9002RXStatus {
constexpr uint32_t kDone = 0x00000001U;
constexpr uint32_t kFrameOK = 0x00000002U;
constexpr uint32_t kCRCError = 0x00000004U;
constexpr uint32_t kDecryptCRCError = 0x00000008U;
constexpr uint32_t kPHYError = 0x00000010U;
constexpr uint32_t kMICError = 0x00000020U;
constexpr uint32_t kPostDelimCRCError = 0x00040000U;
constexpr uint32_t kKeyMiss = 0x80000000U;
constexpr uint32_t kErrorMask = kCRCError | kDecryptCRCError | kPHYError | kMICError;
// Post-delimiter CRC is a separate RX flag in Linux; it invalidates RSSI,
// not necessarily the 802.11 frame FCS. KeyMiss is also independent.

enum class Result : uint8_t {
    Ready, InProgress, InvalidMemory, Unsynchronised,
    FCSOrPHYError, TruncatedOrChained, CorruptDescriptor
};
struct FrameStatus {
    uint16_t length = 0;
    uint8_t rate = 0;
    int8_t rssi = 0; // hardware RSSI indicator, *not* dBm
    int8_t rssiCtl[2] = {};
    uint32_t timestamp = 0;
    uint32_t flags = 0;
    bool aggregate=false,moreAggregate=false,keyIndexValid=false;uint8_t keyIndex=0;
    bool done = false;
    bool fcsOK = false;
    bool keyMiss = false;
    bool rssiValid = false;
    bool wide = false;
    bool shortGI = false;
};

inline Result decode(const AR9002LegacyRX::DMADescriptor *d,
                     bool dmaSynced, size_t bufferCapacity, FrameStatus &out)
{
    out = FrameStatus();
    if (!d || !bufferCapacity || bufferCapacity > AR9002LegacyRX::kMaximumRXSize)
        return Result::InvalidMemory;
    if (!dmaSynced) return Result::Unsynchronised;
    const uint32_t status8 = d->hw[8];
    if (!(status8 & kDone)) return Result::InProgress;
    out.done = true;
    out.flags = status8;out.aggregate=(status8&0x20000U)!=0;out.moreAggregate=(status8&0x10000U)!=0;
    out.keyMiss = (status8 & kKeyMiss) != 0;
    out.keyIndexValid=(status8&0x100U)!=0;out.keyIndex=uint8_t((status8&0xfe00U)>>9);
    const uint32_t status1 = d->hw[1];
    out.length = static_cast<uint16_t>(status1 & 0x0fffU);
    if (!out.length || out.length > bufferCapacity ||
        (status1 & 0x1000U)) return Result::TruncatedOrChained;
    out.timestamp = d->hw[2];
    out.rate = static_cast<uint8_t>(d->hw[0] >> 24);
    out.wide = (d->hw[3] & 2U) != 0;    // AR_2040 in ds_rxstatus3
    out.shortGI = (d->hw[3] & 1U) != 0; // AR_GI in ds_rxstatus3
    out.rssi = static_cast<int8_t>(d->hw[4] >> 24);
    out.rssiCtl[0] = static_cast<int8_t>(d->hw[0] & 0xffU);
    out.rssiCtl[1] = static_cast<int8_t>((d->hw[0] >> 8) & 0xffU);
    out.rssiValid = (status8 & kPostDelimCRCError) == 0;
    if (!out.rssiValid) {
        out.rssi = static_cast<int8_t>(-128);
        out.rssiCtl[0] = out.rssiCtl[1] = static_cast<int8_t>(-128);
    }
    if (!(status8 & kFrameOK) || (status8 & kErrorMask))
        return Result::FCSOrPHYError;
    // Matches Linux ath9k: rates >= 0x90 are corrupt on this hardware.
    if (out.rate >= 0x90U) return Result::CorruptDescriptor;
    out.fcsOK = true;
    return Result::Ready;
}

struct BeaconStatus {
    BeaconParser::Beacon beacon;
    FrameStatus rx;
};
enum class BeaconResult : uint8_t {
    Complete, DescriptorInvalid, BeaconInvalid
};
inline BeaconResult parseBeacon(const AR9002LegacyRX::DMADescriptor *d,
                                const uint8_t *buffer, size_t bufferCapacity,
                                bool dmaSynced, BeaconStatus &out) {
    out = BeaconStatus();
    if (decode(d, dmaSynced, bufferCapacity, out.rx) != Result::Ready || !buffer)
        return BeaconResult::DescriptorInvalid;
    // Legacy DMA reports the 802.11 frame length including FCS. A valid
    // beacon has a 4-byte FCS; strip it before passing IEs to the parser.
    if (out.rx.length < BeaconParser::kFixedBeaconLength + 4)
        return BeaconResult::BeaconInvalid;
    return BeaconParser::parse(buffer, out.rx.length - 4, out.beacon) ==
        BeaconParser::Result::Complete ? BeaconResult::Complete : BeaconResult::BeaconInvalid;
}
} } // namespace Ath9k::AR9002RXStatus
