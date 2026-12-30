    // Isolated, in-memory adapter and HAL from the project. No live interfaces.
    static void beta8(){
        unsigned total=0;
        setbuf(stdout,nullptr);
        constexpr uint16_t ids[]={0x23,0x24,0x27,0x29,0x2a,0x2b,0x2c,0x2d,0x2e,0x30,0x32,0x33,0x34,0x36,0x37};
        puts("pci;ghz;rede;caso;canalInicial;canalFinal;link;larguraInicial;larguraFinal;serial0;serial1;preservadas;trocas;canceladas;locais;pendente;pausa;pedido;perfil;hal;desc;campoDMA;cache;dtpc;invalidPower;deltaGeracao;deltaRx;erro;taxa0;bit40;retomando;reativacoes;sequencias;restauracoes");
        for(auto id:ids)for(bool five:{false,true})for(bool wpa:{false,true}){
            if(five&&!(id==0x23||id==0x24||id==0x27||id==0x29||id==0x2a||id==0x30||id==0x33||id==0x34))continue;
            const auto ch=five?149:1,dest=five?153:6,last=five?157:11;
            const bool ht=id!=0x2c;
            for(int mode=0;mode<16;++mode){
                const char *names[]={"dtpc","dtpcPais","dtpcMaisAlto","dtpcSemPais","dtpcOutraFaixa","restaurar",
                    "csa","cancelamento","potencia","cancelarSemPausa","cadeia","retirar40","retirar40SemPais","cancelarSemPais","persistirSemPais","dtpcZeroSemPais"};
                const bool wide=mode==11||mode==12;
                if(wide&&!ht)continue;
                Peer p;p.start(id,1,false,false,Peer::Interrupt::Default,five);
                p.primary=uint8_t(ch);
                p.connect(wpa,ht,false,wide);if(wpa)p.authorizeWPA2();
                auto &s=*p.device._familyStation;
                assert(p.reply.linkUp&&p.reply.iqValid&&p.reply.channel==unsigned(ch));
                assert(bool(s.secondary)==wide&&s.stationPower==20);
                const auto gen=p.reply.generation;
                s.publish();
                const auto before=p.count("Ath9kFamilyAssociationSerial");
                const auto rx=s.rxDescriptors;
                unsigned observed=255,invalid=0;
                auto realign=[&](){
                    p.tick(1);
                    if(s.csaResuming){postSwitchIQ(p);p.beacon(wpa,ht);}
                };
                if(mode==0||mode==1||mode==2||mode==3||mode==4||mode==11||mode==12||mode==13||mode==14||mode==15){
                    if(mode==13||mode==14)management(p,wpa,ht,0,dest,4,true);
                    uint8_t b[256]={0x80,0};std::memset(b+4,255,6);
                    std::memcpy(b+10,v_ap,6);std::memcpy(b+16,v_ap,6);
                    b[32]=100;b[34]=wpa?0x31:0x21;b[35]=5;
                    size_t n=36;
                    auto append=[&](const uint8_t *x,size_t len){assert(n+len<sizeof b);std::memcpy(b+n,x,len);n+=len;};
                    const uint8_t rates[]={0,3,'A','P','1',1,3,0x8c,0x98,0xb0};
                    const uint8_t rates2[]={0,3,'A','P','1',1,2,0x82,0x8c,3,1,1};
                    if(five)append(rates,sizeof rates);else append(rates2,sizeof rates2);
                    if(wpa)append(v_rsn,sizeof v_rsn);
                    if(wide)p.announceWide=false;
                    if(ht)n+=p.htElements(b+n);
                    if(mode==1||mode==2||mode==4){
                        const uint8_t country[]={7,6,'B','R',' ',uint8_t(mode==4?(five?36:6):ch),uint8_t(1),10};
                        append(country,sizeof country);
                    }
                    if(mode!=0&&mode!=11){
                        const uint8_t power[]={32,1,uint8_t(mode==2?6:1)};
                        append(power,sizeof power);
                    }
                    if(mode<=4||mode==15){
                        const uint8_t dtpc[]={150,6,0,0x40,0x96,0,uint8_t(mode==15?0:5),0};
                        append(dtpc,sizeof dtpc);
                    }
                    Ath9k::RadioDiscovery::Announcement a;
                    assert(Ath9k::RadioDiscovery::parse(b,n,uint8_t(ch),38,nowMs,a));
                    observed=a.dtpc;invalid=a.invalidPower;
                    if(mode<=4)assert(observed==10);
                    if(mode==15)assert(!observed);
                    p.receive(b,n);
                    if(mode==15){
                        // The HAL reserves power=0 for no TX. Never round a
                        // zero-dBm cap up or continue at the previous power.
                        blockedJoin(p,"family-bss-power-prohibited");
                        assert(!s.running&&!s.acking&&timerDeadlines.empty());
                    }else realign();
                    if(mode==14){
                        for(int k=0;k<3;++k){p.postRX(b,n);p.tick(103);}
                        if(s.channel==ch&&s.csaPending)p.tick(1);
                    }
                }else if(mode==5||mode==8){
                    management(p,wpa,ht,5,0);realign();
                    if(mode==5){
                        assert(s.stationPower==10&&s.profile.powerLimitTwiceDb==10);
                        management(p,wpa,ht,10,0);realign();
                    }
                }else if(mode==6){
                    management(p,wpa,ht,0,dest,0);realign();
                }else if(mode==7||mode==9){
                    management(p,wpa,ht,0,dest,4,mode==7);
                    p.beacon(wpa,ht);realign();
                }else if(mode==10){
                    management(p,wpa,ht,0,dest,0);p.tick(1);postSwitchIQ(p);
                    p.beacon(wpa,ht,false,0,false,uint8_t(last));realign();
                }
                unsigned raw=999,rate=999,bit=999;
                if(p.reply.linkUp&&s.acking&&!s.txInFlight&&!s.csaQuiet&&!s.csaPending){
                    uint8_t ethernet[1200]={};std::memcpy(ethernet,v_ap,6);
                    std::memcpy(ethernet+6,v_sta,6);ethernet[12]=8;ethernet[14]=0x45;
                    if(p.device.networkOutput(ethernet,sizeof ethernet)){
                        for(unsigned i=0;!s.txInFlight&&i<10;i++)p.tick(1);
                        for(unsigned ac=0;ac<AthFamilyTxQueues;++ac){
                            const auto &q=s.txQueues[ac];
                            if(!q.chains)continue;
                            const auto slot=ac*kTXDescriptorsPerQueue+q.head;
                            const auto *d=deviceRXBytes()+kTXDescriptor+slot*kDescriptorBytes;
                            raw=d[(s.board.enhanced?11U:2U)*4U+2U]&63U;
                            rate=familyFixtureTXRate(d);
                            bit=d[(s.board.enhanced?18U:9U)*4U]&1U;
                            assert(bool(bit)==bool(q.slots[q.head].descriptor.wideSeries&1U));
                        }
                    }
                }
                s.publish();
                const unsigned cache=s.cache.cappedPower(v_ap,s.channel,"BR",s.now(),20);
                const auto num=[&](const char *k){return unsigned(p.count(k));};
                if(mode!=15)assert(s.rxDescriptors>rx); // The stop path retires the ring before RX accounting.
                ++total;
                if(mode!=15){
                    assert(p.reply.linkUp&&s.acking&&!s.csaPending&&!s.csaResuming&&!s.csaQuiet);
                    assert(num("Ath9kFamilyAssociationSerial")==before);
                    const auto expected=mode==2?8U:mode<=4||mode==8?10U:20U;
                    assert(raw==expected&&s.stationPower==expected);
                    assert(num("Ath9kFamilyDescriptorCeilingTwiceDb")==expected);
                    assert(num("Ath9kFamilyPowerCeilingTwiceDb")==expected);
                    assert(num("Ath9kFamilyRequestedPowerTwiceDb")==20U);
                    assert(s.channel==(mode==10?last:mode==6?dest:ch));
                    assert(!s.secondary&&!bit);
                    const auto hops=mode==10?2U:mode==6?1U:0U;
                    assert(s.csaPreserved==hops&&s.csaCount==hops);
                    assert(s.preservedSequences==unsigned(hops!=0));
                    assert(s.preservedResumes==(mode==9?0U:mode==5?2U:1U));
                    assert(s.powerRestorations==unsigned(mode==5));
                    assert(s.csaCancelled==unsigned(mode==7||mode==9||mode==13||mode==14));
                }else assert(raw==999&&p.reply.phase==Ath9kRadioError);
                printf("%04x;%s;%s;%s;%d;%u;%d;%d;%d;%u;%u;%u;%u;%u;%u;%d;%d;%u;%u;%u;%u;%u;%u;%u;%u;%u;%u;%d;%u;%u;%d;%u;%u;%u\n",
                       id,five?"5":"2.4",wpa?"WPA2":"aberta",names[mode],ch,unsigned(s.channel),int(p.reply.linkUp),
                       wide?40:20,s.secondary?40:20,before,num("Ath9kFamilyAssociationSerial"),num("Ath9kFamilyChannelSwitchPreserved"),
                       num("Ath9kFamilyChannelSwitches"),num("Ath9kFamilyChannelSwitchCancelled"),num("Ath9kFamilyLocalRetunes"),
                       int(s.csaPending),int(s.csaQuiet),num("Ath9kFamilyRequestedPowerTwiceDb"),unsigned(s.profile.powerLimitTwiceDb),
                       num("Ath9kFamilyPowerCeilingTwiceDb"),num("Ath9kFamilyDescriptorCeilingTwiceDb"),raw,cache,observed,invalid,
                       unsigned(p.reply.generation-gen),unsigned(s.rxDescriptors-rx),int(p.reply.phase==Ath9kRadioError),rate,bit,int(s.csaResuming),
                       num("Ath9kFamilyPreservedResumes"),num("Ath9kFamilyPreservedSequences"),
                       num("Ath9kFamilyPowerRestorations"));
                p.stop();
            }
        }
        assert(total==732);
        for(auto id:{0x2e,0x32}){
            Peer p;p.start(id);p.connect(false,true,false,true);
            auto &s=*p.device._familyStation;
            p.announceWide=false;
            management(p,false,true,0,6,4,false);
            assert(s.forceHT20&&s.csaPending&&s.csaChannel==6&&s.csaQuiet&&!s.acking);
            assert(s.csaDeadline==s.now()+308);
            p.beacon(false,true);p.tick(1);postSwitchIQ(p);p.beacon(false,true);
            assert(!s.secondary&&p.reply.linkUp&&s.channel==1&&s.csaCancelled==1);
            management(p,false,true,5,0);p.tick(1);postSwitchIQ(p);p.beacon(false,true);
            assert(s.stationPower==10);
            s.cache.clear();
            p.beacon(false,true);
            assert(s.stationPowerReady()&&!s.csaPending&&s.profile.powerLimitTwiceDb==10);
            // An explicit update above the user's request stops at that request.
            management(p,false,true,19,0);p.tick(1);postSwitchIQ(p);p.beacon(false,true);
            assert(s.stationPower==20&&s.powerRestorations==1&&s.associationSerial==1);
            p.stop();
        }
    }
