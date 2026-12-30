    // Management frames go only to the project's simulated RX descriptors.
    static void management(Peer &p,bool wpa,bool ht,int dbm,int target,int count=0,bool quiet=true,int destDbm=0,bool onlyPrimary=false){
        uint8_t data[256]={0x80,0};
        std::memset(data+4,255,6);std::memcpy(data+10,v_ap,6);std::memcpy(data+16,v_ap,6);
        data[32]=100;data[34]=wpa?0x31:0x21;data[35]=5;
        size_t n=36;
        auto add=[&](const uint8_t *x,size_t len){assert(n+len<sizeof(data));std::memcpy(data+n,x,len);n+=len;};
        bool band5=p.primary>13;
        const uint8_t basic[]={0,3,'A','P','1',1,3,0x8c,0x98,0xb0};
        const uint8_t basic2[]={0,3,'A','P','1',1,2,0x82,0x8c,3,1,1};
        if(band5)add(basic,sizeof basic);else add(basic2,sizeof basic2);
        if(wpa)add(v_rsn,sizeof v_rsn);
        if(ht)n+=p.htElements(data+n);
        if(dbm){
            const uint8_t power[]={7,6,'B','R',' ',uint8_t(band5?149:1),uint8_t(onlyPrimary?1:band5?4:11),uint8_t(dbm<0?5:dbm),32,1,uint8_t(dbm<0?5:0)};
            if(destDbm){
                // Split Country IE. A distinct, lower triplet covers the destination.
                const uint8_t pair[]={7,10,'B','R',' ',p.primary,1,uint8_t(dbm),uint8_t(target),1,uint8_t(destDbm),0};
                add(pair,sizeof pair);
            }else add(power,sizeof power);
        }
        if(target){
            const uint8_t csa[]={37,3,uint8_t(quiet),uint8_t(target),uint8_t(count)};
            add(csa,sizeof csa);
        }
        Ath9k::RadioDiscovery::Announcement a={};
        assert(Ath9k::RadioDiscovery::parse(data,n,p.primary,35,nowMs,a));
        assert(!a.invalidPower&&(!dbm||a.power.ceiling==(dbm<0?0:2*dbm))&&a.csa==bool(target)&&a.nextChannel==target);
        p.receive(data,n);
    }
    static void beginJoin(Peer &p,bool ht,bool wpa=false){
        p.req.channel=1;p.req.powerLimitTwiceDb=20;p.req.security=wpa?Ath9kWPA2PSK:Ath9kOpen;
        p.req.ssidLength=3;std::memcpy(p.req.ssid,"AP1",3);std::memcpy(p.req.bssid,v_ap,6);
        if(wpa)std::memcpy(p.req.pmk,v_pmk,sizeof(v_pmk));
        p.req.flags=Ath9kAutoReconnect|(ht?uint32_t(Ath9kHT20):0U);
        assert(p.device.controlRequest(Ath9kConnect,p.req,p.reply)==kIOReturnSuccess);
    }
    static void waitJoin(Peer &p){
        if(Ath9k::ar9287Station(p.device._chip))p.prime9287RX();
        else {p.rxIndex=p.txStatus=0;p.tick();}
        for(unsigned i=0;i<240&&!p.reply.iqValid&&p.reply.phase!=Ath9kRadioError;++i)p.tick();
        assert(p.reply.iqValid&&p.reply.phase==Ath9kConnecting&&!p.link);
    }
    static void powerAssert(Peer &p,unsigned limit,bool descriptor){
        const auto &s=*p.device._familyStation;
        AthFamilyRadioStats rf{};ath_family_radio_stats(s.hal,&rf);
        assert(s.stationPower==limit&&rf.powerCeiling==limit);
        if(descriptor)assert(rf.descriptorCeiling==limit);
    }
    static void blockedJoin(Peer &p,const char *reason){
        const auto &s=*p.device._familyStation;
        assert(p.reply.phase==Ath9kRadioError&&!std::strcmp(p.reply.lastError,reason));
        assert(!s.running&&!s.acking&&!s.txCount&&!s.txInFlight&&!s.retune&&!(pciCommand&4U));
    }
    static void checkJoin(Peer &p,bool ht,bool wpa,bool repeat=false){
        auto &s=*p.device._familyStation;
        const auto before=p.reply.generation;
        assert(!s.acking&&!s.txInFlight&&s.retune&&s.csaQuiet&&s.joinPowerRetried&&!p.link);
        assert(s.profile.powerLimitTwiceDb==10&&s.profile.channel==1&&s.powerReductions==1&&s.joinPowerRetries==1);
        waitJoin(p);
        assert(p.reply.generation==before+1&&s.acking&&!s.txInFlight&&!s.txCount);
        powerAssert(p,10,false);
        p.testDbm=repeat?5:0;
        p.beacon(wpa,ht);
        // Sample at publication of authentication, before any TX completion.
        assert(s.txInFlight==1&&deviceRXBytes()[kTXBuffer]==0xb0);
        powerAssert(p,10,true);
        p.finishAssociation(wpa,ht);
        if(wpa)p.authorizeWPA2();
        assert(p.link&&p.reply.linkUp&&p.reply.generation==before+1&&!s.joinPowerRetried);
        powerAssert(p,10,true);
    }
    static void earlyJoin(uint16_t id,bool ht,int dbm,bool repeat){
        Peer p;p.start(id);beginJoin(p,ht);
        auto &s=*p.device._familyStation;
        if(id==0x27||id==0x2d||id==0x2e)p.tick();
        else{
            // In the other models the first callback normally completes IQ.
            // Run the real tune first, holding the first calibration poll.
            s.retune=false;
            assert(!s.tune(1,true));
            s.nextCal=s.now()+100;p.status();
        }
        assert(s.running&&s.configured&&!s.stationReady()&&!s.acking);
        management(p,false,ht,dbm,0);
        if(dbm<0)blockedJoin(p,"family-bss-power-prohibited");
        else checkJoin(p,ht,false,repeat);
        p.stop();
    }
    static void channelPower(uint16_t id,bool five,bool wpa,int mode){
        Peer p;p.start(id,1,false,false,Peer::Interrupt::Default,five);
        const bool ht=id!=0x2c;
        p.primary=five?149:1;
        p.connect(wpa,ht);
        if(wpa)p.authorizeWPA2();
        auto &s=*p.device._familyStation;
        assert(s.channel==p.primary&&p.link&&s.stationPower==20);
        const uint8_t target=(mode&2)?(five?153:6):0;
        const auto expected=target?target:p.primary;
        const auto generation=p.reply.generation;
        management(p,wpa,ht,(mode&1)?5:0,target);
        assert(s.csaPending&&s.csaQuiet&&!s.acking&&s.csaChannel==expected);
        p.tick();
        assert(s.channel==expected&&s.profile.channel==expected&&s.station.config.channel==expected);
        assert(p.reply.generation==generation+1&&s.powerReductions==unsigned(mode&1));
        powerAssert(p,(mode&1)?10:20,false);
        p.rxIndex=p.txStatus=0;
        for(unsigned i=0;i<240&&!p.reply.iqValid;++i)p.tick();
        assert(p.reply.iqValid&&!p.reply.linkUp&&s.csaResuming);
        p.beacon(wpa,ht);
        assert(p.link&&p.reply.linkUp&&!s.csaResuming&&p.reply.phase==Ath9kConnected);
        assert(!wpa||(s.security&&s.security->authorized));
        p.stop();
    }
    static void powerEdges(){
        // A cache write between tune and ACK, or between ACK and the first
        // descriptor, must be enforced even if the next beacon omits Country.
        for(bool beforeAck:{false,true})for(bool prohibit:{false,true}){
            Peer p;p.start(0x32);beginJoin(p,true);
            auto &s=*p.device._familyStation;
            if(beforeAck){s.retune=false;assert(!s.tune(1,true));p.status();}
            else waitJoin(p);
            Ath9kControlBSS b={};b.channel=1;b.seenMs=s.now();std::memcpy(b.bssid,v_ap,6);
            Ath9k::RadioDiscovery::PowerHint hint;
            hint.country[0]='B';hint.country[1]='R';hint.ceiling=prohibit?0:10;
            s.cache.observe(b,nullptr,hint);
            if(beforeAck)p.tick();else p.beacon(false,true);
            if(prohibit)blockedJoin(p,"family-bss-power-prohibited");
            else checkJoin(p,true,false);
            p.stop();
        }
        for(int id:{0x2e,0x32}){
            Peer p;p.start(id);beginJoin(p,true);waitJoin(p);
            management(p,false,true,5,0);waitJoin(p);
            management(p,false,true,4,0);
            blockedJoin(p,"family-power-retry-exhausted");
            // A new request gets its own retry budget, still under the cache cap.
            beginJoin(p,true);waitJoin(p);
            powerAssert(p,8,false);
            assert(!p.device._familyStation->joinPowerRetried);
            p.stop();
        }
        for(bool quiet:{false,true}){
            Peer p;p.start(0x2e);p.connect(false,true);
            auto &s=*p.device._familyStation;
            management(p,false,true,5,6,4,quiet,3);
            const auto due=s.csaDeadline;
            assert(s.csaPending&&s.csaQuiet&&s.csaChannel==6&&s.csaPower==6&&due>s.now()+300);
            assert(!s.acking&&!s.txInFlight);
            // Repeating a longer countdown cannot postpone the change.
            management(p,false,true,5,6,6,quiet);
            assert(s.csaDeadline==due&&s.csaPower==6);
            management(p,false,true,4,6,4,quiet);
            assert(s.csaDeadline==due&&s.csaChannel==6&&s.profile.powerLimitTwiceDb==8);
            assert(s.now()<due&&s.channel==1&&!s.acking&&s.csaQuiet);
            if(quiet){
                p.tick(unsigned(due-s.now()-1));assert(s.channel==1&&!s.acking);
                p.tick(1);
            }else{
                management(p,false,true,4,6,0,false);
                assert(s.csaDeadline<due);p.tick(1);
            }
            assert(s.channel==6&&s.profile.channel==6&&s.csaCount==1);
            powerAssert(p,6,false);p.resumeAfterCSA(false);
            p.stop();
        }
        {
            Peer p;p.start(0x32);p.connect(false,true);
            management(p,false,true,5,14);p.tick();
            blockedJoin(p,"family-channel-switch-not-permitted");p.stop();
        }
        {
            Peer p;p.start(0x2e);p.connect(false,true);
            management(p,false,true,-1,6);
            blockedJoin(p,"family-bss-power-prohibited");p.stop();
        }
        {
            Peer p;p.start(0x32);p.connect(false,true,false,true);
            auto &s=*p.device._familyStation;
            assert(s.secondary==1);
            management(p,false,true,5,0,0,true,0,true);
            p.tick();
            assert(s.channel==1&&!s.secondary&&s.forceHT20&&s.regulatoryNarrowings==1);
            powerAssert(p,10,false);p.announceWide=false;p.resumeAfterCSA(false);p.stop();
        }
        {
            Peer p;p.start(0x32);p.connect(true,true);p.authorizeWPA2();
            auto &s=*p.device._familyStation;
            s.security->pairRekey=true;
            management(p,true,true,5,6);p.tick();
            assert(s.channel==6&&!s.csaResuming&&!s.authorizedLink&&s.security&&!s.security->begun);
            assert(!s.txInFlight&&!s.txCount&&!s.security->authorized);
            powerAssert(p,10,false);
            p.rxIndex=p.txStatus=0;p.exchangeAssociation(true,true);p.authorizeWPA2();
            assert(p.reply.linkUp);p.stop();
        }
        puts("b6: ACK and first TX gates, retry bounds, countdown, split triplets, denial, HT20 and fresh association passed");
    }
    static void peerScope(){
        // The selected BSS limit survives an off-channel observation of
        // the same MAC even if its cache entry is replaced during the visit.
        {
            Peer p;p.start(0x32);auto &s=*p.device._familyStation;
            p.req.channel=1;
            assert(p.device.controlRequest(Ath9kScan,p.req,p.reply)==kIOReturnSuccess);
            p.tick();p.testDbm=5;p.beacon(true,true);p.tick(unsigned(kDwellMs)+1);
            assert(!p.reply.scanning&&s.cache.cappedPower(v_ap,1,"BR",s.now(),20)==10);
            p.testDbm=0;p.rxIndex=p.txStatus=0;
            p.connect(true,true);p.authorizeWPA2();
            assert(s.profile.powerLimitTwiceDb==10&&s.requestedStationPower==20);
            powerAssert(p,10,true);
            p.req.channel=6;p.req.ssidLength=0;p.req.flags=Ath9kScanBackground;
            assert(p.device.controlRequest(Ath9kScan,p.req,p.reply)==kIOReturnSuccess);
            p.tick();p.tick();p.finishTX();p.rxIndex=p.txStatus=0;
            p.beacon(false,false,false,0,false,0,6);
            assert(s.cache.cappedPower(v_ap,1,"BR",s.now(),20)==20);
            p.tick(unsigned(kBGDwellMs)+1);p.rxIndex=p.txStatus=0;
            for(unsigned i=0;i<20&&!familyFixtureTXDepth(0);++i)p.tick();
            assert(deviceRXBytes()[kTXBuffer]==0x48&&deviceRXBytes()[kTXBuffer+1]==1);
            powerAssert(p,10,true);p.finishTX();
            assert(p.link&&p.reply.linkUp&&!p.reply.scanning);p.stop();
        }
        {
            Peer p;p.start(0x32);p.connect(false,true);
            auto &s=*p.device._familyStation;
            management(p,false,true,5,0);p.tick();p.resumeAfterCSA(false);
            assert(s.profile.powerLimitTwiceDb==10&&s.requestedStationPower==20);
            // The candidate has a separate, less restrictive 8 dBm ceiling.
            Ath9kControlBSS alt{};alt.channel=6;alt.ssidLength=3;std::memcpy(alt.ssid,"AP1",3);
            std::memcpy(alt.bssid,v_ap,6);alt.bssid[5]^=2;alt.rssi=-56;
            Ath9k::RadioDiscovery::PowerHint hint;hint.country[0]='B';hint.country[1]='R';hint.ceiling=16;
            s.peerRSSI=-79;s.nextRoamReview=0;s.proactiveRoam=true;
            for(unsigned i=0;i<3;++i){
                alt.seenMs=s.now();s.cache.observe(alt,nullptr,hint);
                assert(s.reviewRoam(s.now())==(i==2));
                nowMs+=500;
            }
            assert(s.retune&&s.profile.channel==6&&s.profile.powerLimitTwiceDb==16);
            p.tick();powerAssert(p,16,false);p.stop();
        }
        {
            Peer p;p.start(0x32);beginJoin(p,true);waitJoin(p);
            auto &s=*p.device._familyStation;
            s.station.config.externalMLME=true;
            management(p,false,true,5,0);
            blockedJoin(p,"family-power-reauth-required");p.stop();
        }
        {
            Peer p;p.start(0x32);beginJoin(p,true);waitJoin(p);
            auto &s=*p.device._familyStation;
            ++p.device._resetGeneration;
            assert(!s.stationPowerReady());p.status();
            blockedJoin(p,"family-power-stale-tune");p.stop();
        }
        puts("b6: background return, replacement BSSID, external reauthentication and stale generation passed");
    }
    static void beta6(){
        peerScope();powerEdges();
        const int all[]={0x23,0x24,0x27,0x29,0x2a,0x2b,0x2c,0x2d,0x2e,0x30,0x32,0x33,0x34,0x36,0x37};
        unsigned switches=0;
        for(int id:all){
            const bool ht=id!=0x2c;
            for(bool five:{false,true})for(bool wpa:{false,true})for(int mode=1;mode<=3;++mode){
                if(five&&!(id==0x23||id==0x24||id==0x27||id==0x29||id==0x2a||id==0x30||id==0x33||id==0x34))continue;
                channelPower(id,five,wpa,mode);++switches;
            }
            for(bool wpa:{false,true})for(bool lower:{false,true}){
                Peer p;p.start(id);beginJoin(p,ht,wpa);waitJoin(p);
                management(p,wpa,ht,lower?5:10,0);
                auto &s=*p.device._familyStation;
                if(lower)checkJoin(p,ht,wpa);
                else{
                    assert(s.txInFlight&&!s.retune&&deviceRXBytes()[kTXBuffer]==0xb0);
                    powerAssert(p,20,true);
                }
                p.stop();
            }
            for(bool repeat:{false,true})earlyJoin(id,ht,5,repeat);
            earlyJoin(id,ht,-1,false);
            printf("b6: %04x join, early RX, zero cap, power and CSA passed\n",id);
        }
        assert(switches==138);
        puts("b6: 138 channel/power combinations, 60 join cases and 45 pre-IQ cases passed");
    }
