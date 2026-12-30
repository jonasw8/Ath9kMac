// EEPROM read/decode and read-only board audit, separate from PCI lifecycle.
#include "Ath9kPCIDevice.hpp"
#include "../Hardware/Families/AR9002/AR9287RFPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287BoardValues.hpp"
#include "../Hardware/Families/AR9002/AR9287OLCPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287AnalogPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287BringupPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287ChannelPlan.hpp"
#include "../Hardware/EEPROM/AR9287EEPROM.hpp"
#include "../Hardware/EEPROM/AR9287Calibration.hpp"
#include "../Hardware/EEPROM/AR9287NVRAM.hpp"
#include <IOKit/IOLib.h>
#include <libkern/libkern.h>

namespace {
void ath9kEEPROMDelay(uint32_t microseconds) { IODelay(microseconds); }
} // namespace

void Ath9kPCIDevice::inspectAR9287EEPROM()
{
    using namespace Ath9k;
    _boardCalibrationValid = false;
    setProperty("Ath9kEEPROMStatus", "reading");

    uint16_t magic = 0;
    const auto magicRead = AR9287NVRAM::readWord(_registers, 0, magic, ath9kEEPROMDelay);
    if (magicRead != AR9287NVRAM::ReadStatus::OK) {
        setProperty("Ath9kEEPROMStatus", AR9287NVRAM::readStatusName(magicRead));
        IOLog("Ath9kMac: EEPROM magic read failed (%s)\n",
              AR9287NVRAM::readStatusName(magicRead));
        return;
    }
    setProperty("Ath9kEEPROMMagicRaw", static_cast<UInt64>(magic), 16);

    bool swapWords = false;
    if (!AR9287EEPROM::determineWordSwap(magic, swapWords)) {
        setProperty("Ath9kEEPROMStatus", "invalid-magic");
        IOLog("Ath9kMac: EEPROM magic mismatch (%04x)\n", magic);
        return;
    }
    setProperty("Ath9kEEPROMWordSwap", swapWords);

    // Publish raw words before validation, so incorrect byte order or an
    // unexpectedly large declared length can be diagnosed on actual boards.
    uint16_t header[8] = {};
    for (uint16_t i = 0; i < 8; ++i) {
        const uint16_t address = static_cast<uint16_t>(AR9287EEPROM::kStartWord + i);
        const auto result = AR9287NVRAM::readWord(_registers, address, header[i],
                                                   ath9kEEPROMDelay);
        if (result != AR9287NVRAM::ReadStatus::OK) {
            setProperty("Ath9kEEPROMStatus", AR9287NVRAM::readStatusName(result));
            setProperty("Ath9kEEPROMFailedWord", static_cast<UInt64>(address), 16);
            IOLog("Ath9kMac: EEPROM header read failed at word %u (%s)\n",
                  address, AR9287NVRAM::readStatusName(result));
            return;
        }
        char key[40];
        snprintf(key, sizeof(key), "Ath9kEEPROMHeaderWord%u", i);
        setProperty(key, static_cast<UInt64>(header[i]), 16);
    }

    const UInt16 lengthLE = AR9287EEPROM::field16(header, 0, swapWords, false);
    const UInt16 lengthBE = AR9287EEPROM::field16(header, 0, swapWords, true);
    const UInt16 versionLE = AR9287EEPROM::field16(header, 4, swapWords, false);
    const UInt16 versionBE = AR9287EEPROM::field16(header, 4, swapWords, true);
    const UInt8 eepMisc = AR9287EEPROM::byteAt(header, 7, swapWords);
    setProperty("Ath9kEEPROMDeclaredLengthLE", static_cast<UInt64>(lengthLE), 16);
    setProperty("Ath9kEEPROMDeclaredLengthBE", static_cast<UInt64>(lengthBE), 16);
    setProperty("Ath9kEEPROMHeaderVersionLE", static_cast<UInt64>(versionLE), 16);
    setProperty("Ath9kEEPROMHeaderVersionBE", static_cast<UInt64>(versionBE), 16);
    setProperty("Ath9kEEPROMHeaderEepMisc", static_cast<UInt64>(eepMisc), 8);
    setProperty("Ath9kEEPROMHeaderBigEndianFields", (eepMisc & 1U) != 0);
    setProperty("Ath9kEEPROMLayoutBytes", static_cast<UInt64>(AR9287EEPROM::kLayoutBytes), 32);
    setProperty("Ath9kEEPROMLayoutWords", static_cast<UInt64>(AR9287EEPROM::kLayoutWords), 32);

    uint16_t length = 0;
    const bool lengthOK = AR9287EEPROM::headerLength(header, 8, swapWords, length);
    setProperty("Ath9kEEPROMDeclaredLengthBytes", static_cast<UInt64>(length), 16);
    IOLog("Ath9kMac: AR9287 EEPROM header length LE=%u BE=%u chosen=%u misc=%02x version LE=%04x BE=%04x\n",
          lengthLE, lengthBE, length, eepMisc, versionLE, versionBE);
    if (!lengthOK) {
        setProperty("Ath9kEEPROMStatus", "invalid-length");
        IOLog("Ath9kMac: AR9287 EEPROM declared length is shorter than base header\n");
        return;
    }
    setProperty("Ath9kEEPROMLengthBytes", static_cast<UInt64>(length), 16);
    const size_t count = AR9287EEPROM::kLayoutWords;
    const size_t checksumWords = AR9287EEPROM::checksumWordCount(length);
    setProperty("Ath9kEEPROMChecksumWords", static_cast<UInt64>(checksumWords), 32);
    setProperty("Ath9kEEPROMDeclaredLengthClamped", length / 2 > count);
    const size_t bytes = count * sizeof(uint16_t);
    uint16_t *words = static_cast<uint16_t *>(IOMalloc(bytes));
    if (!words) {
        setProperty("Ath9kEEPROMStatus", "allocation-failed");
        return;
    }

    for (size_t i = 0; i < 8; ++i)
        words[i] = header[i];

    AR9287NVRAM::ReadStatus readResult = AR9287NVRAM::ReadStatus::OK;
    for (size_t i = 8; i < count; ++i) {
        const uint16_t address = static_cast<uint16_t>(AR9287EEPROM::kStartWord + i);
        readResult = AR9287NVRAM::readWord(_registers, address, words[i],
                                            ath9kEEPROMDelay);
        if (readResult != AR9287NVRAM::ReadStatus::OK) {
            setProperty("Ath9kEEPROMFailedWord", static_cast<UInt64>(address), 16);
            break;
        }
    }

    if (readResult != AR9287NVRAM::ReadStatus::OK) {
        setProperty("Ath9kEEPROMStatus", AR9287NVRAM::readStatusName(readResult));
        IOLog("Ath9kMac: EEPROM image read stopped (%s)\n",
              AR9287NVRAM::readStatusName(readResult));
        IOFree(words, bytes);
        return;
    }

    AR9287EEPROM::BoardInfo board;
    const auto parsed = AR9287EEPROM::parse(words, count, swapWords, board);
    AR9287Calibration::Decoded calibration;
    AR9287Calibration::DecodeStatus calibrationStatus =
        AR9287Calibration::DecodeStatus::InvalidBaseHeader;
    if (parsed == AR9287EEPROM::ParseStatus::OK)
        calibrationStatus = AR9287Calibration::decode(words, count, swapWords, calibration);
    // No EEPROM pointers may outlive the allocation. The decoder stores
    // copies of all target, CTL and per-pier calibration records.
    IOFree(words, bytes);
    setProperty("Ath9kEEPROMChecksumValid", board.checksumValid);
    setProperty("Ath9kEEPROMStatus", AR9287EEPROM::parseStatusName(parsed));
    if (parsed != AR9287EEPROM::ParseStatus::OK) {
        IOLog("Ath9kMac: EEPROM validation failed (%s)\n",
              AR9287EEPROM::parseStatusName(parsed));
        return;
    }

    char macAddress[18];
    snprintf(macAddress, sizeof(macAddress), "%02X:%02X:%02X:%02X:%02X:%02X",
             board.mac[0], board.mac[1], board.mac[2], board.mac[3],
             board.mac[4], board.mac[5]);
    setProperty("Ath9kEEPROMMACAddress", macAddress);
    memcpy(_macAddress,board.mac,6);
    setProperty("Ath9kEEPROMVersionMajor", static_cast<UInt64>(board.versionMajor), 16);
    setProperty("Ath9kEEPROMVersionMinor", static_cast<UInt64>(board.versionMinor), 16);
    setProperty("Ath9kEEPROMBigEndianFields", board.bigEndianFields);
    setProperty("Ath9kEEPROMRegDomain0", static_cast<UInt64>(board.regulatoryDomain[0]), 16);
    setProperty("Ath9kEEPROMRegDomain1", static_cast<UInt64>(board.regulatoryDomain[1]), 16);
    setProperty("Ath9kEEPROMOpCapFlags", static_cast<UInt64>(board.opCapFlags), 8);
    setProperty("Ath9kEEPROMRXMask", static_cast<UInt64>(board.rxMask), 8);
    setProperty("Ath9kEEPROMTXMask", static_cast<UInt64>(board.txMask), 8);

    setProperty("Ath9kCalibrationStatus",
                AR9287Calibration::decodeStatusName(calibrationStatus));
    if (calibrationStatus == AR9287Calibration::DecodeStatus::OK) {
        _boardCalibration = calibration;
        _boardCalibrationValid = true;
        // Linux ath9k EEPROM modal board values, computed without MMIO.
        // These properties are evidence of *prepared* values, not an active RF.
        AR9287BoardValues::Plan digitalBoard;
        const auto boardResult = AR9287BoardValues::prepare(calibration, digitalBoard);
        setProperty("Ath9kBoardValuesPlanStatus",
                    boardResult == AR9287BoardValues::Result::OK
                        ? "prepared-read-only" : "invalid-eeprom-modal-data");
        setProperty("Ath9kBoardValuesDigitalOps",
                    static_cast<UInt64>(digitalBoard.count), 32);
        setProperty("Ath9kBoardValuesApplied", false);
        setProperty("Ath9kBoardValuesAnalogPending", true);
        setProperty("Ath9kBoardValuesTXPowerPending", true);
        AR9287OLCPlan::Plan olc;
        // AR9287 tested silicon is revision >=1; do not let the plan perform
        // OLC until reset, RF and board fields are operationally ready.
        uint32_t olcSrevRaw = 0;
        const bool olcSrevValid =
            _registers.read32(kAR9287SREVOffset, olcSrevRaw) &&
            isAR9287(decodeSREV(olcSrevRaw));
        // This deliberately accepts only the known 1.1+ revision profile.
        // An older revision stays unsupported until its OLC path is audited.
        const bool olcPlanReady = AR9287OLCPlan::prepare(
            olcSrevValid, olcSrevValid && decodeSREV(olcSrevRaw).macRevision >= 1, olc);
        setProperty("Ath9kOLCPlanStatus", olcPlanReady
                    ? "two-operations-planned-read-only" : "unsupported-revision");
        setProperty("Ath9kOLCAnalogShiftPending", olc.analogShiftRequired);
        setProperty("Ath9kOLCApplied", false);
        AR9287AnalogPlan::Plan analog;
        const bool analogPlanReady = AR9287AnalogPlan::prepare(
            calibration, olcPlanReady, analog);
        setProperty("Ath9kAR9287AnalogPlanStatus", analogPlanReady ?
                    "prepared-read-only" :
                    "unsupported-calibration-or-invalid-modal-data");
        setProperty("Ath9kAR9287AnalogOperationsPlanned",
                    static_cast<UInt64>(analog.count), 8);
        setProperty("Ath9kAR9287AnalogApplied", false);
        setProperty("Ath9kAR9287AnalogShiftDelayUs",
                    static_cast<UInt64>(AR9287AnalogPlan::kAnalogDelayUs), 16);
        // Audit EEPROM coverage for 2412 MHz / HT20 without deriving a TX
        // power limit or touching RF/analog registers. Regulatory policy is
        // deliberately still unknown at this stage.
        AR9287ChannelPlan::Report engineeringChannel;
        AR9287RFPlan::Report rf;
        uint32_t srevRaw = 0;
        if (_bar0Map && _registers.read32(kAR9287SREVOffset, srevRaw)) {
            AR9287ChannelPlan::prepare(
                decodeSREV(srevRaw), board.txMask, board.rxMask, 1,
                static_cast<uint64_t>(_bar0Map->getLength()), true,
                engineeringChannel);
            AR9287RFPlan::prepare(calibration, engineeringChannel,
                                  board.txMask, board.rxMask, rf);
        }
        setProperty("Ath9kRFBoardPlanStatus", AR9287RFPlan::resultName(rf.result));
        setProperty("Ath9kRFBoardFrequencyBin", static_cast<UInt64>(rf.frequencyBin), 8);
        setProperty("Ath9kRFBoardPierCount", static_cast<UInt64>(rf.validPierCount), 8);
        setProperty("Ath9kRFBoardNearestPierIndex", static_cast<UInt64>(rf.nearestPierIndex), 8);
        setProperty("Ath9kRFBoardNearestPierBin", static_cast<UInt64>(rf.nearestPierBin), 8);
        setProperty("Ath9kRFBoardInterpolationRequired", rf.interpolationRequired);
        setProperty("Ath9kRFBoardCCKTargetCount", static_cast<UInt64>(rf.cckTargets), 8);
        setProperty("Ath9kRFBoardOFDMTargetCount", static_cast<UInt64>(rf.ofdmTargets), 8);
        setProperty("Ath9kRFBoardHT20TargetCount", static_cast<UInt64>(rf.ht20Targets), 8);
        setProperty("Ath9kRFBoardCTLCount", static_cast<UInt64>(rf.ctlCount), 8);
        setProperty("Ath9kRFBoardOpenLoop", rf.openLoop);
        setProperty("Ath9kCalibrationMode", calibration.openLoop ? "open-loop" : "closed-loop");
        setProperty("Ath9kCalibrationModalVersion", static_cast<UInt64>(calibration.modalVersion), 8);
        setProperty("Ath9kCalibrationXpdGain", static_cast<UInt64>(calibration.xpdGain), 8);
        setProperty("Ath9kCalibrationPdGainOverlap", static_cast<UInt64>(calibration.pdGainOverlap), 8);
        setProperty("Ath9kCalibrationSpurCount", static_cast<UInt64>(calibration.spurCount), 8);
        setProperty("Ath9kCalibrationPierCount", static_cast<UInt64>(calibration.pierCount), 8);
        setProperty("Ath9kCalibrationCtlCount", static_cast<UInt64>(calibration.ctlCount), 8);
        for (size_t i = 0; i < AR9287Calibration::kPiers; ++i) {
            char key[48];
            snprintf(key, sizeof(key), "Ath9kCalibrationPier%uBin", static_cast<unsigned>(i));
            setProperty(key, static_cast<UInt64>(calibration.pierBins[i]), 8);
        }
        for (size_t chain = 0; chain < AR9287Calibration::kChains; ++chain) {
            char key[56];
            snprintf(key, sizeof(key), "Ath9kCalibrationAntennaGain%uRaw", static_cast<unsigned>(chain));
            setProperty(key, static_cast<UInt64>(static_cast<uint8_t>(calibration.antennaGain[chain])), 8);
            snprintf(key, sizeof(key), "Ath9kCalibrationNoiseFloor%uRaw", static_cast<unsigned>(chain));
            setProperty(key, static_cast<UInt64>(static_cast<uint8_t>(calibration.noiseFloorThreshold[chain])), 8);
        }
        const AR9287Calibration::Target *tables[] = {
            calibration.cck, calibration.ofdm, calibration.ht20, calibration.ht40
        };
        const char *names[] = {"CCK", "OFDM", "HT20", "HT40"};
        const uint8_t counts[] = {
            calibration.cckCount, calibration.ofdmCount,
            calibration.ht20Count, calibration.ht40Count
        };
        for (size_t t = 0; t < 4; ++t) {
            char key[56];
            snprintf(key, sizeof(key), "Ath9kCalibration%sCount", names[t]);
            setProperty(key, static_cast<UInt64>(counts[t]), 8);
            for (size_t i = 0; i < AR9287Calibration::kTargets; ++i) {
                if (!AR9287Calibration::validBin(tables[t][i].channelBin))
                    continue;
                snprintf(key, sizeof(key), "Ath9kCalibration%sFirstBin", names[t]);
                setProperty(key, static_cast<UInt64>(tables[t][i].channelBin), 8);
                snprintf(key, sizeof(key), "Ath9kCalibration%sFirstPower2x", names[t]);
                setProperty(key, static_cast<UInt64>(tables[t][i].powerTwiceDb[0]), 8);
                break;
            }
        }
        if (calibration.ctlCount) {
            setProperty("Ath9kCalibrationCtlFirstIndex", static_cast<UInt64>(calibration.ctl[0].index), 8);
            setProperty("Ath9kCalibrationCtlFirstEdgeBin", static_cast<UInt64>(calibration.ctl[0].edges[0][0].channelBin), 8);
            setProperty("Ath9kCalibrationCtlFirstEdgeRaw", static_cast<UInt64>(calibration.ctl[0].edges[0][0].control), 8);
        }
        for (size_t i = 0; i < AR9287Calibration::kSpurs; ++i) {
            const uint16_t spur = calibration.spurs[i].channel;
            if (spur == 0 || spur == 0x8000U || spur == 0xffffU)
                continue;
            setProperty("Ath9kCalibrationSpurFirstRaw", static_cast<UInt64>(spur), 16);
            break;
        }
        IOLog("Ath9kMac: AR9287 read-only calibration parsed: mode=%s piers=%u CCK=%u OFDM=%u HT20=%u HT40=%u CTLs=%u spurs=%u\n",
              calibration.openLoop ? "open" : "closed",
              static_cast<unsigned>(calibration.pierCount),
              static_cast<unsigned>(calibration.cckCount),
              static_cast<unsigned>(calibration.ofdmCount),
              static_cast<unsigned>(calibration.ht20Count),
              static_cast<unsigned>(calibration.ht40Count),
              static_cast<unsigned>(calibration.ctlCount),
              static_cast<unsigned>(calibration.spurCount));
    } else {
        IOLog("Ath9kMac: AR9287 calibration decode not available (%s)\n",
              AR9287Calibration::decodeStatusName(calibrationStatus));
    }

    IOLog("Ath9kMac: validated AR9287 EEPROM header (%u bytes, EEP v%u.%u, chain masks RX=%02x TX=%02x)\n",
          board.lengthBytes, board.versionMajor, board.versionMinor,
          board.rxMask, board.txMask);
}

