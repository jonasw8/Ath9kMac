#pragma once

#include <stddef.h>
#include <stdint.h>

namespace Ath9k { namespace AR9287EEPROM {

// AR9287 PCI EEPROM (not the AR9287-HTC USB offset). Offsets below are
// relative to the beginning of the AR9287 EEPROM image, in bytes.
constexpr uint16_t kStartWord = 128;
constexpr size_t kHeaderWords = 32;  // 64-byte base_eep_ar9287_header
// Layout derived from Linux ath9k/eeprom.h struct ar9287_eeprom (__packed):
// 64-byte base + 32 customer + 99 modal + calibration/targets/CTL + padding.
// Linux reads sizeof(struct ar9287_eeprom) / sizeof(u16) words, truncating
// the final byte of an odd-length packed structure.
constexpr size_t kLayoutBytes = 64 + 32 + 99 + 3 + (2 * 3 * 40) +
                                 (3 * 5 * 2) + (3 * 9 * 2) + 12 +
                                 (12 * 2 * 4 * 2) + 1;
static_assert(kLayoutBytes == 727, "AR9287 packed EEPROM layout changed");
constexpr size_t kLayoutWords = kLayoutBytes / sizeof(uint16_t);
constexpr uint16_t kMagicLE = 0xa55a;
constexpr uint16_t kExpectedMajor = 0xe;

enum class ParseStatus : uint8_t {
    OK,
    InvalidLength,
    ChecksumMismatch,
    UnsupportedVersion,
    InvalidMac,
};

struct BoardInfo {
    uint16_t lengthBytes = 0;
    uint16_t version = 0;
    uint16_t versionMajor = 0;
    uint16_t versionMinor = 0;
    uint16_t regulatoryDomain[2] = {};
    uint8_t mac[6] = {};
    uint8_t opCapFlags = 0;
    uint8_t rxMask = 0;
    uint8_t txMask = 0;
    bool bigEndianFields = false;
    bool checksumValid = false;
};

// 'wordSwap' describes the magic-byte orientation returned by the EEPROM
// controller. Big-endian multi-byte fields are separately marked by eepMisc.
constexpr uint16_t swapped16(uint16_t v)
{
    return static_cast<uint16_t>((v << 8) | (v >> 8));
}

inline uint8_t byteAt(const uint16_t *words, size_t index, bool wordSwap)
{
    const uint16_t word = wordSwap ? swapped16(words[index / 2]) : words[index / 2];
    return static_cast<uint8_t>((index & 1) ? (word >> 8) : word);
}

inline uint16_t field16(const uint16_t *words, size_t index,
                        bool wordSwap, bool bigEndian)
{
    const uint16_t low = byteAt(words, index, wordSwap);
    const uint16_t high = byteAt(words, index + 1, wordSwap);
    return bigEndian ? static_cast<uint16_t>((low << 8) | high)
                     : static_cast<uint16_t>(low | (high << 8));
}

inline bool determineWordSwap(uint16_t magic, bool &swap)
{
    if (magic == kMagicLE) {
        swap = false;
        return true;
    }
    if (magic == swapped16(kMagicLE)) {
        swap = true;
        return true;
    }
    return false;
}

inline bool headerLength(const uint16_t *words, size_t count, bool wordSwap,
                         uint16_t &lengthBytes)
{
    if (!words || count < 4)
        return false;

    const bool bigEndian = (byteAt(words, 7, wordSwap) & 0x01U) != 0;
    lengthBytes = field16(words, 0, wordSwap, bigEndian);
    // The original driver uses length / 2 (and clamps to sizeof layout / 2).
    // Do not require an even byte length or reject a declared length larger
    // than the fixed hardware layout. The parser never reads past its buffer.
    return lengthBytes >= kHeaderWords * 2;
}

constexpr size_t checksumWordCount(uint16_t lengthBytes)
{
    const size_t declared = lengthBytes / sizeof(uint16_t);
    return declared < kLayoutWords ? declared : kLayoutWords;
}

inline ParseStatus parse(const uint16_t *words, size_t count,
                         bool wordSwap, BoardInfo &out)
{
    out = {};
    uint16_t length = 0;
    if (!headerLength(words, count, wordSwap, length) ||
        count < checksumWordCount(length) || count > kLayoutWords)
        return ParseStatus::InvalidLength;

    out.lengthBytes = length;
    out.bigEndianFields = (byteAt(words, 7, wordSwap) & 0x01U) != 0;

    uint16_t checksum = 0;
    for (size_t i = 0; i < checksumWordCount(length); ++i)
        checksum ^= wordSwap ? swapped16(words[i]) : words[i];
    if (checksum != 0xffffU)
        return ParseStatus::ChecksumMismatch;
    out.checksumValid = true;

    out.version = field16(words, 4, wordSwap, out.bigEndianFields);
    out.versionMajor = static_cast<uint16_t>((out.version & 0xf000U) >> 12);
    out.versionMinor = static_cast<uint16_t>(out.version & 0x0fffU);
    if (out.versionMajor != kExpectedMajor || out.versionMinor < 1)
        return ParseStatus::UnsupportedVersion;

    out.opCapFlags = byteAt(words, 6, wordSwap);
    out.regulatoryDomain[0] = field16(words, 8, wordSwap, out.bigEndianFields);
    out.regulatoryDomain[1] = field16(words, 10, wordSwap, out.bigEndianFields);
    out.rxMask = byteAt(words, 18, wordSwap);
    out.txMask = byteAt(words, 19, wordSwap);

    bool allZero = true;
    bool allFF = true;
    for (size_t i = 0; i < 6; ++i) {
        out.mac[i] = byteAt(words, 12 + i, wordSwap);
        allZero = allZero && out.mac[i] == 0;
        allFF = allFF && out.mac[i] == 0xffU;
    }
    if (allZero || allFF || (out.mac[0] & 1U))
        return ParseStatus::InvalidMac;

    return ParseStatus::OK;
}

inline const char *parseStatusName(ParseStatus status)
{
    switch (status) {
    case ParseStatus::OK: return "validated";
    case ParseStatus::InvalidLength: return "invalid-length";
    case ParseStatus::ChecksumMismatch: return "checksum-mismatch";
    case ParseStatus::UnsupportedVersion: return "unsupported-version";
    case ParseStatus::InvalidMac: return "invalid-mac";
    }
    return "unknown-parse-error";
}

} } // namespace Ath9k::AR9287EEPROM
