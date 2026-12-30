#pragma once
#include <stdint.h>
#include <stddef.h>
#include "../80211/BeaconParser.hpp"

// Portable AR9002/AR9287 legacy descriptor layout and RX safety policy.
// This does NOT allocate macOS DMA buffers, map PCI memory or enable IRQs.
// Linux: ath9k/mac.h struct ath_desc, ar9002_mac.c, recv.c. The ds_vdata
// host pointer does not belong in DMA; the first 24 u32 make the DMA image.
namespace Ath9k { namespace AR9002LegacyRX {
constexpr uint32_t kRXDP = 0x000cU;
constexpr uint32_t kCommand = 0x0008U;
constexpr uint32_t kRXEnable = 0x00000004U; // pre-AR9300 AR_CR_RXE
constexpr uint32_t kRXDisable = 0x00000020U;
constexpr uint32_t kDIAGSW = 0x8048U;
constexpr uint32_t kDiagRxDisable = 0x00000020U;
constexpr uint32_t kDiagRxAbort = 0x02000000U;
constexpr size_t kDescriptorWords = 24;
constexpr size_t kMaximumRXSize = 4095;
constexpr size_t kMaximumDescriptorCount = 1024;

struct alignas(4) DMADescriptor {
    uint32_t link;
    uint32_t data;
    uint32_t ctl0;
    uint32_t ctl1;
    uint32_t hw[20];
};
static_assert(sizeof(DMADescriptor) == 96, "AR9002 legacy RX DMA descriptor layout changed");
static_assert(alignof(DMADescriptor) == 4, "AR9002 descriptor alignment changed");

enum class RingResult : uint8_t {
    OK, NullMemory, BadCount, BadPhysicalAddress, BadBufferSize, AddressCollision
};

// DMA addresses must be supplied by the OS DMA mapper. Never convert a
// virtual address or cast IOMemoryDescriptor::getBytesNoCopy() into a bus addr.
inline RingResult setup(DMADescriptor *desc, size_t count,
                        const uint32_t *descriptorDMA,
                        const uint32_t *bufferDMA, uint16_t bufferSize)
{
    if (!desc || !descriptorDMA || !bufferDMA) return RingResult::NullMemory;
    if (count < 2 || count > kMaximumDescriptorCount) return RingResult::BadCount;
    if (!bufferSize || bufferSize > kMaximumRXSize) return RingResult::BadBufferSize;
    for (size_t i = 0; i < count; ++i) {
        if (!descriptorDMA[i] || !bufferDMA[i] ||
            (descriptorDMA[i] & 3U) || (bufferDMA[i] & 3U))
            return RingResult::BadPhysicalAddress;
    }
    // The AR9002 DMA engine uses 32-bit bus addresses. A valid starting
    // address must not describe a buffer that crosses the 4-GiB aperture.
    for (size_t i = 0; i < count; ++i) {
        if (uint64_t(descriptorDMA[i]) + sizeof(DMADescriptor) > (1ULL << 32) ||
            uint64_t(bufferDMA[i]) + bufferSize > (1ULL << 32))
            return RingResult::BadPhysicalAddress;
    }
    // Reject aliasing even if the physical addresses are individually valid.
    // Linux owns this through the DMA API; our future macOS mapper MUST
    // guarantee non-overlapping descriptor/buffer physical ranges as well.
    for (size_t i = 0; i < count; ++i) {
        const uint64_t di = descriptorDMA[i], bi = bufferDMA[i];
        const uint64_t de = di + sizeof(DMADescriptor), be = bi + bufferSize;
        if (di < be && bi < de) return RingResult::AddressCollision;
        for (size_t j = i + 1; j < count; ++j) {
            const uint64_t dj = descriptorDMA[j], bj = bufferDMA[j];
            const uint64_t dje = dj + sizeof(DMADescriptor), bje = bj + bufferSize;
            if ((di < dje && dj < de) || (bi < bje && bj < be) ||
                (di < bje && bj < de) || (bi < dje && dj < be))
                return RingResult::AddressCollision;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        desc[i] = {};
        // NEVER self-link the final descriptor: see Linux recv.c comment.
        desc[i].link = i + 1 < count ? descriptorDMA[i + 1] : 0;
        desc[i].data = bufferDMA[i];
        desc[i].ctl1 = bufferSize & 0x0fffU; // ar9002_hw_setuprxdesc
    }
    return RingResult::OK;
}

// RX-only state constraints. No TX capability is represented by this type.
enum class RXStage : uint8_t {
    Idle, RingMapped, InterruptsMasked, BusMasterOn,
    DMAStarted, PCUUnblocked, StopRequested, DMAStopped, Error
};
class RXGate {
    RXStage stage_ = RXStage::Idle;
public:
    RXStage stage() const { return stage_; }
    bool ringMapped() {
        if (stage_ != RXStage::Idle) return false;
        stage_ = RXStage::RingMapped; return true;
    }
    bool interruptsMasked() {
        if (stage_ != RXStage::RingMapped) return false;
        stage_ = RXStage::InterruptsMasked; return true;
    }
    bool busMasterOn() {
        if (stage_ != RXStage::InterruptsMasked) return false;
        stage_ = RXStage::BusMasterOn; return true;
    }
    bool dmaStarted() {
        if (stage_ != RXStage::BusMasterOn) return false;
        stage_ = RXStage::DMAStarted; return true;
    }
    bool pcuUnblocked() {
        if (stage_ != RXStage::DMAStarted) return false;
        stage_ = RXStage::PCUUnblocked; return true;
    }
    bool beginStop() {
        if (stage_ != RXStage::PCUUnblocked && stage_ != RXStage::DMAStarted)
            return false;
        stage_ = RXStage::StopRequested; return true;
    }
    bool dmaStopped(bool verifiedOff) {
        if (stage_ != RXStage::StopRequested) return false;
        stage_ = verifiedOff ? RXStage::DMAStopped : RXStage::Error;
        return verifiedOff;
    }
    bool canReleaseBuffers() const {
        return stage_ == RXStage::DMAStopped || stage_ == RXStage::Idle;
    }
    bool canUnblockPCU() const { return stage_ == RXStage::DMAStarted; }
    void error() { stage_ = RXStage::Error; }
};

// A buffer is valid for the 802.11 parser only once hardware has produced a
// verified DONE descriptor, passed FCS/length checks and DMA sync completed.
// The eventual kernel descriptor-status decoder must supply those flags.
struct VerifiedFrame {
    const uint8_t *bytes = nullptr;
    size_t length = 0;
    int8_t rawRSSI = 0; // do not mislabel an RSSI indicator as absolute dBm
    bool descriptorDone = false;
    bool fcsOK = false;
    bool dmaSynced = false;
};
inline bool validFrame(const VerifiedFrame &f) {
    return f.descriptorDone && f.fcsOK && f.dmaSynced && f.bytes &&
           f.length >= 36 && f.length <= kMaximumRXSize;
}
} } // namespace Ath9k::AR9002LegacyRX
