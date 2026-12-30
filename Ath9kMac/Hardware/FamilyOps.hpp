#pragma once

#include "../Core/ChipCatalog.hpp"

namespace Ath9k {

struct RegisterAccess {
    void *owner;
    bool (*read32)(void *owner, uint32_t offset, uint32_t *value);
    bool (*write32)(void *owner, uint32_t offset, uint32_t value);
};

enum class BringupResult : uint8_t {
    NotImplemented, InvalidHardware, Ready, Prepared, AwaitingCalibration
};
struct HardwareContext {
    const ChipProfile *profile;
    uint8_t pciRevision;
    RegisterAccess registers;
    void *runtimeOwner = nullptr;
    BringupResult (*initializeRuntime)(void *) = nullptr;
    void (*shutdownRuntime)(void *) = nullptr;
};

struct FamilyOps {
    Family family;
    const char *name;
    BringupResult (*initialize)(HardwareContext &context);
    void (*shutdown)(HardwareContext &context);
};

const FamilyOps &familyOps(Family family);

// The OS owner supplies the serialized runtime transaction; family dispatch
// validates the supported profile before entering it. Other profiles stay closed.
const FamilyOps &ar5008Ops();
const FamilyOps &ar9002Ops();
const FamilyOps &ar9003Ops();
const FamilyOps &ar9004Ops();

} // namespace Ath9k
