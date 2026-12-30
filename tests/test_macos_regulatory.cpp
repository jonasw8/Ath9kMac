#include "StationAdapterFixture.hpp"
int main(){
    {
        Ath9kPCIDevice d;auto *r=ready(d);
        assert(r->regulatory.result==Ath9k::Regulatory::Result::Ready&&r->regulatory.cfgCTL==0x10);
        d.stopPassiveRX("regulatory-default");d.releasePassiveRX();
    }
    for(const char *country:{"BR","US","ZZ"}){
        Ath9kPCIDevice d;prepare(d);
        d._boardCalibration.regulatoryDomain[0]=0x809c; // same country code as physical AR9287
        // Synthetic board: add the corresponding ETSI modes explicitly.
        for(unsigned i=0;i<3;++i)d._boardCalibration.ctl[i].index=uint8_t(0x30U|((i==0)?1U:(i==1)?2U:5U));
        d.setProperty("Ath9kStationCountry",country);
        d.setProperty("Ath9kAR9287DiagnosticChannel",UInt64(13),32);
        d.setProperty("Ath9kStationPowerLimitTwiceDb",UInt64(20),32);
        d.setProperty("Ath9kExperimentalAR9287Station",true);
        d.setProperty("Ath9kStationSSID","AP1");d.setProperty("Ath9kStationBSSID","02:11:22:33:44:55");
        memcpy(d._macAddress,v_sta,6);
        if(std::strcmp(country,"BR")){
            assert(!d.preparePassiveRX()&&!(pciCommand&4U));
            const auto *status=static_cast<const OSString *>(properties["Ath9kStationRegulatoryStatus"]);
            assert(strings[status]==(std::strcmp(country,"US")?"unknown-country":"channel-outside-country-or-eeprom"));
        }else{
            assert(d.preparePassiveRX());auto *r=d._passiveRX;
            assert(r->station.config.channel==13&&r->regulatory.txMask==0x1fff);
            d._iqIntegratedReport.channelFrequencyMHz=2472;
            assert(d.networkEnable(true)&&d.startPassiveRX());
            emulateNF=true;d._iqIntegratedReport.iqValid=d._iqIntegratedReport.asyncIQ.report.iqValid=true;
            r->iqStarted=true;d.servicePassiveRX(false);
            assert(r->stationConfigured&&r->regulatory.cfgCTL==0x30&&r->regulatory.powerLimit==20);
            d.setProperty("Ath9kStationCountry","US");
            assert(!d.configureStationTX()); // Country change cannot bypass live TX gate.
        }
        d.stopPassiveRX("regulatory-end");d.releasePassiveRX();
    }
    std::puts("Actual regulatory adapter: default/FCC, CN EEPROM + BR channel13/ETSI, unsupported country/channel rejected before BME and live revalidation passed");
}
