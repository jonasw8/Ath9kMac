#include "HTAdapterFixture.hpp"
static void dispose(Ath9kPCIDevice &d){d.stopPassiveRX("fifo-test-end");d.releasePassiveRX();}
int main(){
    for(bool indirect:{false,true}){
        Ath9kPCIDevice d;auto *r=ready(d,false,indirect);
        assert(r->txFIFO.programmed&&r->txFIFO.level==8&&(mmio[T::kTXCFG/4]&0x3f7U)==0x85U);
        uint8_t ether[100]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
        // Make a two-frame immutable legacy batch. An early completion
        // reports underrun while the second descriptor is still DMA-owned.
        r->txServicing=true;for(unsigned i=0;i<2;++i)assert(d.networkOutput(ether,sizeof(ether)));r->txServicing=false;
        assert(d.serviceStationTX(nowMs)&&r->txBatchCount==2&&!r->txAggregate);
        auto *first=reinterpret_cast<T::Descriptor *>(deviceTXBytes());
        auto *last=reinterpret_cast<T::Descriptor *>(deviceTXBytes()+R::txSlotStride);
        T::Descriptor saved=*last;first->status[9]=1;first->status[1]=4;
        const auto attempts=r->rateControl.stats[r->rateControl.best].attempts;
        assert(d.serviceStationTX(++nowMs,false)&&r->txFIFO.pending==1&&r->txFIFO.level==8);
        assert(!memcmp(last,&saved,sizeof(saved))&&r->txInFlight&&r->txBatchDone==1);
        assert(r->rateControl.stats[r->rateControl.best].attempts==attempts); // no RF training on underrun
        last->status[9]=1;last->status[1]=1;mmio[0x0840/4]=mmio[0x0a00/4]=0;
        assert(d.serviceStationTX(++nowMs,false)&&!r->txInFlight&&r->txFIFO.level==9&&!r->txFIFO.pending);
        assert(r->txFIFO.underrunCompletions==1&&r->txStatusCompletions==2);
        const uint8_t learned=r->txFIFO.level;
        mmio[T::kTXCFG/4]=0x00020015;assert(d.configureStationTX()&&r->txFIFO.level==learned);
        assert((mmio[T::kTXCFG/4]&0x3f7U)==0x95U);
        const auto old=mmio[T::kTXCFG/4];
        assert(!Ath9kPCIDevice::stationWrite32(&d,T::kTXCFG,old^0x20000U));
        mmio[0x0840/4]=1;assert(!Ath9kPCIDevice::stationWrite32(&d,T::kTXCFG,0x000200a5));mmio[0x0840/4]=0;
        dispose(d);
    }
    {
        Ath9kPCIDevice d;auto *r=ready(d,true,true);authorize(d);
        r->blockAck.tx.active=true;r->blockAck.tx.window=16;
        uint8_t ether[1514]={};memcpy(ether,v_ap,6);memcpy(ether+6,v_sta,6);ether[12]=8;
        r->txServicing=true;for(unsigned i=0;i<4;++i)assert(d.networkOutput(ether,sizeof(ether)));r->txServicing=false;
        assert(d.serviceStationTX(nowMs)&&r->txAggregate&&r->txBatchCount>=2);
        const auto batch=r->txBatchCount;const auto completed=r->txCompleted;
        auto *last=reinterpret_cast<T::Descriptor *>(deviceTXBytes()+(batch-1)*R::txSlotStride);
        last->status[9]=1;last->status[1]=0x30004;mmio[0x0840/4]=mmio[0x0a00/4]=0;
        assert(d.serviceStationTX(++nowMs,false));
        assert(r->txCompleted==completed+batch&&r->txStatusCompletions==1);
        assert(r->txFIFO.underrunCompletions==1&&r->txFIFO.fifoUnderruns==1&&r->txFIFO.dataUnderruns==1&&r->txFIFO.delimiterUnderruns==1);
        assert(r->txFIFO.level==11&&r->txFIFO.adjustments==3&&!r->htRateControl.stats[0].attempts);
        d.publishPassiveRX();
        assert(numbers[static_cast<OSNumber *>(properties["Ath9kTXFIFOUnderrunCompletions"])]==1);
        dispose(d);
    }
    std::puts("Actual TX FIFO adapter: direct/indirect DMA, deferred adaptation, immutable successor, bounded register guard, once-per-aggregate counts and RF-feedback exclusion passed");
}
