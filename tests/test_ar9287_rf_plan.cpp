#include "../Ath9kMac/Hardware/Families/AR9002/AR9287RFPlan.hpp"

#include <assert.h>

namespace P = Ath9k::AR9287RFPlan;

int main()
{
    const auto silicon = Ath9k::decodeSREV(1577727);
    Ath9k::AR9287ChannelPlan::Report channel;
    assert(Ath9k::AR9287ChannelPlan::prepare(
               silicon, 3, 3, 1, 65536, true, channel) ==
           Ath9k::AR9287ChannelPlan::Result::PreparedReadOnly);

    Ath9k::AR9287Calibration::Decoded board;
    board.openLoop = true;
    board.pierBins[0] = 112;
    board.pierBins[1] = 137;
    board.pierBins[2] = 172;
    board.cckCount = 2;
    board.ofdmCount = board.ht20Count = 3;
    board.ctlCount = 12;
    P::Report result;
    assert(P::prepare(board, channel, 3, 3, result) == P::Result::PreparedNoRF);
    assert(result.frequencyBin == 112 && result.validPierCount == 3 &&
           result.nearestPierIndex == 0 && result.nearestPierBin == 112 &&
           !result.interpolationRequired && result.openLoop &&
           result.cckTargets == 2 && result.ofdmTargets == 3 &&
           result.ht20Targets == 3 && result.ctlCount == 12);
    assert(!result.regulatoryPolicyReady && !result.rfProgrammed &&
           !result.powerProgrammed);

    assert(Ath9k::AR9287ChannelPlan::prepare(
               silicon, 3, 3, 6, 65536, true, channel) ==
           Ath9k::AR9287ChannelPlan::Result::PreparedReadOnly);
    assert(P::prepare(board, channel, 3, 3, result) == P::Result::PreparedNoRF);
    assert(result.frequencyBin == 137 && result.nearestPierIndex == 1 &&
           !result.interpolationRequired);

    assert(Ath9k::AR9287ChannelPlan::prepare(
               silicon, 3, 3, 2, 65536, true, channel) ==
           Ath9k::AR9287ChannelPlan::Result::PreparedReadOnly);
    assert(P::prepare(board, channel, 3, 3, result) == P::Result::PreparedNoRF);
    assert(result.interpolationRequired);

    assert(P::prepare(board, channel, 0, 3, result) == P::Result::MissingChains);
    board.pierBins[0] = board.pierBins[1] = board.pierBins[2] = 0xff;
    assert(P::prepare(board, channel, 3, 3, result) == P::Result::MissingPier);
    board.pierBins[0] = 112;
    board.ht20Count = 0;
    assert(P::prepare(board, channel, 3, 3, result) == P::Result::MissingTarget);
    board.ht20Count = 3;
    board.ctlCount = 0;
    assert(P::prepare(board, channel, 3, 3, result) == P::Result::MissingCTL);
    channel.result = Ath9k::AR9287ChannelPlan::Result::PrerequisitesMissing;
    assert(P::prepare(board, channel, 3, 3, result) == P::Result::MissingChannel);
}
