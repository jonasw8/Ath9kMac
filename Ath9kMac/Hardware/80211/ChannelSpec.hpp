#pragma once
#include <stdint.h>
#include "../../../Shared/Ath9kChannels.h"
namespace Ath9k {
struct ChannelSpec {
    uint8_t primary=1;int8_t secondary=0;
    constexpr bool valid()const{return Ath9kChannelWidthValid(primary,secondary);}
    constexpr bool valid2GHz()const{return primary<=Ath9kChannels2GHz&&valid();}
    constexpr bool wide()const{return secondary!=0;}
    constexpr uint16_t controlMHz()const{return Ath9kChannelFrequency(primary);}
    constexpr uint16_t centerMHz()const{return uint16_t(int(controlMHz())+10*secondary);}
    constexpr uint16_t extensionMHz()const{return uint16_t(int(controlMHz())+20*secondary);}
    constexpr uint8_t extensionChannel()const{return uint8_t(int(primary)+4*secondary);}
    constexpr uint16_t mask()const{return valid2GHz()?uint16_t((1U<<(primary-1))|(secondary?(1U<<(extensionChannel()-1)):0)):0;}
};
}
