#include "../Ath9kMac/Hardware/80211/BeaconParser.hpp"
#include <assert.h>
#include <stdint.h>
#include <vector>

namespace B = Ath9k::BeaconParser;

int main()
{
    std::vector<uint8_t> beacon(B::kFixedBeaconLength, 0);
    beacon[0] = 0x80;
    const uint8_t bssid[6] = {0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0xee};
    for (size_t i = 0; i < 6; ++i) beacon[16 + i] = bssid[i];
    beacon.insert(beacon.end(), {0, 5, 'T', 'e', 's', 't', '1', 3, 1, 1});
    B::Beacon parsed;
    assert(B::parse(beacon.data(), beacon.size(), parsed) == B::Result::Complete);
    assert(parsed.ssidLength == 5 && !parsed.hiddenSSID);
    assert(parsed.printableSSID[0] == 'T' && parsed.printableSSID[4] == '1');
    assert(parsed.channelPresent && parsed.channel == 1);
    for (size_t i = 0; i < 6; ++i) assert(parsed.bssid[i] == bssid[i]);

    beacon[0] = 0x08; // Data frame, not a beacon
    assert(B::parse(beacon.data(), beacon.size(), parsed) == B::Result::NotBeacon);
    beacon[0] = 0x80;
    beacon[1] = 0x40; // Protected flag
    assert(B::parse(beacon.data(), beacon.size(), parsed) == B::Result::NotBeacon);
    beacon[1] = 0;

    std::vector<uint8_t> hidden(beacon.begin(), beacon.begin() + B::kFixedBeaconLength);
    hidden.insert(hidden.end(), {0, 0});
    assert(B::parse(hidden.data(), hidden.size(), parsed) == B::Result::Complete);
    assert(parsed.hiddenSSID && parsed.ssidLength == 0);

    std::vector<uint8_t> malformed = hidden;
    malformed.back() = 10;
    assert(B::parse(malformed.data(), malformed.size(), parsed) == B::Result::MalformedIE);

    std::vector<uint8_t> longSSID(beacon.begin(), beacon.begin() + B::kFixedBeaconLength);
    longSSID.insert(longSSID.end(), {0, 33});
    longSSID.insert(longSSID.end(), 33, 'x');
    assert(B::parse(longSSID.data(), longSSID.size(), parsed) == B::Result::OversizedSSID);

    std::vector<uint8_t> missing(beacon.begin(), beacon.begin() + B::kFixedBeaconLength);
    missing.insert(missing.end(), {3, 1, 1});
    assert(B::parse(missing.data(), missing.size(), parsed) == B::Result::MissingSSID);

    std::vector<uint8_t> unsafeSSID(beacon.begin(), beacon.begin() + B::kFixedBeaconLength);
    unsafeSSID.insert(unsafeSSID.end(), {0, 3, 'A', '\n', 'B'});
    assert(B::parse(unsafeSSID.data(), unsafeSSID.size(), parsed) == B::Result::Complete);
    assert(parsed.printableSSID[1] == '?');

    assert(B::parse(nullptr, beacon.size(), parsed) == B::Result::InvalidInput);
    assert(B::parse(beacon.data(), B::kFixedBeaconLength - 1, parsed) == B::Result::InvalidLength);
    assert(B::parse(beacon.data(), B::kMaximumFrameLength + 1, parsed) == B::Result::InvalidLength);
}
