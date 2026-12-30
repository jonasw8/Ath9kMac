#pragma once
#include "../../Shared/Ath9kAdvancedABI.h"
#include "../Hardware/RX/AR9002LegacyRX.hpp"

#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/pci/IOPCIDevice.h>
#include "../Core/ChipCatalog.hpp"
#include "../Hardware/Common/ReadOnlyMMIO.hpp"
#include "../Hardware/Common/SiliconRevision.hpp"
#include "../Hardware/Families/AR9002/AR9287INIModeWrite.hpp"
#include "../Hardware/Families/AR9002/AR9287ChainmaskTest.hpp"
#include "../Hardware/Families/AR9002/AR9287INIBulkPlan.hpp"
#include "../Hardware/Families/AR9002/AR9287FullBringup.hpp"
#include "../Hardware/Ath9kHAL.hpp"
#include "../Hardware/EEPROM/AR9287Calibration.hpp"
#include "../Hardware/Families/AR9002/AR9287IntegratedINI.hpp"
#include "../Hardware/Common/HardwareLifecycle.hpp"
#include "Ath9kNetworkSink.hpp"

struct Ath9kPassiveRXResources;
namespace Ath9k { namespace RXReorder {struct CryptoTag;} }
struct Ath9kAdvancedState;
class IOInterruptEventSource;
class IONotifier;
class Ath9kEthernetController;
class IOUserClient;
class Ath9kUserClient;
class Ath9kFamilyStation;
struct Ath9kControlState;
struct Ath9kControlRequest;
struct Ath9kControlReply;
struct Ath9kChannelPlan;
class Ath9kPCIDevice : public IOService {
    OSDeclareDefaultStructors(Ath9kPCIDevice)

public:
    IOService *probe(IOService *provider, SInt32 *score) override;
    void free() override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    IOReturn setPowerState(unsigned long, IOService *) override;
    IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) override;
    IOReturn controlRequest(uint32_t, const Ath9kControlRequest &, Ath9kControlReply &);
    IOWorkLoop *networkWorkLoop() const { return _iqWorkLoop; }
    bool networkMAC(uint8_t mac[6]) const;
    UInt64 networkNominalBitsPerSecond() const;
    bool networkEnable(bool enabled);
    bool networkOutput(const uint8_t *,size_t);
    IOReturn networkOutputStatus(const uint8_t *,size_t);
    void networkSink(const Ath9kNetworkSink &);

private:
    friend class Ath9kUserClient;
    friend class Ath9kFamilyStation;
    IOService *probeReadOnly(IOService *provider, SInt32 *score);
    IOService *_readOnlyCandidate = nullptr;
    bool startFamilyStation();
    void stopFamilyStation();
    IOReturn familyRequest(uint32_t,void *,void *);
    IOReturn familyAdvancedRequest(void *,void *,void *);
    IOReturn familyLinkInfo(Ath9kLinkInfo &) const;
    void familyChannelPlan(Ath9kChannelPlan &) const;
    static IOReturn channelPlanAction(OSObject *,void *,void *,void *,void *);
    IOReturn familyNetwork(void *,void *,void *);
    void familyPower(bool);
    bool configurePCIePower(bool sleep);
    bool initializeDevicePower();
    void stopDevicePower();
    static IOReturn devicePowerAction(OSObject *, void *, void *, void *, void *);
    bool initializeControl();
    void stopControl();
    void releaseControl();
    bool prepareStationTXMemory();
    bool applyControlStation(bool reuseScan=false);
    bool scanRadioReusable(uint64_t);
    void refreshControlChannels(unsigned requested);
    bool controlRetune(uint8_t channel, bool station);
    void controlTick();
    bool controlSwitchAction(const uint8_t *,size_t,bool);
    void controlObserve(const uint8_t *, size_t, int, uint64_t);
    void controlPowerSuspend();
    void controlPowerResume();
    bool armControlTimer(unsigned ms=20);
    enum class PassiveStopMode : uint8_t { Quarantine, ControlRetune, ControlIdle, PowerSuspend, RuntimeTXFailure };
    void controlFailure(const char *, PassiveStopMode mode=PassiveStopMode::Quarantine);
    void controlInitialConnectionFailure(const char *);
    static void controlTimerCallback(OSObject *, IOTimerEventSource *);
    static IOReturn controlAction(OSObject *, void *, void *, void *, void *);
    static IOReturn linkInfoAction(OSObject *, void *, void *, void *, void *);
    bool preparePassiveRX();
    bool prepareStationTX();
    bool configureStationTX();
    bool resumeOperationalRX();
    bool resetOperationalHardware(uint32_t &srev,bool verifyDMA);
    bool completeOperationalReset(uint32_t srev);
    bool verifyOperationalIdle();
    bool recoverRXDMA(bool allowCleanStop=false, PassiveStopMode mode=PassiveStopMode::Quarantine);
    void requestRuntimeRecovery(const char *reason);
    void failDMAReset(const char *reason);
    bool loadPeriodicNF();
    bool applyTemperatureCompensation();
    static bool resumeRead32(void *,uint32_t,uint32_t *);
    static bool resumeWrite32(void *,uint32_t,uint32_t);
    static IOReturn resumePowerAction(OSObject *,void *,void *,void *,void *);
    bool serviceStationTX(uint64_t now,bool submit=true,unsigned source=0);
    static void stationTXTimerCallback(OSObject *,IOTimerEventSource *);
    bool armStationTXTimer();
    void cancelStationTXTimer();
    void recordStationTXBatchCompletion();
    bool stopStationTX(bool quarantine=true);
    bool setStationACKPolicy(bool enabled);
    void discardStationTXBatch();
    void publishStationTXFailure(const char *,unsigned slot=~0U);
    bool enqueueStationFrame(const uint8_t *,size_t,bool management);
    bool receiveStationData(const uint8_t *,size_t,bool hardwarePadding=false,const Ath9k::RXReorder::CryptoTag *tag=nullptr);
    bool receiveHTManagement(const uint8_t *,size_t);
    bool receiveHTControl(const uint8_t *,size_t);
    bool receiveOrderedStationData(const uint8_t *,size_t,const Ath9k::RXReorder::CryptoTag *tag=nullptr);
    static void deliverTaggedStationData(void *,const uint8_t *,size_t,const Ath9k::RXReorder::CryptoTag &);
    bool beginHardwareKeyUpdate();
    bool finishHardwareKeyUpdate();
    bool programHardwareRXKeys();
    static void deliverOrderedStationData(void *,const uint8_t *,size_t);
    bool enqueueStationControl(const uint8_t *,size_t);
    bool harvestStationAggregate(uint64_t);
    void reportStationTKIPFailure(uint64_t now);
    bool processEAPOL(const uint8_t *,size_t);
    bool failStationSecurity(const char *);
    static void deliverStationEthernet(void *,const uint8_t *,size_t);
    void stationLinkUpdate();
    bool createNetworkInterface();
    void releaseNetworkInterface();
    static IOReturn networkAction(OSObject *,void *,void *,void *,void *);
    static bool stationWrite32(void *,uint32_t,uint32_t);
    static bool aniWrite32(void *,uint32_t,uint32_t);
    bool quiescePassiveRXAfterIRQ();
    bool passiveRXPrepared() const;
    bool passiveRXActive() const;
    bool stationTXOperational() const;
    bool startPassiveRX();
    void servicePassiveRX(bool fromInterrupt);
    void drainPassiveRX(unsigned budget,uint64_t deadlineMs=0);
    bool replenishPassiveRX(uint32_t completed);
    bool nextPassiveRXDone();
    bool readRXDescriptor(uint32_t,Ath9k::AR9002LegacyRX::DMADescriptor &);
    bool watchRXProgress(uint64_t now,bool progressed,bool timer);
    bool kickPassiveRX();
    bool recyclePassiveRX(bool refreshNF);
    bool maintainPassiveRX(uint64_t now,bool timer);
    void stopPassiveRX(const char *reason, PassiveStopMode mode=PassiveStopMode::Quarantine);
    void releasePassiveRX();
    void publishPassiveRX();
    void publishStationPeerLoss(uint64_t);
    static void passiveRXInterrupt(OSObject *, IOInterruptEventSource *, int);
    static bool passiveRead32(void *, uint32_t, uint32_t *);
    static bool passiveWrite32(void *, uint32_t, uint32_t);
    static bool passiveBusMaster(void *, bool);
    static bool passiveCalWrite32(void *, uint32_t, uint32_t);
    static bool passiveNFWrite32(void *, uint32_t, uint32_t);
    static IOReturn passivePowerNotice(void *, void *, UInt32, IOService *, void *, vm_size_t);
    static IOReturn passivePowerAction(OSObject *, void *, void *, void *, void *);
    void quiesceForPower();
    bool wakeStationRadio();
    void sleepStationRadio();
    bool serviceStationPowerSave(uint64_t now);
    bool prepareStationAMSDU();
    bool prepareHardwareCCMP();
    static IOReturn advancedAction(OSObject *,void *,void *,void *,void *);
    void advancedEvent(unsigned,const uint8_t *,size_t,int=0,uint32_t=0,uint64_t=0);
    void invalidateExternalAssociation(uint16_t reason=4,const uint8_t *frame=nullptr,size_t length=0,
                                       const char *source="driver");
    void beginVoluntaryDisconnect(uint16_t reason);
    void finishDisconnectTX(const char *status);
    void advancedTick(uint64_t);
    void finishControlScan(Ath9kScanResult,const char *);
    void cancelControlScan();
    void publishAdvancedScanCompletion();
    IOReturn startAdvancedScan(bool,const uint8_t *,size_t,uint16_t);
    void resumeAdvancedScan();
    bool startBackgroundScan(bool active=false,const uint8_t *ssid=nullptr,size_t length=0,uint16_t channels=0);
    bool startExternalChannelSwitch(uint8_t channel);
    int fastBackgroundChannel(uint8_t channel);
    bool serviceBackgroundScan(uint64_t now);
    void abortBackgroundScan(Ath9kScanResult=Ath9kScanFailed,const char *reason="background-scan-stopped");
    void backgroundTXComplete(bool enter,bool ack);
    void advancedSnapshot(Ath9kAdvancedReply &);
    void releaseAdvancedClient(void *);
    bool advancedManagement(const uint8_t *,size_t,const Ath9k::RXReorder::CryptoTag *tag=nullptr);
    bool advancedEAPOL(const uint8_t *,size_t);

    static bool keyCacheWrite32(void *,uint32_t,uint32_t);
    static bool stationPowerRead32(void *,uint32_t,uint32_t *);
    static bool stationPowerWrite32(void *,uint32_t,uint32_t);
    void inspectBAR0();
    void inspectAR9287EEPROM();
    bool inspectAR9002RXBaseline(bool rtcPowered);
    static bool rxSurveyRead32(void *owner, uint32_t offset, uint32_t *value);
    void inspectAR9002Reset(const Ath9k::SiliconRevision &silicon);
    void maybeTestPowerOn(const Ath9k::SiliconRevision &silicon);
    void publishAR9287StageStatus();
    void maybeRunIntegratedINI(const Ath9k::SiliconRevision &silicon);
    void runIntegratedINI(const Ath9k::SiliconRevision &silicon);
    static IOReturn beginIntegratedINIAction(OSObject *, void *, void *, void *, void *);
    static uint64_t integratedNowMs(void *);
    void publishIntegratedINIReport(const Ath9k::AR9287IntegratedINI::Report &report);
    static void iqTimerCallback(OSObject *owner, IOTimerEventSource *sender);
    void continueIntegratedIQ();
    void stopIntegratedIQ();
    static IOReturn stopIntegratedIQAction(OSObject *owner, void *, void *, void *, void *);
    static bool integratedRead32(void *, uint32_t, uint32_t *);
    static bool integratedWrite32(void *, uint32_t, uint32_t);
    void maybeTestWarmReset(const Ath9k::SiliconRevision &silicon);
    void maybeTestPLL(const Ath9k::SiliconRevision &silicon);
    void inspectAR9287PHY(const Ath9k::SiliconRevision &silicon);
    void inspectAR9287INITables(const Ath9k::SiliconRevision &silicon,
                               uint8_t txMask, uint8_t rxMask);
    void maybeTestPHYWrite(const Ath9k::SiliconRevision &silicon,
                           uint8_t txMask, uint8_t rxMask);
    void maybeTestADDAC(const Ath9k::SiliconRevision &silicon,
                        uint8_t txMask, uint8_t rxMask);
    void maybeTestINIMode(const Ath9k::SiliconRevision &silicon,
                          uint8_t txMask, uint8_t rxMask);
    void maybeTestINIExtended(const Ath9k::SiliconRevision &silicon,
                              uint8_t txMask, uint8_t rxMask);
    void maybeTestINIDigital(const Ath9k::SiliconRevision &silicon,
                             uint8_t txMask, uint8_t rxMask);
    void maybeTestChainmask(const Ath9k::SiliconRevision &silicon,
                            uint8_t txMask, uint8_t rxMask);
    void inspectAR9287Bringup(const Ath9k::SiliconRevision &silicon,
                              uint8_t txMask, uint8_t rxMask,
                              const Ath9k::AR9287INIBulkPlan::Report &bulk);
    void maybeRunFullBringup(const Ath9k::SiliconRevision &silicon,
                            uint8_t txMask, uint8_t rxMask,
                            const Ath9k::AR9287INIBulkPlan::Report &bulk);
    bool fullBringupEnabled();
    static bool fullRead32(void *owner, uint32_t offset, uint32_t *value);
    static bool fullArm(void *owner, size_t count);
    static bool fullWrite32(void *owner, uint32_t offset, uint32_t value);
    static bool fullRestore32(void *owner, uint32_t offset, uint32_t value);
    void releasePowerOn();
    static bool powerRead32(void *owner, uint32_t offset, uint32_t *value);
    static bool powerWrite32(void *owner, uint32_t offset, uint32_t value);
    static bool pllArmRestore(void *owner, uint32_t pll, uint32_t clock);
    static bool pllRestore32(void *owner, uint32_t offset, uint32_t value);
    static bool phyRead32(void *owner, uint32_t offset, uint32_t *value);
    static bool phyWrite32(void *owner, uint32_t offset, uint32_t value);
    static bool phyArmRestore(void *owner, uint32_t original);
    static bool phyRestore32(void *owner, uint32_t offset, uint32_t original);
    static bool addacRead32(void *owner, uint32_t offset, uint32_t *value);
    static bool addacWrite32(void *owner, uint32_t offset, uint32_t value);
    static bool addacArmRestore(void *owner, uint32_t phy, uint32_t selector);
    static bool addacRestore32(void *owner, uint32_t offset, uint32_t value);
    static bool iniModeRead32(void *owner, uint32_t offset, uint32_t *value);
    static bool iniModeWrite32(void *owner, uint32_t offset, uint32_t value);
    static bool iniModeArmRestore(void *owner, const uint32_t *values, size_t count);
    static bool iniModeRestore32(void *owner, uint32_t offset, uint32_t value);
    static bool chainRead32(void *owner, uint32_t offset, uint32_t *value);
    static bool chainWrite32(void *owner, uint32_t offset, uint32_t value);
    static bool chainArmRestore(void *owner, const uint32_t *values, size_t count);
    static bool chainRestore32(void *owner, uint32_t offset, uint32_t value);
    static void powerDelay(void *owner, uint32_t microseconds);
    void unmapBAR0();
    void releasePCI();

    Ath9k::AR9287Calibration::Decoded _boardCalibration;
    Ath9kPassiveRXResources *_passiveRX = nullptr;
    IONotifier *_passivePowerNotifier = nullptr;
    bool _passivePowerBlocked = false;
    bool _systemSleeping = false;
    bool _devicePowerOn = true;
    bool _devicePMRegistered = false;
    bool _serviceStopping = false;
    uint32_t _devicePowerTransitions = 0;
    Ath9kAdvancedState *_advanced=nullptr;
    Ath9kControlState *_control = nullptr;
    Ath9kFamilyStation *_familyStation = nullptr;
    // Countermeasures survive a station reset, channel visit or reconnect.
    uint64_t _tkipGroupRX=0,_tkipMICFailures=0,_tkipReportsQueued=0;
    uint64_t _lastTKIPMICFailure=0,_tkipBlockedUntil=0;
    bool _tkipFailureSeen=false;
    uint32_t _resetGeneration = 1;
    uint8_t _macAddress[6] = {};
    bool _networkEnabled = false;
    bool _operationalRecoverable = false;
    bool _resumeResetAuthorized = false;
    bool _dmaResetAuthorized = false;
    bool _resetReinitPending = false;
    uint32_t _pendingResetSREV = 0;
    bool _recoveryPending = false;
    uint32_t _recoveryAttempts = 0;
    Ath9kNetworkSink _networkSink;
    Ath9kEthernetController *_networkController = nullptr;
    bool _boardCalibrationValid = false;
    bool _integratedRunning = false;
    bool _integratedAsyncPending = false;
    bool _integratedAttempted = false;
    uint32_t _integratedPublishedElapsedMs = 0;
    IOWorkLoop *_iqWorkLoop = nullptr;
    IOTimerEventSource *_iqTimer = nullptr;
    Ath9k::AR9287IntegratedINI::Report _iqIntegratedReport;
    bool _integratedPHYAuthorized = false;
    bool _integratedCalAuthorized = false;
    IOPCIDevice *_pci = nullptr;
    IOMemoryMap *_bar0Map = nullptr;
    IOMemoryMap *_powerMap = nullptr;
    Ath9k::ReadOnlyMMIO _registers;
    bool _powerOnTouched = false;
    bool _initialRTCAwake = false;
    bool _pllRestoreArmed = false;
    uint32_t _pllPreviousControl = 0;
    uint32_t _pllPreviousClock = 0;
    bool _phyRestoreArmed = false;
    uint32_t _phyPreviousValue = 0;
    bool _addacRestoreArmed = false;
    uint32_t _addacPreviousPHY = 0;
    uint32_t _addacPreviousSelector = 0;
    bool _iniModeRestoreArmed = false;
    size_t _iniModeRestoreCount = 0;
    uint32_t _iniModePrevious[Ath9k::AR9287INIModeWrite::kSampleCount] = {};
    bool _chainRestoreArmed = false;
    uint32_t _chainPrevious[Ath9k::AR9287ChainmaskTest::kRegisterCount] = {};
    Ath9k::AR9287FullBringup::JournalEntry *_fullJournal = nullptr;
    size_t _fullJournalCount = 0;
    bool _fullTransactionRunning = false;
    bool _fullSurveyEnabled = false;
    // Sticky for the lifetime of this PCI service: unsafe/unverifiable
    // analog snapshots invalidate further experimental write permission.
    bool _recoveryUncertain = false;
    Ath9k::HardwareLifecycle _hardwareLifecycle;
    bool _phyProbeWriteAuthorized = false;
    bool _providerOpened = false;
    bool _restorePCIMemory = false;
    bool _previousPCIMemoryEnable = false;
    const Ath9k::ChipProfile *_chip = nullptr;
};
