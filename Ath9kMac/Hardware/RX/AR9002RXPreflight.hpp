#pragma once
#include <stddef.h>
#include <stdint.h>

// AR9002 read-only register survey. Successful mapped MMIO access does NOT
// prove that a PCIe device returned usable register contents. All-ones and
// diagnostic poison patterns are invalid samples. Zero is not automatically
// invalid: several legitimate control registers reset to zero.
namespace Ath9k { namespace AR9002RXPreflight {

struct Register {
    uint32_t offset;
    const char *name;
};
constexpr Register kRegisters[] = {
    {0x0008U, "Command"},
    {0x0034U, "RXCFG"},
    {0x0024U, "IER"},
    {0x803cU, "Filter"},
    {0x8048U, "DIAG"},
    {0x981cU, "PHYActive"},
};
constexpr size_t kRegisterCount = sizeof(kRegisters) / sizeof(kRegisters[0]);

// Common access-poison values, NOT a comprehensive MMIO error detector.
constexpr bool suspicious(uint32_t raw) {
    return raw == 0xdeadbeefU || raw == 0xffffffffU ||
           raw == 0xbaadf00dU || raw == 0xfeeefeeeU;
}

enum class Status : uint8_t {
    NotRun, MMIOReadFailed, InvalidRegisterValues,
    UniformValuesUnconfirmed, UnpoweredSnapshotOnly,
    PoweredReadOnlyComplete
};
inline const char *statusName(Status s) {
    switch (s) {
    case Status::NotRun: return "not-run";
    case Status::MMIOReadFailed: return "mmio-read-failed";
    case Status::InvalidRegisterValues: return "invalid-register-values";
    case Status::UniformValuesUnconfirmed: return "uniform-register-values-unconfirmed";
    case Status::UnpoweredSnapshotOnly: return "unpowered-snapshot-only";
    case Status::PoweredReadOnlyComplete: return "powered-read-only-complete";
    }
    return "unknown";
}

using Read32 = bool (*)(void *, uint32_t, uint32_t *);
struct Report {
    uint32_t raw[kRegisterCount] = {};
    bool valid[kRegisterCount] = {};
    unsigned reads = 0;
    unsigned invalid = 0;
    unsigned uniform = 0;
    uint32_t failureOffset = 0;
    Status status = Status::NotRun;
    bool rtcPowered = false;
};

inline Status inspect(Read32 read, void *context, bool rtcPowered, Report &out) {
    out = Report();
    out.rtcPowered = rtcPowered;
    if (!read) {
        out.status = Status::MMIOReadFailed;
        return out.status;
    }
    for (size_t i = 0; i < kRegisterCount; ++i) {
        uint32_t value = 0;
        if (!read(context, kRegisters[i].offset, &value)) {
            out.failureOffset = kRegisters[i].offset;
            out.status = Status::MMIOReadFailed;
            return out.status;
        }
        out.raw[i] = value;
        out.valid[i] = !suspicious(value);
        if (!out.valid[i]) ++out.invalid;
        ++out.reads;
    }
    for (size_t i = 1; i < kRegisterCount; ++i)
        if (out.raw[i] == out.raw[0]) ++out.uniform;
    if (out.invalid) out.status = Status::InvalidRegisterValues;
    else if (out.uniform == kRegisterCount - 1)
        out.status = Status::UniformValuesUnconfirmed;
    else
        out.status = rtcPowered ? Status::PoweredReadOnlyComplete
                                : Status::UnpoweredSnapshotOnly;
    return out.status;
}
inline bool reliablePoweredSample(const Report &report) {
    return report.status == Status::PoweredReadOnlyComplete &&
           report.reads == kRegisterCount && report.rtcPowered;
}
static_assert(kRegisterCount == 6, "RX survey register list changed");
static_assert(suspicious(0xdeadbeefU) && !suspicious(0),
              "MMIO sanity check must preserve legitimate zero reads");
} } // namespace Ath9k::AR9002RXPreflight
