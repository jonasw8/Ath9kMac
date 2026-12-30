#define ATH9K_TEST_WPA2_VECTOR 1
#include "ControlAdapterFixture.hpp"
#include "mixed_rsn_vectors.inc"
static void htCapabilities(){
    for(unsigned interval:{1U,5000U,60000U,60001U,0U}){
        W::State s;s.config.enabled=true;s.config.mac[0]=2;s.config.bssid[0]=4;
        s.phase=W::Phase::Associating;s.htRequested=true;
        uint8_t reply[37]={0x10};reply[4]=2;reply[10]=reply[16]=4;
        reply[26]=30;reply[30]=56;reply[31]=5;reply[32]=3;
        W::put16(reply+33,uint16_t(interval));
        s.managementFrame(reply,interval?37:30,100);
        assert(!s.htRejected&&!s.pendingAssoc);
        if(!interval||interval>60000){assert(s.phase==W::Phase::Backoff);continue;}
        const auto when=100+(interval*1024+999)/1000;
        s.managementFrame(reply,37,101);
        assert(s.deadline==when);
        uint64_t outer=35100;s.honorComeback(outer);
        assert(outer>=when+5000);
        auto cancelled=s;cancelled.disable();cancelled.tick(when);assert(!cancelled.pendingAssoc);
        s.tick(when-1);assert(!s.pendingAssoc);
        s.tick(when);assert(s.pendingAssoc&&s.htRequested);
    }
    for(unsigned mask:{1U,2U,3U,7U})for(bool sgi:{false,true})for(bool edma:{false,true})for(bool wide:{false,true}){
        const auto profile=Ath9kHTBoardProfile(mask,sgi,edma);
        const auto wire=Ath9kHTDecodeProfile(Ath9kHTProfileBits(profile)|Ath9kCapHT20);
        uint8_t native[37],external[37];
        assert(Ath9k::HT20::stationElements(native,sizeof(native),wide,edma&&mask==7?3:mask>=3?2:1,sgi,edma?0x1b:0x1d)==37);
        assert(Ath9kHTElements(external,sizeof(external),wide,wire)==37);
        assert(!memcmp(native,external,37)&&native[15]==(mask>=3?255:0));
        assert(native[16]==(edma&&mask==7?255:0));
        assert(native[13]==(edma?0x1b:0x1d)&&bool(native[11]&0x40)==(sgi&&wide));
        assert(!Ath9kHTElements(external,36,wide,wire));
        W::Config cfg;cfg.htEnabled=true;cfg.htShortGI=sgi;cfg.secondary=wide?1:0;
        cfg.htRXStreams=wire.streams;cfg.htAMPDUParameters=wire.ampdu;
        uint8_t frame[28+74]={};
        memcpy(frame+28,external,37);memcpy(frame+65,external,37);
        assert(W::validAssociationHT(cfg,frame,65));
        assert(!W::validAssociationHT(cfg,frame,64)&&!W::validAssociationHT(cfg,frame,102));
        cfg.htEnabled=false;assert(!W::validAssociationHT(cfg,frame,65));cfg.htEnabled=true;
        cfg.secondary=0;assert(W::validAssociationHT(cfg,frame,65)==!wide);
        cfg.secondary=wide?1:0;frame[28+13]=0;
        assert(!W::validAssociationHT(cfg,frame,65));
    }
    assert(Ath9kHTDecodeProfile(0).streams==1);
    for(unsigned rx:{1U,3U,7U})for(unsigned tx:{1U,3U,7U}){
        const auto cap=Ath9kHTRadioProfile(rx,tx,false,true,true,true,true);
        const auto profile=Ath9kHTDecodeProfile(Ath9kHTProfileBits(cap));
        uint8_t data[65]={};assert(Ath9kHTElements(data+28,37,1,profile)==37);
        assert(profile.txStreams==(tx==7?3:tx==3?2:1)&&profile.streams==(rx==7?3:rx==3?2:1));
        assert(data[54]==(rx==tx?1:3+4*(profile.txStreams-1)));
        assert((data[39]&0x61U)==0x41&&data[40]==1);
        W::Config cfg;cfg.secondary=1;cfg.setHTProfile(profile);
        assert(W::validAssociationHT(cfg,data,65));
        data[54]^=2;assert(!W::validAssociationHT(cfg,data,65));
    }
    Ath9kPCIDevice d;setup(d);
    d._boardCalibration.rxMask=3;d._boardCalibration.txMask=3;
    Ath9kAdvancedReply current={};d.advancedSnapshot(current);
    assert(Ath9kHTDecodeProfile(current.capabilities).ampdu==0x1b);
    d.setProperty("Ath9kAR9287LargeRX",false);d.advancedSnapshot(current);
    assert(Ath9kHTDecodeProfile(current.capabilities).ampdu==0x1d);
    for(unsigned flags:{0U,2U,10U,34U,42U}){
        d._boardCalibration.opCapFlags=uint8_t(flags);
        const bool ht=flags==2||flags==10,wide=flags==2;
        Ath9kChannelPlan plan={};
        assert(!d.channelPlanAction(&d,&plan,nullptr,nullptr,nullptr));
        assert(bool(plan.bandCapabilities&Ath9kBand2GHzHT20)==ht&&bool(plan.bandCapabilities&Ath9kBand2GHzHT40)==wide);
        assert(!call(d,Ath9kGetStatus));
        Ath9kAdvancedReply advanced={};d.advancedSnapshot(advanced);
        for(auto caps:{reply->capabilities,advanced.capabilities})
            assert(bool(caps&Ath9kCapHT20)==ht&&bool(caps&Ath9kCapHT40)==wide);
        auto q=profile();q.channel=1;q.flags|=Ath9kHT40Plus;
        if(!wide)assert(call(d,Ath9kConnect,q)==kIOReturnUnsupported);
        q.flags&=~Ath9kHT40Plus;
        if(!ht)assert(call(d,Ath9kConnect,q)==kIOReturnUnsupported);
    }
    dispose(d);
}
static void aggregateBounds(){
    uint16_t lengths[16];for(auto &n:lengths)n=1510;
    Ath9k::LegacyRateControl::Plan plan;plan.used=2;
    plan.series[0].rate=0x8f;plan.series[1].rate=0x87;
    for(unsigned exponent=0;exponent<=3;++exponent){
        uint8_t ie[26]={};ie[2]=uint8_t(exponent);ie[3]=255;
        Ath9k::HT20::Peer peer;
        assert(peer.capabilities(ie,sizeof(ie)));
        assert(peer.maximumAggregate==(1U<<(13+exponent))-1);
        const auto layout=Ath9k::AMPDU::prepare(lengths,16,plan,peer.maximumAggregate,0,false,64);
        assert(layout.bytes<=peer.maximumAggregate);
        assert((layout.bytes>16383)==(exponent>=2));
        if(exponent>=2)assert(layout.frames==16);
    }
    assert(Ath9k::AMPDU::prepare(lengths,16,plan,65535,0,false,4).frames==4);
    assert(Ath9k::AMPDU::prepare(lengths,16,plan,65535,0,false,64,false,1000).bytes<9000);
    assert(Ath9k::HT20::duration(0x80,65535)==65535U);
    // Descriptor values compared with Linux ath9k xmit.c, 2687c848e578.
    assert(Ath9k::HT20::duration(0x97,1500,true,true)==73);
    assert(Ath9k::HT20::budgetDuration(0x97,1500,true,true)==77);
    assert(Ath9k::HT20::delimiters(64,0x87,false,7,true)==51);
    assert(Ath9k::HT20::delimiters(64,0x8f,true,7,false)==49);
    assert(Ath9k::HT20::delimiters(64,0x93,true,7,true)==65);
    auto four=plan;
    four.used=4;four.series[2].rate=0x82;four.series[3].rate=0x80;
    four.htVariants=true;four.sgiSeries=15;four.wideSeries=12;
    const auto batch=Ath9k::AMPDU::prepareTX(lengths,16,four,65535,0,true,64,false,0,110);
    assert(batch.bytes>16383&&batch.frames==16&&four.used==2&&four.wideSeries==0&&four.sgiSeries==3);
    const auto bounded=Ath9k::AMPDU::prepareTX(lengths,16,four,65535,0,true,64,false,1200,110);
    assert(bounded.frames>1&&Ath9k::HT20::duration(0x87,bounded.bytes,true)+110<=1200);
    assert(!Ath9k::AMPDU::prepareTX(lengths,16,four,65535,0,true,64,false,80,110).frames);
    assert(Ath9k::HT20::delimiters(1500,0x87,false,0,false,true)==10);
    assert(Ath9k::HT20::delimiters(1500,0x87,false,0,false,false,true)==60);
    auto keyed=Ath9k::AMPDU::prepare(lengths,2,plan,65535,0,false,64,false,0,true);
    auto soft=Ath9k::AMPDU::prepare(lengths,2,plan,65535,0,false,64);
    assert(keyed.frames==2&&keyed.bytes==soft.bytes+40);
    assert(Ath9k::HT20::duration(0x87,1500,false,false,true)>Ath9k::HT20::duration(0x87,1500));
    auto multi=plan;multi.series[0]={0x87,1};multi.series[1]={0x86,1};
    const auto bounded6=Ath9k::AMPDU::prepareTX(lengths,16,multi,65535,0,false,64,false,0,50,true);
    assert(bounded6.frames>=2&&bounded6.frames<16);
    Ath9k::HT20::RetrySegment segment(15,1023);
    for(unsigned i=0;i<multi.used;++i)assert(segment.add(Ath9k::HT20::duration(multi.series[i].rate,bounded6.bytes)+50));
    plan.series[1].rate=0x80;
    const auto slow=Ath9k::AMPDU::prepare(lengths,16,plan,65535,0,false,64);
    assert(slow.frames==2&&Ath9k::HT20::duration(0x80,slow.bytes)<=4000);
}
static void mixedGroup(){
    Ath9kPCIDevice d;auto *r=ready(d,true);auto &s=*r->security;
    assert(r->station.config.allowTKIPGroup);
    // Start with the advertised RSN. Exercise real native cipher selection,
    // the Association Request and the TX service's supplicant startup.
    r->station.phase=W::Phase::Searching;r->station.groupCipher=AthSecurity::GroupCipher::Unsupported;
    r->station.aid=0;
    uint8_t beacon[128]={0x80};beacon[32]=100;beacon[34]=0x11;
    memset(beacon+4,255,6);memcpy(beacon+10,v_ap,6);memcpy(beacon+16,v_ap,6);
    const uint8_t ies[]={0,3,'A','P','1',1,4,0x82,0x84,0x8b,0x96,3,1,1};
    constexpr size_t rsn=36+sizeof(ies);
    memcpy(beacon+36,ies,sizeof(ies));memcpy(beacon+rsn,mixed_rsn,sizeof(mixed_rsn));
    assert(r->station.beacon(beacon,rsn+sizeof(mixed_rsn),nowMs));
    assert(r->station.groupCipher==AthSecurity::GroupCipher::TKIP);
    memcpy(beacon+rsn,v_rsn,sizeof(v_rsn));
    assert(!r->station.beacon(beacon,rsn+sizeof(v_rsn),nowMs));
    const auto ack=[&](){
        auto *ds=reinterpret_cast<T::Descriptor *>(deviceTXBytes());
        ds->status[9]=ds->status[1]=1;mmio[0x0840/4]=mmio[0x0a00/4]=0;
        nowMs+=2;assert(d.serviceStationTX(nowMs,false));
    };
    assert(d.serviceStationTX(nowMs)&&r->txInFlight&&s.begun);
    ack();
    uint8_t response[30]={0xb0};memcpy(response+4,v_sta,6);memcpy(response+10,v_ap,6);memcpy(response+16,v_ap,6);
    response[26]=2;
    assert(r->station.managementFrame(response,sizeof(response),nowMs));
    assert(d.serviceStationTX(nowMs)&&r->txInFlight);
    const auto *assoc=deviceTXBytes()+2048;
    assert(assoc[0]==0&&assoc[28]==0&&assoc[33]==1);
    const auto *selected=assoc+39;
    assert(selected[0]==48&&selected[7]==2&&selected[8]==1&&selected[13]==4);
    ack();
    response[0]=0x10;response[26]=0;response[28]=7;
    assert(r->station.managementFrame(response,sizeof(response),nowMs)&&r->station.phase==W::Phase::Associated);
    d.stationLinkUpdate();assert(!r->stationLink);
    assert(d.processEAPOL(v_m1,sizeof(v_m1))&&d.processEAPOL(mixed_m3,sizeof(mixed_m3)));
    assert(s.waitingM4ACK&&s.ccmp.pairwise.installed&&!s.ccmp.group[1].installed&&s.tkip.slots[1].installed);
    assert(!d.receiveStationData(mixed_group_data,sizeof(mixed_group_data)));
    assert(d.serviceStationTX(nowMs)&&r->inFlightAuthorizes);
    auto *desc=reinterpret_cast<T::Descriptor *>(txTestBytes);
    desc->status[9]=desc->status[1]=1;mmio[0x0840/4]=0;nowMs+=20;
    assert(d.serviceStationTX(nowMs,false)&&s.authorized&&r->stationLink);
    Ath9k::RXReorder::CryptoTag hw;hw.decrypted=true;
    assert(!d.receiveStationData(mixed_group_data,sizeof(mixed_group_data),false,&hw));
    assert(!d.receiveStationData(mixed_before_rsc,sizeof(mixed_before_rsc)));
    assert(d.receiveStationData(mixed_group_data,sizeof(mixed_group_data))&&delivered==1);
    assert(!d.receiveStationData(mixed_group_data,sizeof(mixed_group_data))&&delivered==1);
    s.ccmp.txPN=37;
    assert(d.processEAPOL(mixed_group1,sizeof(mixed_group1))&&s.ccmp.txPN==37);
    assert(d.receiveStationData(mixed_rekey_data,sizeof(mixed_rekey_data))&&delivered==2);
    assert(!d.receiveStationData(mixed_bad_mic1,sizeof(mixed_bad_mic1))&&r->stationLink);
    assert(!d.receiveStationData(mixed_bad_mic1,sizeof(mixed_bad_mic1))&&d._tkipMICFailures==1);
    assert(!d.receiveStationData(mixed_bad_mic2,sizeof(mixed_bad_mic2))&&!r->stationLink);
    assert(d._tkipBlockedUntil==nowMs+60000&&d._tkipGroupRX==2&&d._tkipReportsQueued==2);
    assert(!s.authorized&&!s.ccmp.pairwise.installed&&!s.tkip.slots[2].installed);
    r->station.phase=W::Phase::Authenticating;r->station.groupCipher=AthSecurity::GroupCipher::TKIP;
    assert(d.serviceStationTX(nowMs)&&r->station.phase==W::Phase::Backoff&&!s.begun);
    d.stopPassiveRX("parity-end");d.releasePassiveRX();
}
int main(){
    Ath9kControlReply status={};reply=&status;
    htCapabilities();aggregateBounds();mixedGroup();
    puts("HT profiles, EEPROM gates, aggregate limits, native AR9287 mixed RSN and MIC countermeasures passed");
}
