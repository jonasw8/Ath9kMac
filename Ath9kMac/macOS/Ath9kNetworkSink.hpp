#pragma once
#include <stddef.h>
#include <stdint.h>
// Interface callbacks execute under the PCI owner's workloop; the frontend
// does not own PCI registers, mappings, IRQs or resets.
struct Ath9kNetworkSink {
    void *context=nullptr;
    void (*receive)(void *,const uint8_t *,size_t)=nullptr;
    void (*link)(void *,bool)=nullptr;
    void (*writable)(void *)=nullptr;
    // Optional acceptance result for frontends that allocate packet storage.
    // The legacy void callback remains usable by diagnostic consumers.
    bool (*accept)(void *,const uint8_t *,size_t)=nullptr;
    void (*flush)(void *)=nullptr;
    void (*publish)(void *)=nullptr;
};
