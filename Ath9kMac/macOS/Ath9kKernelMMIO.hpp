#pragma once

#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/pci/IOPCIDevice.h>
#include "../Hardware/Common/ReadOnlyMMIO.hpp"

// macOS-only BAR transport. Access policy, rollback and silicon sequencing
// remain in Ath9kHAL; the PCI owner must guard lifecycle and ownership.
namespace Ath9k {
class Ath9kKernelMMIO {
public:
    static bool read32(IOMemoryMap *map, uint32_t offset, uint32_t *value) {
        if (!map || !value || !ReadOnlyMMIO::valid32(map->getLength(), offset))
            return false;
        const auto base = map->getVirtualAddress();
        if (!base) return false;
        OSSynchronizeIO();
        *value = *reinterpret_cast<volatile const uint32_t *>(base + offset);
        OSSynchronizeIO();
        return true;
    }

    // Caller must first authorize offset/value, confirm PCI command and arm
    // the journal. This helper deliberately does NOT bypass those gates.
    static bool write32(IOMemoryMap *map, uint32_t offset, uint32_t value) {
        if (!map || !ReadOnlyMMIO::valid32(map->getLength(), offset))
            return false;
        const auto base = map->getVirtualAddress();
        if (!base) return false;
        OSSynchronizeIO();
        *reinterpret_cast<volatile uint32_t *>(base + offset) = value;
        OSSynchronizeIO();
        return true;
    }
};
} // namespace Ath9k
