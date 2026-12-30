#define ATH9K_HOST_TEST_INI_TRANSACTIONS 1
#include "../Ath9kMac/Hardware/Families/AR9002/AR9287INIBulkPlan.hpp"

#include <assert.h>
#include <map>
#include <vector>

namespace P = Ath9k::AR9287INIBulkPlan;
namespace S = Ath9k::AR9287INIBulkPlan::HostSimulation;

struct Fake {
    std::map<uint32_t, uint32_t> registers;
    std::map<uint32_t, uint32_t> originals;
    std::vector<P::Row> attempted;
    size_t writeCalls = 0;
    size_t readCalls = 0;
    size_t failReadAt = 0;
    size_t failWriteAt = 0;
    size_t ignoreWriteAt = 0;
    bool preventRollback = false;
    bool faultTriggered = false;

    Fake()
    {
        for (size_t i = 0; i < P::kTotalCount; ++i) {
            const P::Row row = P::at(i);
            registers.emplace(row.offset, 0x12340000U ^ row.offset);
        }
        originals = registers;
    }
};

static bool read32(void *owner, uint32_t offset, uint32_t *out)
{
    auto &f = *static_cast<Fake *>(owner);
    ++f.readCalls;
    if (f.failReadAt == f.readCalls) return false;
    const auto it = f.registers.find(offset);
    if (!out || it == f.registers.end()) return false;
    *out = it->second;
    return true;
}

static bool write32(void *owner, uint32_t offset, uint32_t value)
{
    auto &f = *static_cast<Fake *>(owner);
    if (f.registers.find(offset) == f.registers.end()) return false;
    if (f.faultTriggered && f.preventRollback) return false;
    ++f.writeCalls;
    f.attempted.push_back({offset, value, P::Segment::Common});
    if (f.failWriteAt == f.writeCalls) {
        // A callback may report failure after touching the register.
        f.registers[offset] = value;
        f.faultTriggered = true;
        return false;
    }
    if (f.ignoreWriteAt != f.writeCalls)
        f.registers[offset] = value;
    return true;
}

static S::Bus bus(Fake &f) { return {&f, read32, write32}; }
static Ath9k::SiliconRevision ar9287()
{
    return Ath9k::decodeSREV(1577727);
}

int main()
{
    static_assert(P::kProcessINIEntryCount == 711, "Mode/RX/TX/common counts");
    static_assert(P::kTotalCount == 714, "Normal CCK separated after process_ini tables");
    static_assert(P::validAllOffsets(), "No invalid register addresses");
    static_assert(P::at(0).segment == P::Segment::Mode, "First Linux mode row");
    static_assert(P::at(P::kModeCount).segment == P::Segment::RXGain, "RX follows mode");
    static_assert(P::at(P::kModeCount + P::kRXGainCount).segment ==
                  P::Segment::TXGain, "TX follows RX");
    static_assert(P::at(P::kModeCount + P::kRXGainCount + P::kTXGainCount).segment ==
                  P::Segment::Common, "Common follows TX");
    static_assert(P::at(P::kProcessINIEntryCount).segment ==
                  P::Segment::CCKNormal, "CCK profile is separately identified");

    P::Report plan;
    assert(P::prepare(ar9287(), 3, 3, 65536, true, plan) ==
           P::Result::PreparedSimulationOnly);
    assert(plan.rowCount == 714 && plan.processINIRows == 711 &&
           plan.cckProfileRows == 3 && !plan.hardwareWritesAllowed);
    assert(plan.analogRows != 0 && plan.sensitiveRows != 0);
    assert(plan.analogRows == 46 && plan.macOrControlRows == 217 &&
           plan.phyOrGainRows == 451 && plan.sensitiveRows == 263);
    assert(plan.incrementalModeCandidates == 3);
    assert(plan.analogRows + plan.macOrControlRows + plan.phyOrGainRows ==
           P::kTotalCount);
    for (size_t i = 0; i < P::kTotalCount; ++i) {
        const P::Row row = P::at(i);
        assert(P::isIncrementalModeCandidate(row) ==
               (row.segment == P::Segment::Mode &&
                (row.offset == 0x9840 || row.offset == 0x9844 ||
                 row.offset == 0x9850)));
    }
    assert(plan.fingerprint != 0 && plan.firstOffset == P::at(0).offset &&
           plan.lastOffset == P::at(P::kTotalCount - 1).offset);

    // Repeated register addresses matter: rollback is journaled per WRITE,
    // not by a single snapshot per unique address.
    std::map<uint32_t, size_t> appearances;
    for (size_t i = 0; i < P::kTotalCount; ++i)
        ++appearances[P::at(i).offset];
    // Today's tables happen to have unique addresses, but the journal must
    // still be safe if future stages revisit an address.
    for (const auto &entry : appearances)
        assert(entry.second == 1);

    S::JournalEntry journal[P::kTotalCount] = {};
    S::TransactionReport report;
    Fake ok;
    assert(S::exercise(bus(ok), plan, journal, P::kTotalCount, report) ==
           S::TransactionResult::CompleteRolledBack);
    assert(report.written == P::kTotalCount &&
           report.verified == P::kTotalCount &&
           report.restored == P::kTotalCount && report.rollbackVerified);
    assert(ok.registers == ok.originals);
    for (size_t i = 0; i < P::kTotalCount; ++i) {
        assert(ok.attempted[i].offset == P::at(i).offset);
        assert(ok.attempted[i].value == P::at(i).value);
    }

    Fake repeated;
    const uint32_t duplicateOffset = P::at(0).offset;
    const uint32_t original = repeated.registers[duplicateOffset];
    repeated.registers[duplicateOffset] = 0x22;
    S::JournalEntry twoWrites[] = {{duplicateOffset, original},
                                   {duplicateOffset, 0x11}};
    report = {};
    report.journalCount = 2;
    assert(S::rollback(bus(repeated), twoWrites, report));
    assert(report.restored == 2 && repeated.registers == repeated.originals);

    for (const size_t failAt : {size_t(1), size_t(44), size_t(302),
                                size_t(560), P::kTotalCount}) {
        Fake f;
        f.failWriteAt = failAt;
        assert(S::exercise(bus(f), plan, journal, P::kTotalCount, report) ==
               S::TransactionResult::WriteFailure);
        assert(report.journalCount == failAt && report.rollbackVerified &&
               report.restored == failAt);
        assert(f.registers == f.originals);
    }

    Fake ignored;
    ignored.ignoreWriteAt = 348;
    assert(S::exercise(bus(ignored), plan, journal, P::kTotalCount, report) ==
           S::TransactionResult::ReadbackMismatch);
    assert(report.rollbackVerified && ignored.registers == ignored.originals);

    for (const size_t readFailAt : {size_t(11), size_t(12)}) {
        Fake readFailure;
        readFailure.failReadAt = readFailAt;
        assert(S::exercise(bus(readFailure), plan, journal, P::kTotalCount, report) ==
               S::TransactionResult::ReadFailure);
        assert(report.cause == S::TransactionResult::ReadFailure &&
               report.rollbackAttempted && report.rollbackVerified &&
               readFailure.registers == readFailure.originals);
    }

    Fake cannotRollback;
    cannotRollback.failWriteAt = 40;
    cannotRollback.preventRollback = true;
    assert(S::exercise(bus(cannotRollback), plan, journal, P::kTotalCount, report) ==
           S::TransactionResult::RollbackFailure);
    assert(report.cause == S::TransactionResult::WriteFailure &&
           report.rollbackAttempted && !report.rollbackVerified);

    Fake shortBuf;
    assert(S::exercise(bus(shortBuf), plan, journal, 4, report) ==
           S::TransactionResult::ShortJournal && shortBuf.writeCalls == 0);
    S::Bus invalidBus = bus(shortBuf);
    invalidBus.write32 = nullptr;
    assert(S::exercise(invalidBus, plan, journal, P::kTotalCount, report) ==
           S::TransactionResult::InvalidBus && shortBuf.writeCalls == 0);

    P::Report rejected;
    assert(P::prepare(ar9287(), 3, 3, 65536, false, rejected) ==
           P::Result::PrerequisitesMissing);
    assert(P::prepare(ar9287(), 0, 3, 65536, true, rejected) ==
           P::Result::InvalidChains);
    assert(P::prepare(ar9287(), 3, 3, 2048, true, rejected) ==
           P::Result::InvalidBAR);
    assert(S::exercise(bus(shortBuf), rejected, journal, P::kTotalCount, report) ==
           S::TransactionResult::PlanNotPrepared && shortBuf.writeCalls == 0);
}
