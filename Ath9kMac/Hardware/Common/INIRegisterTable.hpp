#pragma once

#include "ReadOnlyMMIO.hpp"
#include <stddef.h>
#include <stdint.h>

// Family-independent register/value representation used by the Linux ath9k
// PHY INI plans. Preserve source-table order: some stages require a precise
// register sequence, even if they share an address with another stage.
namespace Ath9k { namespace INI {

struct RegisterValue {
    uint32_t offset;
    uint32_t value;
};

template <size_t N>
constexpr bool validOffsets(const RegisterValue (&rows)[N], uint64_t barLength)
{
    if (!N)
        return false;
    for (size_t i = 0; i < N; ++i) {
        if (!ReadOnlyMMIO::valid32(barLength, rows[i].offset))
            return false;
    }
    return true;
}

template <size_t N>
inline uint32_t fingerprint(const RegisterValue (&rows)[N])
{
    uint32_t hash = 2166136261U;
    for (size_t i = 0; i < N; ++i) {
        hash = (hash ^ rows[i].offset) * 16777619U;
        hash = (hash ^ rows[i].value) * 16777619U;
    }
    return hash;
}

template <size_t N>
constexpr bool findValue(const RegisterValue (&rows)[N], uint32_t offset,
                         uint32_t &value)
{
    for (size_t i = 0; i < N; ++i) {
        if (rows[i].offset == offset) {
            value = rows[i].value;
            return true;
        }
    }
    return false;
}

} } // namespace Ath9k::INI
