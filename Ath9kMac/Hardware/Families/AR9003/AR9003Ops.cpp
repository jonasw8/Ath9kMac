#include "../../FamilyOps.hpp"

namespace Ath9k {
namespace {

// AR9003 has distinct MAC/PHY and EDMA descriptor handling.
BringupResult initialize(HardwareContext &) { return BringupResult::NotImplemented; }
void shutdown(HardwareContext &) {}

const FamilyOps kOps = { Family::AR9003, "AR9003", initialize, shutdown };

} // namespace

const FamilyOps &ar9003Ops() { return kOps; }

} // namespace Ath9k
