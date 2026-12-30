#pragma once
#include "StationAdapterFixture.hpp"
#include <memory>
[[maybe_unused]] static Ath9kControlRequest request(){Ath9kControlRequest q={};q.version=1;q.size=sizeof(q);return q;}
[[maybe_unused]] static Ath9kControlReply *reply=nullptr;
[[maybe_unused]] static IOReturn call(Ath9kPCIDevice &d,unsigned s,Ath9kControlRequest q=request()){return d.controlRequest(s,q,*reply);}
[[maybe_unused]] static void setup(Ath9kPCIDevice &d){prepare(d);memcpy(d._macAddress,v_sta,6);
 d._boardCalibration.regulatoryDomain[0]=0x809c;
 for(unsigned i=0;i<3;++i)d._boardCalibration.ctl[i].index=uint8_t(0x30U|((i==0)?1U:(i==1)?2U:5U));
 d._integratedRunning=d._integratedAsyncPending=false;d._iqIntegratedReport=I::Report();
 mmio[0x981c/4]=0;mmio[0x7044/4]=2;mmio[0x4020/4]=0x1802ff;
 emulateAGC=emulateNF=true;
 assert(d.initializeControl()&&d.preparePassiveRX()&&d.prepareStationTXMemory());
 assert(d.initializeDevicePower());assert(d.networkEnable(true));
 auto q=request();q.country[0]='B';q.country[1]='R';assert(call(d,Ath9kSetCountry,q)==0);
 assert(reply->rxChannelMask==0x1fff&&reply->txChannelMask==0x1fff&&!reply->linkUp);
}
[[maybe_unused]] static void step(Ath9kPCIDevice &d){nowMs+=20;if(d._integratedAsyncPending||d._resetReinitPending||d.passiveRXActive())d.continueIntegratedIQ();d.controlTick();}
[[maybe_unused]] static void dispose(Ath9kPCIDevice &d){d.stopControl();d.stopIntegratedIQAction(&d,nullptr,nullptr,nullptr,nullptr);d.releasePassiveRX();d.releaseControl();d.stopDevicePower();assert(!dmaBytes&&!txTestBytes);}
[[maybe_unused]] static Ath9kControlRequest profile(){auto q=request();q.flags=3;q.channel=13;q.security=Ath9kWPA2PSK;q.powerLimitTwiceDb=20;
 q.country[0]='B';q.country[1]='R';q.ssidLength=3;memcpy(q.ssid,"AP1",3);memcpy(q.bssid,v_ap,6);memcpy(q.pmk,v_pmk,32);return q;}
[[maybe_unused]] static R *live(Ath9kPCIDevice &d){setup(d);assert(call(d,Ath9kConnect,profile())==0);
 for(unsigned i=0;i<400&&!d._passiveRX->active;++i)step(d);
 auto *r=d._passiveRX;assert(r->active);
 d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;r->iqStarted=true;r->nextIQMs=nowMs+1200000;
 assert(d.configureStationTX());r->station.phase=W::Phase::Associated;r->station.aid=3;r->station.lastBeacon=nowMs;
 r->security->authorized=true;d.stationLinkUpdate();step(d);assert(r->stationLink&&d._control->phase==Ath9kConnected);return r;
}
[[maybe_unused]] static size_t advertisement(uint8_t *p,unsigned ch,const uint8_t *bssid,unsigned next=0){
 memset(p,0,128);p[0]=0x80;p[34]=0x11;p[32]=100;memcpy(p+10,bssid,6);memcpy(p+16,bssid,6);
 const uint8_t ie[]={0,3,'A','P','1',3,1,uint8_t(ch),48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
 memcpy(p+36,ie,sizeof(ie));size_t n=36+sizeof(ie);
 if(next){p[n++]=37;p[n++]=3;p[n++]=1;p[n++]=uint8_t(next);p[n++]=0;}return n;
}
