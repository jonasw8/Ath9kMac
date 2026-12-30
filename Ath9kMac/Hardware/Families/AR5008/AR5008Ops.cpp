#include "../../FamilyOps.hpp"

namespace Ath9k {
namespace {

BringupResult initialize(HardwareContext &) { return BringupResult::NotImplemented; }
void shutdown(HardwareContext &) {}

const FamilyOps kOps = { Family::AR5008, "AR5008/AR9001", initialize, shutdown };

} // namespace

const FamilyOps &ar5008Ops() { return kOps; }

} // namespace Ath9k
