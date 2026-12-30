    // Additional host-only cases. Reuse the b6 Peer, descriptor fixtures,
    // and management() method from tests/adapter_power_csa.inc.
    static void postSwitchIQ(Peer &p) {
        p.rxIndex=p.txStatus=0;
        for(unsigned k=0;k<240&&!p.reply.iqValid&&p.reply.phase!=Ath9kRadioError;++k)p.tick();
        assert(p.reply.iqValid);
    }
    static void beta7() {
        unsigned cases=0;
        constexpr uint16_t ids[]={0x23,0x24,0x27,0x29,0x2a,0x2b,0x2c,0x2d,0x2e,0x30,0x32,0x33,0x34,0x36,0x37};
        for(auto id:ids)for(bool five:{false,true})for(bool wpa:{false,true}){
            if(five&&!(id==0x23||id==0x24||id==0x27||id==0x29||id==0x2a||id==0x30||id==0x33||id==0x34))continue;
            const auto ch=five?149:1,dest=five?153:6,last=five?157:11;
            const bool ht=id!=0x2c;
            auto start=[&](Peer &p,bool wide=false){
                p.start(id,1,false,false,Peer::Interrupt::Default,five);
                p.primary=uint8_t(ch);
                p.connect(wpa,ht,false,wide);if(wpa)p.authorizeWPA2();
                assert(p.reply.linkUp&&p.reply.iqValid&&p.reply.channel==unsigned(ch));
            };
            auto prefix=[&](const char *name){
                (void)name;++cases;
            };
            // All frames and user data here only traverse the simulated device.
            for(unsigned caps:{0x0100U,0x1000U,0x1100U,0x0000U}){
                Peer p;start(p);auto &s=*p.device._familyStation;
                uint8_t b[256]={0x80,0};std::memset(b+4,255,6);
                std::memcpy(b+10,v_ap,6);std::memcpy(b+16,v_ap,6);
                b[32]=100;b[34]=wpa?0x31:0x21;b[35]=uint8_t(4U|(caps>>8));
                size_t n=36;
                auto append=[&](const uint8_t *x,size_t len){assert(n+len<sizeof b);std::memcpy(b+n,x,len);n+=len;};
                const uint8_t rates[]={0,3,'A','P','1',1,3,0x8c,0x98,0xb0};
                const uint8_t rates2[]={0,3,'A','P','1',1,2,0x82,0x8c,3,1,1};
                if(five)append(rates,sizeof rates);else append(rates2,sizeof rates2);
                if(wpa)append(v_rsn,sizeof v_rsn);
                if(ht)n+=p.htElements(b+n);
                const uint8_t limits[]={7,6,'B','R',' ',uint8_t(ch),uint8_t(five?4:11),10,32,1,5};
                append(limits,sizeof limits);
                Ath9k::RadioDiscovery::Announcement a;
                assert(Ath9k::RadioDiscovery::parse(b,n,uint8_t(ch),38,nowMs,a)&&!a.invalidPower);
                assert(s.stationPower==20);
                p.receive(b,n);
                assert(s.station.lastBeacon==s.now());
                const auto cacheCap=s.cache.cappedPower(v_ap,uint8_t(ch),"BR",s.now(),20);
                p.tick(1);
                if(s.csaResuming){postSwitchIQ(p);p.beacon(wpa,ht);}
                assert(p.reply.linkUp&&s.acking&&!s.txInFlight);
                uint8_t ethernet[64]={};std::memcpy(ethernet,v_ap,6);
                std::memcpy(ethernet+6,v_sta,6);ethernet[12]=8;ethernet[14]=0x45;
                assert(p.device.networkOutput(ethernet,sizeof ethernet));
                for(unsigned i=0;!s.txInFlight&&i<10;i++)p.tick(1);
                AthFamilyRadioStats rf={};ath_family_radio_stats(s.hal,&rf);
                // Read the first series from the device-visible descriptor.
                // ar5416_desc.ds_ctl0 or ar9003_txc.ctl11, AR_XmitPower0 bits 16..21.
                assert(s.txInFlight==1);
                unsigned raw=~0U;
                for(unsigned ac=0;ac<AthFamilyTxQueues;++ac){
                    const auto &q=s.txQueues[ac];
                    if(!q.chains)continue;
                    const auto slot=ac*kTXDescriptorsPerQueue+q.head;
                    const auto *d=deviceRXBytes()+kTXDescriptor+slot*kDescriptorBytes;
                    raw=d[(s.board.enhanced?11U:2U)*4U+2U]&63U;
                }
                assert(raw==rf.descriptorCeiling);
                const unsigned expected=caps?10U:20U;
                assert(raw==expected&&a.power.ceiling==expected&&cacheCap==expected&&rf.powerCeiling==expected);
                assert(s.requestedStationPower==20&&p.reply.powerLimitTwiceDb==expected);
                prefix("CONSTRAINT");
                p.stop();
            }
            for(int count:{0,1,4}){
                Peer p;start(p);auto &s=*p.device._familyStation;
                management(p,wpa,ht,0,dest,count);
                assert(s.csaPending&&s.csaQuiet&&s.csaChannel==dest);
                auto due=s.csaDeadline-s.now();
                int tu=s.station.beaconIntervalTU;
                p.tick(1);
                auto first=s.channel;
                if(first==ch)p.tick(unsigned(due));
                assert(tu==100&&due==(count>1?308U:0U));
                assert(first==(count>1?ch:dest)&&s.channel==dest);
                prefix("CLOCK");
                p.stop();
            }
            {
                Peer p;start(p);auto &s=*p.device._familyStation;
                management(p,wpa,ht,0,dest,4);const auto due=s.csaDeadline;
                p.postBeacon(wpa,ht);p.tick(102);
                assert(s.now()<due&&s.csaCancelled==1&&!s.csaAnnounced&&s.csaChannel==ch);
                assert(s.csaQuiet&&!s.acking);
                p.tick(1);postSwitchIQ(p);p.beacon(wpa,ht);
                assert(!s.csaPending&&!s.csaResuming&&!s.csaQuiet&&s.acking&&p.reply.linkUp);
                if(s.now()<=due)p.tick(unsigned(due+1-s.now()));
                assert(s.channel==ch&&!s.csaCount&&s.localRetunes==1);
                prefix("CANCEL");
                p.stop();
            }
            {
                Peer p;start(p);auto &s=*p.device._familyStation;
                management(p,wpa,ht,0,dest,0);p.tick(1);postSwitchIQ(p);
                assert(s.csaResuming&&s.channel==dest&&!p.reply.linkUp);
                p.beacon(wpa,ht,false,0,false,uint8_t(last));
                assert(s.csaPending&&s.csaQuiet&&!p.reply.linkUp);
                p.tick(1);assert(s.channel==last&&s.csaCount==2);
                postSwitchIQ(p);p.beacon(wpa,ht);
                assert(p.reply.linkUp&&s.channel==last);
                prefix("CHAIN");
                p.stop();
            }
            {
                Peer p;start(p);auto &s=*p.device._familyStation;
                uint8_t action[]={0xd0,0,0,0, 0,0,0,0,0,0, 0,0,0,0,0,0, 0,0,0,0,0,0, 0,0, 0,4,37,3,1,uint8_t(dest),0};
                std::memcpy(action+4,v_sta,6);std::memcpy(action+10,v_ap,6);std::memcpy(action+16,v_ap,6);
                const auto seen=s.rxDescriptors;
                p.receive(action,sizeof action);p.tick(1);
                assert(s.rxDescriptors>seen);const auto after=s.channel;
                assert(after==dest&&s.actionSwitches==1);
                prefix("ACTION");
                p.stop();
            }
            {
                Peer p;start(p);auto &s=*p.device._familyStation;
                management(p,wpa,ht,0,ch,4);
                assert(s.csaPending&&s.csaQuiet&&!s.acking&&s.csaChannel==ch);
                p.beacon(wpa,ht);p.tick(1);postSwitchIQ(p);p.beacon(wpa,ht);
                assert(!s.csaPending&&s.acking&&p.reply.linkUp&&!s.csaCount);
                prefix("SELF");
                p.stop();
            }
            if(ht)for(int dbm:{10,5}){
                Peer p;start(p,true);auto &s=*p.device._familyStation;
                assert(s.secondary==1&&s.station.ht40Active&&s.stationPower==20);
                const auto before=p.reply.generation;
                management(p,wpa,ht,dbm,0);
                const unsigned covered=s.cache.cappedPower(v_ap,uint8_t(ch),"BR",s.now(),20,1);
                p.tick(1);
                if(s.csaResuming){postSwitchIQ(p);p.beacon(wpa,ht);}
                assert(covered==unsigned(dbm*2)&&s.stationPower==covered&&s.secondary==1&&s.station.ht40Active);
                assert(!p.reply.csaCount&&p.reply.linkUp&&p.reply.generation-before==unsigned(dbm==5));
                prefix("WIDTH");
                p.stop();
            }
        }
        assert(cases==594);
        for(auto id:{0x2e,0x32}){
            Peer p;p.start(id);p.connect(false,true);
            auto &s=*p.device._familyStation;
            management(p,false,true,5,6,4,true,3);
            p.postBeacon(false,true,false,0,false,0,0,v_sta);p.tick(1);
            assert(s.csaChannel==6&&s.csaAnnounced&&!s.csaCancelled);
            management(p,false,true,4,0);
            assert(s.csaQuiet&&s.csaCancelled==1&&!s.csaAnnounced&&s.csaChannel==1&&s.csaPower==255);
            p.tick(1);postSwitchIQ(p);p.beacon(false,true);
            assert(p.reply.linkUp&&s.stationPower==8&&s.profile.powerLimitTwiceDb==8&&!s.csaCount);
            management(p,false,true,0,6,4,false);
            assert(s.csaPending&&!s.csaQuiet);
            p.beacon(false,true);
            assert(!s.csaPending&&!s.csaQuiet&&s.acking&&s.csaCancelled==2);
            uint8_t cmd[30]={0xd0};
            std::memcpy(cmd+4,v_sta,6);std::memcpy(cmd+10,v_ap,6);std::memcpy(cmd+16,v_ap,6);
            cmd[24]=4;cmd[25]=4;cmd[26]=1;cmd[27]=81;cmd[28]=6;
            cmd[10]^=2;p.receive(cmd,sizeof(cmd));assert(!s.csaPending);cmd[10]^=2;
            p.receive(cmd,sizeof(cmd));assert(s.csaQuiet&&s.csaChannel==1&&!s.acking);
            p.beacon(false,true);p.tick(1);postSwitchIQ(p);p.beacon(false,true);
            assert(s.channel==1&&p.reply.linkUp&&!s.csaCount);
            p.stop();
        }
        puts("b7: cancellation retains stricter power, rejects a different AP, bounds public actions and clears normal countdowns");
        puts("b7: 594 checks on 15 PCI IDs and 46 band/security profiles passed (184 power, 138 timers, 184 cancel/chain/action/self, 88 width)");
    }
