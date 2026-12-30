#pragma once
#include "../Ath9kMac/Hardware/EEPROM/AR9287Calibration.hpp"
// Synthetic board data for portable tests. Never shipped as a board override.
inline Ath9k::AR9287Calibration::Decoded calibratedBoard() {
    Ath9k::AR9287Calibration::Decoded b;
    b.openLoop=true; b.eepromMinor=3; b.txMask=b.rxMask=3; b.opCapFlags=2;
    b.xpdGain=3; b.powerTableOffsetDb=-5; b.temperatureSlope=8;
    b.pierCount=3; b.pierBins[0]=112; b.pierBins[1]=137; b.pierBins[2]=172;
    for (unsigned c=0;c<2;++c) for (unsigned i=0;i<3;++i) {
        b.calibration[c][i].raw[0]=uint8_t(18+c+i);
        b.calibration[c][i].raw[10]=64;
    }
    b.cckCount=b.ofdmCount=b.ht20Count=3;
    for (unsigned i=0;i<3;++i) {
        b.cck[i].channelBin=b.ofdm[i].channelBin=b.ht20[i].channelBin=b.pierBins[i];
        for (unsigned r=0;r<8;++r) {
            if (r<4) {b.cck[i].powerTwiceDb[r]=uint8_t(30+i); b.ofdm[i].powerTwiceDb[r]=uint8_t(28+i);}
            b.ht20[i].powerTwiceDb[r]=uint8_t(26+i);
        }
    }
    b.ctlCount=3;
    const uint8_t modes[3]={1,2,5};
    for (unsigned i=0;i<3;++i) {
        b.ctl[i].index=0x10U|modes[i];
        for (unsigned c=0;c<2;++c) {
            b.ctl[i].edges[c][0]={112,0x60};
            b.ctl[i].edges[c][1]={172,0x60};
            b.ctl[i].edges[c][2].channelBin=0xff;
            b.ctl[i].edges[c][3].channelBin=0xff;
        }
    }
    for (auto &spur:b.spurs) spur.channel=0x8000;
    return b;
}

inline Ath9k::AR9287Calibration::Decoded closedLoopBoard() {
    auto b=calibratedBoard();
    b.openLoop=false;
    b.pdGainOverlap=3;
    for(unsigned chain=0;chain<2;++chain)for(unsigned pier=0;pier<3;++pier){
        auto &raw=b.calibration[chain][pier].raw;
        raw[0]=20;raw[1]=60;raw[4]=uint8_t(40+10*chain+pier*5);raw[5]=uint8_t(74+10*chain+pier*5);
    }
    return b;
}
