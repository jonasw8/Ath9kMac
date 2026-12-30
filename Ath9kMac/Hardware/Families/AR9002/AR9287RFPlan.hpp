#pragma once

#include "AR9287ChannelPlan.hpp"
#include "../../EEPROM/AR9287Calibration.hpp"

// Board data audit before RF/AGC/noise-floor/power code is implemented.
// Checks calibration coverage for the selected channel but NEVER calculates
// permission to transmit or writes DAC, RF or calibration registers.
namespace Ath9k { namespace AR9287RFPlan {

enum class Result : uint8_t {
    PreparedNoRF, MissingChannel, MissingPier, MissingTarget,
    MissingCTL, MissingChains,
};

struct Report {
    Result result = Result::MissingChannel;
    uint8_t frequencyBin = 0;
    uint8_t nearestPierIndex = 0;
    uint8_t nearestPierBin = 0;
    uint8_t validPierCount = 0;
    uint8_t cckTargets = 0;
    uint8_t ofdmTargets = 0;
    uint8_t ht20Targets = 0;
    uint8_t ctlCount = 0;
    uint8_t spurCount = 0;
    uint8_t txChainMask = 0;
    uint8_t rxChainMask = 0;
    bool openLoop = false;
    bool interpolationRequired = false;
    bool regulatoryPolicyReady = false;
    bool rfProgrammed = false;
    bool powerProgrammed = false;
};

inline Result prepare(const AR9287Calibration::Decoded &board,
                      const AR9287ChannelPlan::Report &channel,
                      uint8_t txMask, uint8_t rxMask, Report &out)
{
    out = {};
    if (channel.result != AR9287ChannelPlan::Result::PreparedReadOnly ||
        channel.frequencyMHz < 2300 || channel.frequencyMHz > 2555)
        return out.result = Result::MissingChannel;
    if (!AR9287PHYPlan::hasValidChains(txMask, rxMask))
        return out.result = Result::MissingChains;
    out.frequencyBin = static_cast<uint8_t>(channel.frequencyMHz - 2300U);
    out.txChainMask = txMask;
    out.rxChainMask = rxMask;
    out.openLoop = board.openLoop;
    out.cckTargets = board.cckCount;
    out.ofdmTargets = board.ofdmCount;
    out.ht20Targets = board.ht20Count;
    out.ctlCount = board.ctlCount;
    out.spurCount = board.spurCount;

    unsigned nearestDistance = 256;
    for (size_t i = 0; i < AR9287Calibration::kPiers; ++i) {
        if (!AR9287Calibration::validBin(board.pierBins[i]))
            continue;
        ++out.validPierCount;
        const unsigned distance = board.pierBins[i] > out.frequencyBin
            ? board.pierBins[i] - out.frequencyBin
            : out.frequencyBin - board.pierBins[i];
        if (distance < nearestDistance) {
            nearestDistance = distance;
            out.nearestPierIndex = static_cast<uint8_t>(i);
            out.nearestPierBin = board.pierBins[i];
        }
    }
    if (!out.validPierCount)
        return out.result = Result::MissingPier;
    out.interpolationRequired = (out.nearestPierBin != out.frequencyBin);
    if (!board.cckCount || !board.ofdmCount || !board.ht20Count)
        return out.result = Result::MissingTarget;
    if (!board.ctlCount)
        return out.result = Result::MissingCTL;
    return out.result = Result::PreparedNoRF;
}

inline const char *resultName(Result result)
{
    switch (result) {
    case Result::PreparedNoRF: return "rf-eeprom-data-audited-no-programming";
    case Result::MissingChannel: return "channel-plan-missing";
    case Result::MissingPier: return "calibration-piers-missing";
    case Result::MissingTarget: return "power-targets-missing";
    case Result::MissingCTL: return "regulatory-ctl-records-missing";
    case Result::MissingChains: return "invalid-eeprom-chain-masks";
    }
    return "unknown-rf-plan-status";
}

} } // namespace Ath9k::AR9287RFPlan
