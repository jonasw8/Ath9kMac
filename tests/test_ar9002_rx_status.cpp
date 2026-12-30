#include "../Ath9kMac/Hardware/RX/AR9002RXStatus.hpp"
#include "../Ath9kMac/Hardware/80211/HT20.hpp"
#include <assert.h>
#include <string.h>
namespace R = Ath9k::AR9002RXStatus;
namespace L = Ath9k::AR9002LegacyRX;
int main() {
    L::DMADescriptor d = {};
    R::FrameStatus st;
    assert(R::decode(nullptr,true,128,st) == R::Result::InvalidMemory);
    assert(R::decode(&d,false,128,st) == R::Result::Unsynchronised);
    assert(R::decode(&d,true,128,st) == R::Result::InProgress);
    d.hw[8] = R::kDone | R::kFrameOK;
    d.hw[1] = 48;
    d.hw[0] = (0x0bU << 24) | 0x1234U;
    d.hw[4] = 42U << 24;
    d.hw[2] = 6789U;
    assert(R::decode(&d,true,128,st) == R::Result::Ready);
    assert(st.done && st.fcsOK && st.length == 48);
    assert(st.rate == 0x0b && st.rssi == 42 && st.timestamp == 6789);
    assert(st.rssiValid);
    assert(st.rssiCtl[0] == 0x34 && st.rssiCtl[1] == 0x12);
    assert(Ath9k::HT20::frameRateKbps(st.rate,st.shortGI,st.wide)==6000);
    const uint32_t rates[4]={130000,144444,270000,300000};
    for(unsigned flags=0;flags<4;++flags){
        d.hw[0]=0x8fU<<24;d.hw[3]=flags;
        assert(R::decode(&d,true,128,st)==R::Result::Ready);
        assert(Ath9k::HT20::frameRateKbps(st.rate,st.shortGI,st.wide)==rates[flags]);
    }
    d.hw[0]=0x0bU<<24;d.hw[3]=0;
    d.hw[8] = R::kDone | R::kFrameOK | R::kCRCError;
    assert(R::decode(&d,true,128,st) == R::Result::FCSOrPHYError);
    d.hw[8] = R::kDone | R::kFrameOK | R::kKeyMiss;
    assert(R::decode(&d,true,128,st) == R::Result::Ready && st.keyMiss);
    d.hw[8] = R::kDone | R::kFrameOK | R::kPostDelimCRCError;
    assert(R::decode(&d,true,128,st) == R::Result::Ready);
    assert(!st.rssiValid && st.rssi == -128);
    d.hw[8] = R::kDone | R::kFrameOK;
    d.hw[0] = 0x90U << 24;
    assert(R::decode(&d,true,128,st) == R::Result::CorruptDescriptor);
    d.hw[0] = 0x0bU << 24;
    d.hw[1] = 0x1000U | 48U;
    assert(R::decode(&d,true,128,st) == R::Result::TruncatedOrChained);
    d.hw[1] = 4095;
    assert(R::decode(&d,true,128,st) == R::Result::TruncatedOrChained);

    // Valid 802.11 beacon (36 byte header/body, SSID IE + DS IE, FCS).
    uint8_t beacon[64] = {};
    beacon[0] = 0x80;
    const uint8_t bssid[6] = {2, 4, 6, 8, 10, 12};
    memcpy(beacon + 16, bssid, sizeof(bssid));
    size_t n = 36;
    beacon[n++] = 0; beacon[n++] = 4;
    beacon[n++] = 'T'; beacon[n++] = 'E'; beacon[n++] = 'S'; beacon[n++] = 'T';
    beacon[n++] = 3; beacon[n++] = 1; beacon[n++] = 1;
    n += 4; // FCS bytes, not passed to beacon parser
    d.hw[1] = static_cast<uint32_t>(n);
    d.hw[8] = R::kDone | R::kFrameOK;
    R::BeaconStatus out;
    assert(R::parseBeacon(&d,beacon,sizeof(beacon),true,out) == R::BeaconResult::Complete);
    assert(strcmp(out.beacon.printableSSID,"TEST") == 0);
    assert(out.beacon.channelPresent && out.beacon.channel == 1);
    assert(memcmp(out.beacon.bssid, bssid, sizeof(bssid)) == 0);
    assert(out.rx.rssi == 42);
    assert(R::parseBeacon(&d,beacon,sizeof(beacon),false,out) == R::BeaconResult::DescriptorInvalid);
    d.hw[8] = R::kDone;
    assert(R::parseBeacon(&d,beacon,sizeof(beacon),true,out) == R::BeaconResult::DescriptorInvalid);
    return 0;
}
