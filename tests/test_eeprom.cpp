#include "../Ath9kMac/Hardware/EEPROM/AR9287EEPROM.hpp"
#include "../Ath9kMac/Hardware/EEPROM/AR9287Calibration.hpp"
#include "../Ath9kMac/Hardware/EEPROM/AR9287NVRAM.hpp"

#include <assert.h>
#include <initializer_list>
#include <stdint.h>
#include <string.h>

using namespace Ath9k;

static void barrier() {}
static void delayUs(uint32_t) {}

static void setByte(uint16_t *words, size_t index, uint8_t byte)
{
    const size_t i = index / 2;
    if (index & 1)
        words[i] = static_cast<uint16_t>((words[i] & 0x00ffU) | (byte << 8));
    else
        words[i] = static_cast<uint16_t>((words[i] & 0xff00U) | byte);
}

static void set16(uint16_t *words, size_t index, uint16_t value, bool big)
{
    setByte(words, index, static_cast<uint8_t>(big ? (value >> 8) : value));
    setByte(words, index + 1, static_cast<uint8_t>(big ? value : (value >> 8)));
}

static void set32(uint16_t *words, size_t index, uint32_t value, bool big)
{
    for (size_t i = 0; i < 4; ++i) {
        const size_t shift = big ? (3 - i) * 8 : i * 8;
        setByte(words, index + i, static_cast<uint8_t>(value >> shift));
    }
}

static void fixChecksum(uint16_t *words, size_t count)
{
    words[1] = 0;
    uint16_t checksum = 0;
    for (size_t i = 0; i < count; ++i)
        checksum ^= words[i];
    words[1] = static_cast<uint16_t>(checksum ^ 0xffffU);
}

static void fixture(uint16_t *words, size_t count, bool bigEndian = false)
{
    memset(words, 0, count * sizeof(uint16_t));
    set16(words, 0, static_cast<uint16_t>(count * 2), bigEndian);
    set16(words, 4, 0xe003U, bigEndian);
    setByte(words, 6, 0x22);
    setByte(words, 7, bigEndian ? 1 : 0);
    set16(words, 8, 0x1234, bigEndian);
    set16(words, 10, 0x5678, bigEndian);
    const uint8_t mac[] = {0x02, 0x12, 0x34, 0x56, 0x78, 0x9a};
    for (size_t i = 0; i < sizeof(mac); ++i)
        setByte(words, 12 + i, mac[i]);
    setByte(words, 18, 3);
    setByte(words, 19, 3);

    uint16_t sum = 0;
    for (size_t i = 0; i < count; ++i)
        sum ^= words[i];
    words[1] = static_cast<uint16_t>(sum ^ 0xffffU);
}

int main()
{
    static_assert(AR9287EEPROM::kStartWord == 128, "PCI-only image start");
    static_assert(AR9287EEPROM::kLayoutBytes == 727, "packed AR9287 image");
    static_assert(AR9287EEPROM::kLayoutWords == 363, "Linux word-count truncation");
    static_assert(AR9287NVRAM::kReadBase + (128U << 2) == 0x2200,
                  "correct PCI EEPROM read address");

    uint16_t words[64] = {};
    fixture(words, 64);
    AR9287EEPROM::BoardInfo board;
    assert(AR9287EEPROM::parse(words, 64, false, board) == AR9287EEPROM::ParseStatus::OK);
    assert(board.checksumValid && board.version == 0xe003);
    assert(board.versionMajor == 14 && board.versionMinor == 3);
    assert(board.lengthBytes == 128 && board.regulatoryDomain[0] == 0x1234);
    assert(board.rxMask == 3 && board.txMask == 3 && board.mac[5] == 0x9a);

    // Linux uses the floor of length/2. An odd declared byte length does
    // not invalidate an otherwise correct AR9287 EEPROM checksum.
    fixture(words, 64);
    set16(words, 0, 129, false);
    words[1] ^= 1;
    assert(AR9287EEPROM::checksumWordCount(129) == 64);
    assert(AR9287EEPROM::parse(words, 64, false, board) == AR9287EEPROM::ParseStatus::OK);
    assert(board.lengthBytes == 129);

    // A declared length greater than the fixed packed layout is clamped for
    // checksum validation, as in Linux ath9k/eeprom_9287.c.
    uint16_t full[AR9287EEPROM::kLayoutWords] = {};
    fixture(full, AR9287EEPROM::kLayoutWords);
    set16(full, 0, 2000, false);
    full[1] = 0;
    uint16_t checksum = 0;
    for (const auto w : full)
        checksum ^= w;
    full[1] = static_cast<uint16_t>(checksum ^ 0xffffU);
    assert(AR9287EEPROM::checksumWordCount(2000) == AR9287EEPROM::kLayoutWords);
    assert(AR9287EEPROM::parse(full, AR9287EEPROM::kLayoutWords, false, board) ==
           AR9287EEPROM::ParseStatus::OK);
    assert(board.lengthBytes == 2000);

    fixture(words, 64);
    words[20] ^= 1;
    assert(AR9287EEPROM::parse(words, 64, false, board) ==
           AR9287EEPROM::ParseStatus::ChecksumMismatch);
    fixture(words, 64);
    words[1] ^= 0x3000U;
    words[2] = 0xd003; // incorrect EEPROM major, checksum adjusted
    assert(AR9287EEPROM::parse(words, 64, false, board) ==
           AR9287EEPROM::ParseStatus::UnsupportedVersion);
    fixture(words, 64);
    assert(AR9287EEPROM::parse(words, 63, false, board) ==
           AR9287EEPROM::ParseStatus::InvalidLength);

    fixture(words, 64);
    setByte(words, 12, 0x03); // invalid multicast source MAC
    words[1] ^= 1;
    assert(AR9287EEPROM::parse(words, 64, false, board) ==
           AR9287EEPROM::ParseStatus::InvalidMac);

    fixture(words, 64, true);
    assert(AR9287EEPROM::parse(words, 64, false, board) == AR9287EEPROM::ParseStatus::OK);
    assert(board.bigEndianFields && board.regulatoryDomain[1] == 0x5678);

    fixture(words, 64);
    for (auto &word : words)
        word = AR9287EEPROM::swapped16(word);
    assert(AR9287EEPROM::parse(words, 64, true, board) == AR9287EEPROM::ParseStatus::OK);
    bool swap = false;
    assert(AR9287EEPROM::determineWordSwap(0xa55a, swap) && !swap);
    assert(AR9287EEPROM::determineWordSwap(0x5aa5, swap) && swap);
    assert(!AR9287EEPROM::determineWordSwap(0xffff, swap));

    // Exercise all packed AR9287 modal/pier/power/CTL offsets with odd byte
    // addresses as well as the final CTL record ending at byte 725.
    static_assert(AR9287Calibration::kReadableBytes == 726, "no padding read");
    for (const bool big : {false, true}) {
        uint16_t image[AR9287EEPROM::kLayoutWords] = {};
        fixture(image, AR9287EEPROM::kLayoutWords, big);
        set16(image, 0, 727, big);
        setByte(image, 31, 1); // open-loop calibration data
        setByte(image, 32, static_cast<uint8_t>(-7));
        setByte(image, 33, static_cast<uint8_t>(-8));
        setByte(image, 34, 9);
        set16(image, 20, 0x0015, big);
        const size_t modal = AR9287Calibration::kModalOffset;
        set32(image, modal, 0x12345678, big);
        set32(image, modal + 4, 0xa1b2c3d4, big);
        set32(image, modal + 8, 0x89abcdef, big);
        setByte(image, modal + 12, 0xfd); // signed gain -3
        setByte(image, modal + 13, 5);
        setByte(image, modal + 24, 0xa2); // signed NF threshold -94
        setByte(image, modal + 25, 0x9f);
        // Packed AR9287 modal fields later consumed by the board planner.
        setByte(image, modal + 14, 32); // switchSettling
        setByte(image, modal + 15, 11);
        setByte(image, modal + 16, 12);
        setByte(image, modal + 17, 13);
        setByte(image, modal + 18, 14);
        setByte(image, modal + 19, 0xf7); // signed adcDesiredSize=-9
        setByte(image, modal + 20, 9);
        setByte(image, modal + 21, 10);
        setByte(image, modal + 22, 11);
        setByte(image, modal + 23, 12);
        setByte(image, modal + 28, 0xff); // iqI chain0=-1
        setByte(image, modal + 29, 2);
        setByte(image, modal + 30, 0xfe); // iqQ chain0=-2
        setByte(image, modal + 31, 3);
        setByte(image, modal + 33, 4);
        setByte(image, modal + 34, 5);
        setByte(image, modal + 35, 6);
        setByte(image, modal + 37, 7);
        setByte(image, modal + 38, 8);
        setByte(image, modal + 39, 9);
        setByte(image, modal + 40, 10);
        setByte(image, modal + 41, 20);
        setByte(image, modal + 26, 3);
        setByte(image, modal + 27, 2);
        setByte(image, modal + 32, 7);
        setByte(image, modal + 36, 2);
        setByte(image, modal + 42, 4);

        for (size_t i = 0; i < AR9287Calibration::kSpurs; ++i)
            set16(image, AR9287Calibration::kSpurOffset + i * 4, 0x8000, big);
        set16(image, AR9287Calibration::kSpurOffset, 0x0984, big);
        setByte(image, AR9287Calibration::kSpurOffset + 2, 4);
        setByte(image, AR9287Calibration::kSpurOffset + 3, 8);

        setByte(image, AR9287Calibration::kPierBinsOffset, 112);
        setByte(image, AR9287Calibration::kPierBinsOffset + 1, 137);
        setByte(image, AR9287Calibration::kPierBinsOffset + 2, 0xff);
        setByte(image, AR9287Calibration::kPierDataOffset, 17);
        setByte(image, AR9287Calibration::kPierDataOffset + 40, 18);
        setByte(image, AR9287Calibration::kPierDataOffset + 5 * 40 + 39, 99);

        setByte(image, AR9287Calibration::kCCKOffset, 112);
        setByte(image, AR9287Calibration::kCCKOffset + 1, 34);
        setByte(image, AR9287Calibration::kOFDMOffset, 137);
        setByte(image, AR9287Calibration::kOFDMOffset + 1, 32);
        setByte(image, AR9287Calibration::kHT20Offset, 112);
        setByte(image, AR9287Calibration::kHT20Offset + 8, 28);
        setByte(image, AR9287Calibration::kHT40Offset, 137);
        setByte(image, AR9287Calibration::kHT40Offset + 1, 25);
        setByte(image, AR9287Calibration::kCtlIndexOffset, 0x42);
        setByte(image, AR9287Calibration::kCtlIndexOffset + 1, 0x43);
        setByte(image, AR9287Calibration::kCtlIndexOffset + 3, 0x46);
        setByte(image, AR9287Calibration::kCtlDataOffset, 112);
        setByte(image, AR9287Calibration::kCtlDataOffset + 1, 0x5a);
        setByte(image, AR9287Calibration::kReadableBytes - 1, 0x7a);
        fixChecksum(image, AR9287EEPROM::kLayoutWords);

        uint16_t original[AR9287EEPROM::kLayoutWords];
        memcpy(original, image, sizeof(image));
        AR9287Calibration::Decoded decoded;
        assert(AR9287Calibration::decode(image, AR9287EEPROM::kLayoutWords, false,
                                         decoded) == AR9287Calibration::DecodeStatus::OK);
        assert(decoded.openLoop && decoded.modalVersion == 4);
        assert(decoded.eepromMinor==3 && decoded.txMask==3 && decoded.rxMask==3);
        assert(decoded.powerTableOffsetDb==-7 && decoded.temperatureSlope==-8 && decoded.temperatureSlopePALOn==9);
        assert(decoded.rfSilent==0x15 && decoded.regulatoryDomain[0]==0x1234);
        assert(decoded.antennaControl[0] == 0x12345678 &&
               decoded.antennaControl[1] == 0xa1b2c3d4 &&
               decoded.antennaControlCommon == 0x89abcdef);
        assert(decoded.antennaGain[0] == -3 && decoded.noiseFloorThreshold[0] == -94);
        assert(decoded.xpdGain == 3 && decoded.pdGainOverlap == 7);
        assert(decoded.switchSettling == 32 && decoded.txRxAtten[0] == 11 &&
               decoded.txRxAtten[1] == 12 && decoded.rxTxMargin[0] == 13);
        assert(decoded.adcDesiredSize == -9 && decoded.txEndToXpaOff == 9 &&
               decoded.txEndToRxOn == 10 && decoded.txFrameToXpaOn == 11);
        assert(decoded.thresh62 == 12 && decoded.iqCalI[0] == -1 &&
               decoded.iqCalQ[0] == -2 && decoded.iqCalI[1] == 2);
        assert(decoded.xpaBiasLevel == 4 && decoded.txFrameToDataStart == 5 &&
               decoded.txFrameToPaOn == 6 && decoded.bswAtten[0] == 7 &&
               decoded.bswAtten[1] == 8 && decoded.bswMargin[0] == 9 &&
               decoded.bswMargin[1] == 10 && decoded.swSettleHT40 == 20);
        assert(decoded.spurCount == 1 && decoded.spurs[0].channel == 0x0984);
        assert(decoded.spurs[0].rangeLow == 4 && decoded.spurs[0].rangeHigh == 8);
        assert(decoded.pierCount == 2 && decoded.pierBins[0] == 112);
        assert(decoded.calibration[0][0].raw[0] == 17 &&
               decoded.calibration[1][2].raw[39] == 99);
        assert(decoded.cckCount == 1 && decoded.cck[0].powerTwiceDb[0] == 34);
        assert(decoded.ofdmCount == 1 && decoded.ofdm[0].channelBin == 137);
        assert(decoded.ht20Count == 1 && decoded.ht20[0].powerTwiceDb[7] == 28);
        assert(decoded.ht40Count == 1 && decoded.ht40[0].powerTwiceDb[0] == 25);
        assert(decoded.ctlCount == 2 && decoded.ctl[0].index == 0x42);
        assert(decoded.ctl[0].edges[0][0].control == 0x5a);
        assert(decoded.ctl[11].edges[1][3].control == 0x7a);
        assert(memcmp(original, image, sizeof(image)) == 0); // read-only decoder

        assert(AR9287Calibration::decode(image, AR9287EEPROM::kLayoutWords - 1,
                                         false, decoded) ==
               AR9287Calibration::DecodeStatus::IncompleteImage);
        image[100] ^= 1;
        assert(AR9287Calibration::decode(image, AR9287EEPROM::kLayoutWords,
                                         false, decoded) ==
               AR9287Calibration::DecodeStatus::InvalidBaseHeader);
        image[100] ^= 1;
        set16(image, 0, 400, big);
        fixChecksum(image, AR9287EEPROM::checksumWordCount(400));
        assert(AR9287Calibration::decode(image, AR9287EEPROM::kLayoutWords,
                                         false, decoded) ==
               AR9287Calibration::DecodeStatus::IncompleteImage);

        // A swapped 16-bit EEPROM controller byte orientation is independent
        // of the EEPROM multi-byte field endian flag.
        memcpy(image, original, sizeof(image));
        for (auto &word : image)
            word = AR9287EEPROM::swapped16(word);
        assert(AR9287Calibration::decode(image, AR9287EEPROM::kLayoutWords, true,
                                         decoded) == AR9287Calibration::DecodeStatus::OK);
        assert(decoded.spurs[0].channel == 0x0984 &&
               decoded.antennaControlCommon == 0x89abcdef);
    }

    static uint32_t fakeRegisters[0x4100 / 4] = {};
    fakeRegisters[AR9287NVRAM::kStatusData / 4] = 0x1234;
    ReadOnlyMMIO mmio;
    mmio.attach(fakeRegisters, sizeof(fakeRegisters), barrier);
    uint16_t readData = 0;
    assert(AR9287NVRAM::readWord(mmio, 128, readData, delayUs) ==
           AR9287NVRAM::ReadStatus::OK && readData == 0x1234);
    assert(AR9287NVRAM::readWord(mmio, 0x0ae0, readData, delayUs) ==
           AR9287NVRAM::ReadStatus::BadOffset);
    fakeRegisters[AR9287NVRAM::kStatusData / 4] = AR9287NVRAM::kProtectedAccess;
    assert(AR9287NVRAM::readWord(mmio, 128, readData, delayUs) ==
           AR9287NVRAM::ReadStatus::ControllerError);
    fakeRegisters[AR9287NVRAM::kStatusData / 4] = AR9287NVRAM::kBusy;
    assert(AR9287NVRAM::readWord(mmio, 128, readData, delayUs, 3) ==
           AR9287NVRAM::ReadStatus::Timeout);
    mmio.detach();
    assert(AR9287NVRAM::readWord(mmio, 128, readData, delayUs) ==
           AR9287NVRAM::ReadStatus::MMIOFailure);
}
