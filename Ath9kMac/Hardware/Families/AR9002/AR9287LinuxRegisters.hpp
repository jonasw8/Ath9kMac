#pragma once

#include <stdint.h>
#include <stddef.h>

// Host-testable register-value calculations for two Linux ath9k functions:
// ar5008_hw_override_ini(), ar5008_hw_set_channel_regs() and
// ath9k_hw_set11nmac2040() for the channel-1 HT20 branch.
// Data-only: no MMIO callbacks, no DMA, no permission to transmit. Full
// channel setup still requires actual MMIO execution, RF/board/power/calibration.
namespace Ath9k { namespace AR9287LinuxRegisters {

constexpr uint32_t kDiagSW = 0x8048U;
constexpr uint32_t kPCUMiscMode2 = 0x8344U;
constexpr uint32_t kPHYTURBO = 0x9804U;
constexpr uint32_t kGTXTO = 0x0064U;
constexpr uint32_t kCST = 0x006cU;
constexpr uint32_t k2040Mode = 0x8318U;  // Linux AR_2040_MODE
constexpr uint32_t k2040JoinedRxClear = 0x00000001U;
constexpr uint32_t kRXDisable = 0x00000020U;
constexpr uint32_t kRXAbort = 0x02000000U;
constexpr uint32_t kAdhocMcastKeyIDEnable = 0x00000040U;
constexpr uint32_t kPCUHWWAR1 = 0x00100000U;
constexpr uint32_t kPCUHWWAR2 = 0x02000000U;
constexpr uint32_t kCFPIgnore = 0x00000080U;
constexpr uint32_t kPHYHT20 = 0x000003c0U; // HT_EN, SHORT_GI_40, WALSH, LTF1
constexpr uint32_t kDACFIFO = 0x00000800U;
// ar5008_hw_set_rfmode: for AR9287 (AR9280_20_OR_LATER), the
// 2 GHz dynamic CCK/OFDM mode is selected without legacy RF2GHZ bit.
constexpr uint32_t kPHYMode = 0x0000a200U;
constexpr uint32_t kPHYModeDynamic = 0x00000004U;
constexpr uint32_t kPHYModeRF2GHzLegacy = 0x00000002U;
constexpr uint32_t ar9287RFMode2GHz() { return kPHYModeDynamic; }


struct RegisterWrite { uint32_t offset; uint32_t value; };
struct PlannedWrites {
    RegisterWrite entries[6] = {};
    size_t count = 0;
    // Explicitly not a complete Linux channel setup.
    bool mac2040Applied = false;
    bool rfPowerCalibrated = false;
    bool readyForMMIO = false;
};

constexpr uint32_t overrideDiagSW(uint32_t current) {
    return current | kRXDisable | kRXAbort;
}
constexpr uint32_t overridePCU(uint32_t current) {
    return (current & ~(kAdhocMcastKeyIDEnable | kPCUHWWAR1 |
                         kPCUHWWAR2)) | kCFPIgnore;
}
constexpr uint32_t channelHT20(uint32_t current,int8_t secondary=0) {
    return kPHYHT20 | (current & kDACFIFO) | (secondary?4U:0U) | (secondary>0?16U:0U);
}

inline PlannedWrites plan(uint32_t diag, uint32_t pcu, uint32_t turbo,
                          bool ar9287Rev11OrLater, bool channel1HT20) {
    PlannedWrites out;
    if (!ar9287Rev11OrLater || !channel1HT20) return out;
    out.entries[0] = {kDiagSW, overrideDiagSW(diag)};
    out.entries[1] = {kPCUMiscMode2, overridePCU(pcu)};
    out.entries[2] = {kPHYTURBO, channelHT20(turbo)};
    // Linux ath9k_hw_set11nmac2040(): HT20 must clear joined RX.
    out.entries[3] = {k2040Mode, 0U};
    out.entries[4] = {kGTXTO, 25U << 16};
    out.entries[5] = {kCST, 0xFU << 16};
    out.count = 6;
    return out;
}
constexpr bool diagRXBlocked(uint32_t value) {
    return (value & (kRXDisable | kRXAbort)) == (kRXDisable | kRXAbort);
}
constexpr uint32_t releaseRXPCU(uint32_t current) {
    return current & ~(kRXDisable | kRXAbort);
}
static_assert(ar9287RFMode2GHz() == 4U,
              "AR9287 integrated RF mode, not legacy RF2GHz selector");
static_assert(diagRXBlocked(overrideDiagSW(0)), "RX must stay disabled until DMA ready");
static_assert(releaseRXPCU(overrideDiagSW(0)) == 0U,
              "RX release must clear both abort and disable");
static_assert(overrideDiagSW(0) == 0x02000020U, "RX abort/block");
static_assert(channelHT20(0) == 0x000003c0U, "2G HT20 mode");
static_assert(k2040Mode == 0x8318U, "Linux AR_2040_MODE offset");
static_assert(channelHT20(kDACFIFO) == 0x00000bc0U, "DAC FIFO preservation");

} } // namespace Ath9k::AR9287LinuxRegisters
