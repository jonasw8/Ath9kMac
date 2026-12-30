#pragma once

#include <stdint.h>

namespace Ath9k {

// Portable, deliberately read-only access to a mapped register aperture.
// The owner must keep the mapping alive and block reads during device teardown.
class ReadOnlyMMIO {
public:
    using Barrier = void (*)();

    static constexpr bool valid32(uint64_t length, uint32_t offset)
    {
        return (offset & 3U) == 0 && length >= 4 &&
               static_cast<uint64_t>(offset) <= length - 4;
    }

    void attach(volatile void *base, uint64_t length, Barrier barrier)
    {
        _base = static_cast<volatile uint8_t *>(base);
        _length = length;
        _barrier = barrier;
    }

    void detach()
    {
        _base = nullptr;
        _length = 0;
        _barrier = nullptr;
    }

    bool read32(uint32_t offset, uint32_t &value) const
    {
        if (!_base || !_barrier || !valid32(_length, offset))
            return false;

        // Initial PCIe target is little-endian x86_64; register values must
        // be byte-swapped if this layer is ever ported to another host ISA.
        _barrier();
        value = *reinterpret_cast<volatile const uint32_t *>(_base + offset);
        _barrier();
        return true;
    }

private:
    volatile uint8_t *_base = nullptr;
    uint64_t _length = 0;
    Barrier _barrier = nullptr;
};

} // namespace Ath9k
