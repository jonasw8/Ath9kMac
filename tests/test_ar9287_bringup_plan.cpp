#include "../Ath9kMac/Hardware/Families/AR9002/AR9287BringupPlan.hpp"

#include <assert.h>

namespace P = Ath9k::AR9287BringupPlan;

struct Visits {
    size_t count = 0;
    size_t stopAt = 0;
};

static bool visit(void *owner, const Ath9k::AR9287INIBulkPlan::Row &row,
                  size_t index)
{
    Visits &v = *static_cast<Visits *>(owner);
    assert(index == v.count);
    const auto expected = Ath9k::AR9287INIBulkPlan::at(index);
    assert(row.offset == expected.offset && row.value == expected.value &&
           row.segment == expected.segment);
    ++v.count;
    return v.stopAt == 0 || v.count != v.stopAt;
}

int main()
{
    static_assert(P::kStepCount == 20, "All bringup stages must be visible");
    static_assert(P::sumINIRows() == 714, "Complete 2G/HT20 INI traversal");
    const auto silicon = Ath9k::decodeSREV(1577727);
    Ath9k::AR9287ChannelPlan::Report channel;
    Ath9k::AR9287INIBulkPlan::Report bulk;
    assert(Ath9k::AR9287ChannelPlan::prepare(
               silicon, 3, 3, 1, 65536, true, channel) ==
           Ath9k::AR9287ChannelPlan::Result::PreparedReadOnly);
    assert(Ath9k::AR9287INIBulkPlan::prepare(
               silicon, 3, 3, 65536, true, bulk) ==
           Ath9k::AR9287INIBulkPlan::Result::PreparedSimulationOnly);

    Visits visits;
    P::Report result;
    P::Visitor inspector = {&visits, visit};
    assert(P::preview(channel, bulk, 65536, true, false, false,
                      inspector, result) == P::Result::PlannedNoWrites);
    assert(visits.count == 714 && result.stageCount == 20 &&
           result.preflightStages == 4 && result.pendingPreflightStages == 2 &&
           result.plannedStages == 6 && result.missingStages == 8);
    assert(result.walked == 714 && result.processINIRows == 711 &&
           result.cckRows == 3 && result.sensitiveRows == 263 &&
           result.analogRows == 46 && result.fingerprint == bulk.fingerprint);
    assert(!result.writesEnabled && !result.phyActivated &&
           !result.regulatoryTxAllowed);

    visits = {};
    assert(P::preview(channel, bulk, 65536, true, true, true,
                      inspector, result) == P::Result::PlannedNoWrites);
    assert(result.preflightStages == 6 && result.pendingPreflightStages == 0);

    visits = {};
    visits.stopAt = 40;
    assert(P::preview(channel, bulk, 65536, true, true, true,
                      inspector, result) == P::Result::VisitorFailed);
    assert(visits.count == 40 && result.walked == 39);

    visits = {};
    assert(P::preview(channel, bulk, 65536, false, true, true,
                      inspector, result) == P::Result::MissingPrerequisites);
    assert(visits.count == 0);
    assert(P::preview(channel, bulk, 1000, true, true, true,
                      inspector, result) == P::Result::BadBAR);
    assert(visits.count == 0);
    channel.result = Ath9k::AR9287ChannelPlan::Result::Unreadable;
    assert(P::preview(channel, bulk, 65536, true, true, true,
                      inspector, result) == P::Result::InvalidChannelPlan);
    channel.result = Ath9k::AR9287ChannelPlan::Result::PreparedReadOnly;
    bulk.hardwareWritesAllowed = true;
    assert(P::preview(channel, bulk, 65536, true, true, true,
                      inspector, result) == P::Result::InvalidBulkPlan);
}
