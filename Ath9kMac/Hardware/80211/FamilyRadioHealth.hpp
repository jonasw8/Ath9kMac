#pragma once
#include <stdint.h>

namespace Ath9k {
// The shared HAL can be polled or interrupt driven. Count completed RX
// descriptors on both paths. A silent AP alone is not evidence of a stuck MAC.
struct FamilyRadioHealth {
    uint64_t sampled=0,window=0,received=0,delivered=0;
    unsigned silentWindows=0;
    bool armed=false;

    void reset(){armed=false;silentWindows=0;}
    bool due(uint64_t now,uint64_t rx,uint64_t acknowledged){
        if(!armed||now<sampled||now-window>8000){
            armed=true;sampled=window=now;received=rx;delivered=acknowledged;
            silentWindows=0;return false;
        }
        if(now-sampled<1000)return false;
        sampled=now;
        return true;
    }
    bool inactive(uint64_t now,uint64_t rx,uint64_t acknowledged){
        if(now-window<4000)return false;
        const bool stopped=rx==received;
        if(stopped)++silentWindows;
        else silentWindows=0;
        // An ACK confirms that the peer was still reachable. With no TX,
        // require two empty windows before a disruptive restart.
        const bool stalled=stopped&&(acknowledged>delivered||silentWindows>=2);
        window=now;received=rx;delivered=acknowledged;
        return stalled;
    }
};
}
