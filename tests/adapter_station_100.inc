    // Exercise the full control path on the 13 non-AR9287 PCI IDs. The
    // requested widths here come from the fixture, not from the driver.
    static void release100(){
        constexpr uint16_t ids[]={0x23,0x24,0x27,0x29,0x2a,0x2b,0x2c,0x30,0x32,0x33,0x34,0x36,0x37};
        unsigned cases=0;
        setbuf(stdout,nullptr);
        puts("pci;modo2;modo5;canal;HT;MHz;perfilHT;SGI40;plano;retomada");
        for(auto id:ids){
            const bool dual=id==0x23||id==0x24||id==0x27||id==0x29||id==0x2a||id==0x30||id==0x33||id==0x34;
            for(int a:{-1,0,20,40})for(int b:{-1,0,20,40})for(bool five:{false,true}){
                if((!dual&&b>=0)||(five?b:a)<0)continue;
                Peer p;
                p.start(id,1,false,false,Peer::Interrupt::Default,b>=0,false,false,false,false,a,b);
                p.primary=five?149:1;
                const int g=id==0x2c?0:a;
                const bool ht=(five?b:g)>0,wide=(five?b:g)==40;
                const bool anyHT=g>0||b>0,anyWide=g==40||b==40;
                const auto caps=p.reply.capabilities;
                assert(bool(caps&Ath9kCapHT20)==anyHT&&bool(caps&Ath9kCapHT40)==anyWide);
                assert(bool(p.reply.rxChannelMask)==(a>=0));
                if(a<0)assert(p.reply.channel>13);
                auto &s=*p.device._familyStation;
                Ath9kChannelPlan plan{};
                s.channelPlan(plan);
                const unsigned flags=(g>0?1U:0U)|(g==40?2U:0U)|(b>0?4U:0U)|(b==40?8U:0U);
                assert(plan.bandCapabilities==flags);
                for(auto ch:{1,149}){
                    const bool allowed=(ch==1?a:b)>=0;
                    assert(bool(plan.rxMask&Ath9kChannelBit(ch))==allowed);
                    if(!allowed){
                        p.req.channel=ch;p.req.flags=Ath9kScanInclude5GHz;
                        assert(p.device.controlRequest(Ath9kScan,p.req,p.reply)==kIOReturnNotPermitted&&!(pciCommand&4));
                    }
                }
                Ath9kAdvancedRequest query{};
                query.version=ATH9K_ADVANCED_ABI;query.size=sizeof(query);query.operation=Ath9kAdvQuery;
                auto event=std::unique_ptr<Ath9kAdvancedReply>(new Ath9kAdvancedReply{});
                int client=0;
                assert(p.device.familyAdvancedRequest(&query,event.get(),&client)==kIOReturnSuccess);
                const bool present=event->capabilities&Ath9kHTProfilePresent;
                const bool sgi40=event->capabilities&Ath9kHTShortGI40;
                assert(present==anyHT&&sgi40==anyWide);
                assert(bool(Ath9kHTDecodeProfile(event->capabilities).shortGI40)==anyWide);
                if(!anyHT)assert(event->capabilities==caps);
                if(!wide){
                    p.req.channel=p.primary;p.req.powerLimitTwiceDb=20;p.req.security=Ath9kOpen;
                    p.req.ssidLength=3;std::memcpy(p.req.ssid,"AP1",3);std::memcpy(p.req.bssid,v_ap,6);
                    p.req.flags=Ath9kHT20|(ht?uint32_t(Ath9kHT40Plus):0U);
                    assert(p.device.controlRequest(Ath9kConnect,p.req,p.reply)==kIOReturnUnsupported&&!(pciCommand&4));
                }
                p.connect(true,ht,false,wide);
                if(id!=0x32)p.authorizeWPA2();
                assert(s.station.htActive==ht&&s.station.ht40Active==wide);
                assert(p.reply.channel==p.primary&&bool(s.secondary)==wide);
                p.sleepWake(true);
                assert(s.channel==p.primary&&s.station.config.htEnabled==ht&&bool(s.secondary)==wide);
                p.completeAssociation(true,ht,false);
                p.authorizeWPA2();
                assert(p.reply.linkUp&&s.station.htActive==ht&&s.station.ht40Active==wide);
                p.disconnect();
                p.stop();
                printf("%04x;%d;%d;%u;%d;%d;%d;%d;%u;ok\n",id,a,b,p.primary,ht,wide?40:20,present,sgi40,flags);
                ++cases;
            }
        }
        assert(cases==207);
    }
