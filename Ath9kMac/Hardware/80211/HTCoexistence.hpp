#pragma once
#include "ChannelSpec.hpp"
#include "Station.hpp"

namespace Ath9k { namespace HTCoexistence {
struct State {
    uint16_t intolerantChannels=0;
    uint64_t restrictedUntil=0,nextReport=0,nextScan=0;
    uint16_t scanIntervalSeconds=300;
    bool reportPending=false;

    bool restricted(uint64_t now)const{return now<restrictedUntil;}

    bool beacon(const uint8_t *p,size_t n,uint8_t tuned,const ChannelSpec &home,uint64_t now,bool homeBSS=false){
        if(!p||n<36||!home.wide()||tuned<1||tuned>13||!Station::equal(p+16,p+10,6))return false;
        bool intolerant=false,coexist=false,ht=false,operation=false;
        uint16_t interval=scanIntervalSeconds;
        int secondary=0;
        for(size_t at=36;at<n;){
            if(n-at<2)return false;
            const auto id=p[at++],len=p[at++];
            if(len>n-at)return false;
            if(id==3&&(len!=1||p[at]!=tuned))return false;
            if(id==45){
                if(len!=26||ht)return false;
                ht=true;intolerant=(Station::le16(p+at)&0x4000U)!=0;
            }
            if(id==61){
                if(len!=22||operation||p[at]!=tuned)return false;
                operation=true;
                const unsigned offset=p[at+1]&3U;
                if(offset==2)return false;
                if(p[at+1]&4U)secondary=offset==1?1:offset==3?-1:0;
            }
            if(id==72){if(len!=1)return false;coexist|=(p[at]&6U)!=0;}
            if(id==74){
                if(len!=14)return false;
                const auto value=Station::le16(p+at+4);
                if(homeBSS&&value>=10&&value<=900)interval=value;
            }
            at+=len;
        }
        const ChannelSpec observed{tuned,int8_t(secondary)};
        if(!observed.valid())return false;
        scanIntervalSeconds=interval;
        const int center=home.centerMHz();
        const auto affected=[center](int mhz){return mhz>=center-25&&mhz<=center+25;};
        const bool primaryAffected=affected(observed.controlMHz());
        const bool overlapping20=primaryAffected&&tuned!=home.primary&&(!ht||(operation&&!secondary));
        const bool conflicting40=observed.wide()&&(primaryAffected||affected(observed.extensionMHz()))&&
                                 (tuned!=home.primary||secondary!=home.secondary);
        if(!((intolerant||coexist)&&primaryAffected)&&!overlapping20&&!conflicting40)return false;
        if(!restricted(now))intolerantChannels=0;
        intolerantChannels|=uint16_t(1U<<(tuned-1));restrictedUntil=now+1800000;reportPending=true;
        return true;
    }

    bool action(const uint8_t *p,size_t n,uint64_t now){
        if(!p||n<29||p[24]!=4||p[25]!=0)return false;
        bool seen=false,request=false,restrictWidth=false;
        uint16_t channels=0;
        for(size_t at=26;at<n;){
            if(n-at<2)return false;
            const auto id=p[at++],len=p[at++];
            if(len>n-at)return false;
            if(id==72){
                if(seen||len!=1)return false;
                seen=true;request=(p[at]&1U)!=0;restrictWidth=(p[at]&6U)!=0;
            }
            if(id==73){
                if(len<2)return false;
                if(p[at]>=81&&p[at]<=84)for(unsigned i=1;i<len;++i){
                    if(p[at+i]<1||p[at+i]>13)return false;
                    channels|=uint16_t(1U<<(p[at+i]-1));
                }
            }
            at+=len;
        }
        if(!seen)return false;
        if(!restricted(now))intolerantChannels=0;
        if(restrictWidth)restrictedUntil=now+1800000;
        intolerantChannels|=channels;reportPending|=request||restrictWidth;
        return true;
    }

    size_t report(uint8_t *p,size_t capacity,uint64_t now){
        if(!p||!reportPending||now<nextReport||capacity<22)return 0;
        if(!restricted(now))intolerantChannels=0;
        size_t at=0;p[at++]=4;p[at++]=0;p[at++]=72;p[at++]=1;p[at++]=restricted(now)?4:0;
        if(intolerantChannels){
            p[at++]=73;const size_t length=at++;p[at++]=81;
            for(unsigned ch=1;ch<=13;++ch)if(intolerantChannels&(1U<<(ch-1)))p[at++]=uint8_t(ch);
            p[length]=uint8_t(at-length-1);
        }
        reportPending=false;nextReport=now+1000;return at;
    }
};
} }
