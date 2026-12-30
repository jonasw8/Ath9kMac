#include "../../FamilyOps.hpp"

namespace Ath9k {
namespace {

// AR9004 is a product generation, but Linux ath9k uses the AR9003 MAC/PHY
// backend for these chips. Keep a distinct dispatch identity and implement
// model-specific differences in chip modules instead of copying that backend.
BringupResult initialize(HardwareContext &context)
{
    return ar9003Ops().initialize(context);
}

void shutdown(HardwareContext &context)
{
    ar9003Ops().shutdown(context);
}

const FamilyOps kOps = { Family::AR9004, "AR9004", initialize, shutdown };

} // namespace

const FamilyOps &ar9004Ops() { return kOps; }

} // namespace Ath9k
