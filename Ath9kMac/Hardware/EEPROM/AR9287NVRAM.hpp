#pragma once

#include "../Common/ReadOnlyMMIO.hpp"
#include <stdint.h>

namespace Ath9k { namespace AR9287NVRAM {

// Linux ath9k PCI path: read from 0x2000 + (word << 2), then wait for
// the AR9002 EEPROM status/data register at 0x407c to become ready.
constexpr uint32_t kReadBase = 0x2000;
constexpr uint32_t kReadShift = 2;
constexpr uint32_t kStatusData = 0x407c;
constexpr uint32_t kBusy = 0x00010000U;
constexpr uint32_t kBusyAccess = 0x00020000U;
constexpr uint32_t kProtectedAccess = 0x00040000U;
constexpr uint32_t kAbsentAccess = 0x00080000U;
constexpr uint32_t kErrorBits = kBusyAccess | kProtectedAccess | kAbsentAccess;
constexpr uint32_t kMaxPhysicalWord = 0x0ae0;
constexpr uint32_t kMaxPolls = 2000;
constexpr uint32_t kPollDelayMicroseconds = 10;

enum class ReadStatus : uint8_t { OK, BadOffset, MMIOFailure, ControllerError, Timeout };

using DelayUs = void (*)(uint32_t);

inline ReadStatus readWord(const ReadOnlyMMIO &mmio, uint16_t offset,
                           uint16_t &data, DelayUs delayUs,
                           uint32_t maxPolls = kMaxPolls,
                           uint32_t statusRegister = kStatusData)
{
    if (offset >= kMaxPhysicalWord)
        return ReadStatus::BadOffset;

    uint32_t trigger = 0;
    if (!mmio.read32(kReadBase + (static_cast<uint32_t>(offset) << kReadShift), trigger))
        return ReadStatus::MMIOFailure;

    for (uint32_t i = 0; i < maxPolls; ++i) {
        uint32_t status = 0;
        if (!mmio.read32(statusRegister, status))
            return ReadStatus::MMIOFailure;
        if (status == 0xffffffffU || status == 0xdeadbeefU ||
            status == 0xbaadf00dU || status == 0xfeeefeeeU || (status & kErrorBits))
            return ReadStatus::ControllerError;
        if ((status & kBusy) == 0) {
            data = static_cast<uint16_t>(status & 0xffffU);
            return ReadStatus::OK;
        }
        if (delayUs)
            delayUs(kPollDelayMicroseconds);
    }
    return ReadStatus::Timeout;
}

inline const char *readStatusName(ReadStatus status)
{
    switch (status) {
    case ReadStatus::OK: return "ok";
    case ReadStatus::BadOffset: return "invalid-word-offset";
    case ReadStatus::MMIOFailure: return "mmio-read-failed";
    case ReadStatus::ControllerError: return "controller-error";
    case ReadStatus::Timeout: return "controller-timeout";
    }
    return "unknown-read-error";
}

} } // namespace Ath9k::AR9287NVRAM
