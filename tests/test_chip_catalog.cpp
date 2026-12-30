#include "../Ath9kMac/Core/ChipCatalog.hpp"
#include "../Ath9kMac/Hardware/FamilyOps.hpp"
#include "../Ath9kMac/Hardware/EEPROM/AR9300Records.hpp"
#include "../Ath9kMac/Hardware/Families/AR9003/AR9003EDMA.hpp"
#include "../Shared/Ath9kHTCapabilities.h"
#include <cassert>
#include <cstring>

namespace Record=Ath9k::AR9300Records;
namespace EDMA=Ath9k::AR9003EDMA;

static void testBoardIdentity()
{
    using namespace Ath9k;
    using AR9287EEPROM::ParseStatus;
    const uint16_t fourK[]={376,0,0xe004,0x0002,0x0060,0x001f,0x0302,0x0504,0x0706,0x0101};
    uint16_t words[376/2]={};
    std::memcpy(words,fourK,sizeof(fourK));
    words[1]=0xffff;
    for(unsigned i=0;i<sizeof(words)/sizeof(words[0]);++i)if(i!=1)words[1]^=words[i];
    AR9287EEPROM::BoardInfo board;
    assert(LegacyBoardIdentity::decode(words,188,false,EepromLayout::FourK,board)==ParseStatus::OK);
    assert(board.checksumValid&&board.rxMask==1&&board.mac[0]==2&&board.regulatoryDomain[0]==0x60);
    assert(LegacyBoardIdentity::decode(words,187,false,EepromLayout::FourK,board)==ParseStatus::InvalidLength);
    words[12]^=1;
    assert(LegacyBoardIdentity::decode(words,188,false,EepromLayout::FourK,board)==ParseStatus::ChecksumMismatch);

    uint8_t record[Record::kRecordBytes]={0,68,3,1};
    auto *data=record+4;
    data[0]=2;data[2]=2;data[7]=6;data[28]=0x61;data[32]=0x33;data[33]=3;
    uint16_t sum=0;
    for(unsigned i=0;i<Record::kImageBytes;++i)sum+=data[i];
    data[Record::kImageBytes]=uint8_t(sum);
    data[Record::kImageBytes+1]=uint8_t(sum>>8);
    Record::Header header;
    assert(!Record::header(record,sizeof(record)-1,Record::kImageBytes,header));
    assert(Record::header(record,sizeof(record),Record::kImageBytes,header)&&Record::checksum(record,header));
    data[36]^=1;assert(!Record::checksum(record,header));data[36]^=1;
    uint8_t image[Record::kImageBytes];
    bool haveImage=false;
    assert(Record::restore(data,header,image,haveImage)==Record::Restore::Applied&&haveImage);
    assert(Record::boardIdentity(image,sizeof(image),board)&&board.mac[5]==6&&board.txMask==3);
    const uint8_t delta[]={7,1,8,20,2,0x34,0x12};
    header={3,0,sizeof(delta),3,1};
    assert(Record::restore(delta,header,image,haveImage)==Record::Restore::Applied);
    assert(Record::boardIdentity(image,sizeof(image),board)&&board.mac[5]==8&&board.regulatoryDomain[0]==0x1234);
    --header.length;
    assert(Record::restore(delta,header,image,haveImage)==Record::Restore::Unsupported&&image[7]==8);
    ++header.length;header.reference=3;
    assert(Record::restore(delta,header,image,haveImage)==Record::Restore::MissingReference&&!haveImage);
}

static void testEDMA()
{
    using EDMA::Result;
    auto put=[](uint8_t *bytes,unsigned index,uint32_t value){
        for(unsigned i=0;i<4;++i)bytes[index*4+i]=uint8_t(value>>(8*i));
    };
    uint8_t rx[EDMA::kReceiveStatusBytes+128]={},tx[EDMA::kTransmitStatusBytes]={};
    EDMA::ReceiveStatus received;
    EDMA::TransmitStatus sent;
    assert(EDMA::receive(rx,sizeof(rx),received)==Result::Pending);
    put(rx,11,3);assert(EDMA::receive(rx,sizeof(rx),received)==Result::Invalid);
    put(rx,0,EDMA::kVendor);put(rx,1,0x87000000);put(rx,2,92);put(rx,3,0x12345);
    put(rx,4,3);put(rx,5,0x38000000);put(rx,11,0x20020703);
    assert(EDMA::receive(rx,sizeof(rx),received)==Result::Complete);
    assert(received.length==92&&received.rate==0x87&&received.rssi==56&&received.timestamp==0x12345);
    assert(received.firstAggregate&&received.aggregate&&received.shortGI&&received.wide&&received.keyIndex==3);
    assert(EDMA::receive(rx,EDMA::kReceiveStatusBytes+91,received)==Result::Invalid);
    put(rx,2,0x1000|92);assert(EDMA::receive(rx,sizeof(rx),received)==Result::Chained);
    put(rx,2,92);put(rx,11,5);assert(EDMA::receive(rx,sizeof(rx),received)==Result::FrameError);

    assert(EDMA::transmit(tx,sizeof(tx),sent)==Result::Pending);
    put(tx,0,EDMA::kVendor|EDMA::kTransmit|0x300);put(tx,1,0x10010000);put(tx,2,0x40000000);
    put(tx,3,0x201);put(tx,5,5);put(tx,6,16);put(tx,8,0x60400000|(7<<1)|1);
    assert(EDMA::transmit(tx,sizeof(tx),sent)==Result::Complete);
    assert(sent.acked&&sent.hasBlockAck&&sent.blockAck==0x1000000005ULL);
    assert(sent.queue==3&&sent.descriptor==0x1001&&sent.sequence==7&&sent.tid==6&&sent.finalSeries==2&&sent.longRetries==2);
    put(tx,8,0x00020001);assert(EDMA::transmit(tx,sizeof(tx),sent)==Result::FrameError&&sent.txopExceeded&&!sent.errors);
    put(tx,0,EDMA::kVendor|EDMA::kTransmit|EDMA::kControl);
    assert(EDMA::transmit(tx,sizeof(tx),sent)==Result::Invalid);
}

int main()
{
    using namespace Ath9k;

    const ChipProfile *ar9287 = findChip(0x168c, 0x002e);
    assert(ar9287 != nullptr);
    assert(std::strcmp(ar9287->name, "AR9287") == 0);
    assert(ar9287->family == Family::AR9002);
    assert(ar9287->eepromLayout == EepromLayout::AR9287);
    assert(ar9287->limits.band2GHz && !ar9287->limits.band5GHz);
    assert(ar9287->limits.maxSpatialStreams == 2);
    assert(ar9287->pcie&&ar9287->macVersion==0x180);
    const auto *pci=findChip(0x168c,0x002d);
    assert(pci&&!pci->pcie&&pci->macVersion==ar9287->macVersion);
    assert(findChip(0x168c,0x0023)->family==Family::AR5008);
    assert(findChip(0x168c,0x0027)->macVersion==0x40);

    constexpr uint16_t linuxPCIIds[]={0x0023,0x0024,0x0027,0x0029,0x002a,0x002b,0x002c,0x002d,0x002e,
        0x0030,0x0032,0x0033,0x0034,0x0036,0x0037};
    for(auto id:linuxPCIIds){
        const auto *chip=findChip(0x168c,id);
        assert(chip);
        // common-init.c limits streams separately from the RF mask in hw.c.
        const bool single=id==0x2b||id==0x2c||id==0x32||id==0x36||id==0x37;
        const bool triple=id==0x30||id==0x33;
        const unsigned streams=single?1U:triple?3U:2U;
        assert(chip->limits.maxSpatialStreams==streams);
        assert(chip->limits.ht40==(id!=0x2c));
        if(id!=0x2c){
            const unsigned mask=single?1U:(triple||id<=0x27)?7U:3U;
            const auto ht=Ath9kHTRadioProfile(mask,mask,0,id>=0x30,0,0,0);
            assert(ht.streams==streams&&ht.txStreams==streams);
        }
        const auto range=stationRevisionRange(*chip);
        assert(range.minimum<=range.maximum);
    }
    const auto *ar9565=findChip(0x168c,0x0036);
    assert(ar9565&&ar9565->family==Family::AR9004);
    assert(ar9565->pcie&&ar9565->macVersion==0x2c0&&ar9565->eepromLayout==EepromLayout::AR9300);
    assert(ar9565->limits.maxSpatialStreams==1&&ar9565->limits.band2GHz&&!ar9565->limits.band5GHz);
    const auto revisions=stationRevisionRange(*ar9565);
    assert(revisions.minimum==0&&revisions.maximum==2);
    const uint16_t ar9004Ids[] = { 0x0032, 0x0033, 0x0034, 0x0037 };
    for (uint16_t id : ar9004Ids) {
        const ChipProfile *chip = findChip(0x168c, id);
        assert(chip && chip->family == Family::AR9004);
        assert(chip->eepromLayout == EepromLayout::AR9300);
    }
    assert(findChip(0xffff, 0x002e) == nullptr);
    assert(findChip(0x168c, 0xffff) == nullptr);

    assert(std::strcmp(familyOps(Family::AR9002).name, "AR9002") == 0);
    HardwareContext ctx = { ar9287, 0, { nullptr, nullptr, nullptr } };
    assert(familyOps(Family::AR9002).initialize(ctx) == BringupResult::NotImplemented);
    assert(familyOps(Family::AR9003).initialize(ctx) == BringupResult::NotImplemented);
    assert(std::strcmp(familyName(Family::AR9004), "AR9004") == 0);
    assert(std::strcmp(familyOps(Family::AR9004).name, "AR9004") == 0);
    assert(familyOps(Family::AR9004).family == Family::AR9004);
    assert(familyOps(Family::AR9004).initialize(ctx) == BringupResult::NotImplemented);
    familyOps(Family::AR9004).shutdown(ctx);
    unsigned runtimeCalls=0;ctx.runtimeOwner=&runtimeCalls;
    ctx.initializeRuntime=[](void *p){++*static_cast<unsigned *>(p);return BringupResult::AwaitingCalibration;};
    assert(ar9002Ops().initialize(ctx)==BringupResult::AwaitingCalibration&&runtimeCalls==1);
    const auto *saved=ctx.profile;ctx.profile=findChip(0x168c,0x002b);
    assert(ar9002Ops().initialize(ctx)==BringupResult::InvalidHardware&&runtimeCalls==1);ctx.profile=saved;
    ctx.shutdownRuntime=[](void *p){++*static_cast<unsigned *>(p);};
    familyOps(Family::AR9002).shutdown(ctx);assert(runtimeCalls==2);
    testBoardIdentity();
    testEDMA();
    return 0;
}
