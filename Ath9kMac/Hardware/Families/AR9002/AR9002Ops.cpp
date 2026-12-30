#include "../../FamilyOps.hpp"

namespace Ath9k {
namespace {

// AR9280/AR9285/AR9287 share the AR9002 core; chip-specific EEPROM,
// calibration and RF tables will live in separate modules.
BringupResult initialize(HardwareContext &c) {
    if(!c.runtimeOwner||!c.initializeRuntime)return BringupResult::NotImplemented;
    if(!ar9287Station(c.profile)||c.profile->vendorID!=kAtherosVendorID||
       (c.profile->deviceID!=0x002d&&c.profile->deviceID!=0x002e))return BringupResult::InvalidHardware;
    return c.initializeRuntime(c.runtimeOwner);
}
void shutdown(HardwareContext &c) {
    if(c.runtimeOwner&&c.shutdownRuntime)c.shutdownRuntime(c.runtimeOwner);
}

const FamilyOps kOps = { Family::AR9002, "AR9002", initialize, shutdown };

} // namespace

const FamilyOps &ar9002Ops() { return kOps; }

} // namespace Ath9k
