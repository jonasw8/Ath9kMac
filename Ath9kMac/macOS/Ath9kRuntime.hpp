#pragma once
#include "Ath9kAdvancedState.hpp"
// Shared adapter declarations; all MMIO/DMA ownership stays with Ath9kPCIDevice.
#include "Ath9kPCIDevice.hpp"
#include "Ath9kControlState.hpp"
#include "Ath9kPassiveRXResources.hpp"
#include "Ath9kKernelMMIO.hpp"
#include "Ath9kSecuritySession.hpp"
#include "Ath9kBackgroundState.hpp"
#include "../Hardware/TX/AMPDU.hpp"
#include "../Hardware/Families/AR9002/AR9002WarmReset.hpp"
#include "../Hardware/Families/AR9002/AR9002PLL.hpp"
#include <IOKit/IOMapper.h>
#include <IOKit/IONotifier.h>
#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/libkern.h>
#include <kern/task.h>

namespace E=Ath9k::AR9002RXEngine;
namespace C=Ath9k::AR9002PHYCalibrator;
namespace I=Ath9k::AR9287IntegratedINI;
namespace S=Ath9k::AR9002RXStatus;
namespace N=Ath9k::AR9002NoiseFloor;
namespace T=Ath9k::AR9002TX;
namespace W=Ath9k::Station;
namespace LRC=Ath9k::LegacyRateControl;
using R=Ath9kPassiveRXResources;

namespace Ath9kRuntime {
// The 2 GHz mode must exist, and both HT disable bits are negative logic.
inline uint32_t ht9287Capabilities(uint8_t opFlags){
    if(!(opFlags&2U)||(opFlags&0x20U))return 0;
    uint32_t caps=Ath9kCapHT20|Ath9kCapTXAMSDU;
    if(!(opFlags&8U))caps|=Ath9kCapHT40;
    return caps;
}
inline bool allowed9287HT(uint8_t opFlags,bool ht,bool wide){
    const auto caps=ht9287Capabilities(opFlags);
    return (!ht||(caps&Ath9kCapHT20))&&(!wide||(ht&&(caps&Ath9kCapHT40)));
}
inline uint64_t workClockUs(){UInt64 absolute=0,nanos=0;clock_get_uptime(&absolute);absolutetime_to_nanoseconds(absolute,&nanos);return nanos/1000U;}
struct WorkDuration {
    uint64_t start=workClockUs();uint64_t &maximum;uint64_t *total=nullptr,*calls=nullptr;
    ~WorkDuration(){const auto end=workClockUs();if(end<start)return;const auto elapsed=end-start;
        if(elapsed>maximum)maximum=elapsed;
        if(total)*total+=elapsed;
        if(calls)++*calls;
    }
};
}


using Ath9kRuntime::workClockUs;
using Ath9kRuntime::WorkDuration;
