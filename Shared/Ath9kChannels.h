#pragma once
#include <stdint.h>

/* PCI station channel order. 5 GHz follows ath9k/common-init.c.
 * The control ABI's existing masks use the lower 13 bits only. */
#define ATH9K_CHANNELS_5GHZ 36,40,44,48,52,56,60,64,100,104,108,112,116,120,124,128,132,136,140,149,153,157,161,165
enum { Ath9kChannels2GHz = 13, Ath9kChannels5GHz = 24 };
#define ATH9K_CHANNEL_MASK_2GHZ UINT64_C(0x1fff)

#ifdef __cplusplus
#define ATH9K_CHANNEL_CONSTEXPR constexpr
#else
#define ATH9K_CHANNEL_CONSTEXPR inline
#endif

static ATH9K_CHANNEL_CONSTEXPR uint8_t Ath9kChannelAt(unsigned index)
{
    const uint8_t channels5GHz[] = { ATH9K_CHANNELS_5GHZ };
    if (index < Ath9kChannels2GHz)
        return (uint8_t)(index+1);
    index -= Ath9kChannels2GHz;
    return index < Ath9kChannels5GHz ? channels5GHz[index] : 0;
}

static ATH9K_CHANNEL_CONSTEXPR int Ath9kChannelIndex5GHz(unsigned channel)
{
    for (unsigned i=0; i<Ath9kChannels5GHz; ++i)
        if (Ath9kChannelAt(Ath9kChannels2GHz+i)==channel)
            return (int)i;
    return -1;
}

/* Radar channels stay outside the general TX/probe mask, including managed clients. */
static ATH9K_CHANNEL_CONSTEXPR int Ath9kChannelIsDFS(unsigned channel)
{
    return channel >= 52 && channel <= 140 && Ath9kChannelIndex5GHz(channel) >= 0;
}

static ATH9K_CHANNEL_CONSTEXPR uint64_t Ath9kChannelBit(unsigned channel)
{
    if (channel >= 1 && channel <= Ath9kChannels2GHz)
        return UINT64_C(1) << (channel-1);
    const int index = Ath9kChannelIndex5GHz(channel);
    return index < 0 ? 0 : UINT64_C(1) << (Ath9kChannels2GHz+index);
}

static ATH9K_CHANNEL_CONSTEXPR uint16_t Ath9kChannelFrequency(unsigned channel)
{
    if (channel >= 1 && channel <= Ath9kChannels2GHz)
        return (uint16_t)(2407+5*channel);
    return Ath9kChannelIndex5GHz(channel) < 0 ? 0 : (uint16_t)(5000+5*channel);
}

static ATH9K_CHANNEL_CONSTEXPR uint8_t Ath9kChannelFromFrequency(unsigned frequency)
{
    const unsigned base = frequency >= 5000 ? 5000 : 2407;
    if (frequency < base || (frequency-base)%5)
        return 0;
    const unsigned channel = (frequency-base)/5;
    return Ath9kChannelFrequency(channel)==frequency ? (uint8_t)channel : 0;
}

static ATH9K_CHANNEL_CONSTEXPR int Ath9kChannelWidthValid(unsigned primary, int secondary)
{
    if (secondary < -1 || secondary > 1 || !Ath9kChannelBit(primary))
        return 0;
    if (!secondary)
        return 1;
    const unsigned extension = (unsigned)((int)primary+4*secondary);
    if (!Ath9kChannelBit(extension))
        return 0;
    if (primary <= Ath9kChannels2GHz)
        return extension <= Ath9kChannels2GHz;
    if (extension <= Ath9kChannels2GHz)
        return 0;
    const unsigned lower = primary < extension ? primary : extension;
    const unsigned base = lower < 100 ? 36 : lower < 149 ? 100 : 149;
    return (lower-base)%8 == 0;
}

#undef ATH9K_CHANNEL_CONSTEXPR
