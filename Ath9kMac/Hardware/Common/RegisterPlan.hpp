#pragma once
#include <stdint.h>
#include <stddef.h>

namespace Ath9k {
// Fixed capacity: no allocation in the kernel's RF preparation path.
struct RegisterOperation {
    uint32_t offset = 0;
    uint32_t mask = 0;
    uint32_t bits = 0;
    uint32_t delayUs = 0;
};
struct RegisterPlan {
    static constexpr size_t kCapacity = 64;
    RegisterOperation entries[kCapacity] = {};
    size_t count = 0;
    bool add(uint32_t offset, uint32_t mask, uint32_t bits, uint32_t delayUs = 0) {
        if (!mask || (offset & 3U) || offset >= 0x10000U || count == kCapacity)
            return false;
        entries[count++] = {offset, mask, bits & mask, delayUs};
        return true;
    }
    bool put(uint32_t offset, uint32_t value) {
        return add(offset, 0xffffffffU, value);
    }
    static constexpr uint32_t apply(uint32_t old, const RegisterOperation &op) {
        return (old & ~op.mask) | op.bits;
    }
};
}
