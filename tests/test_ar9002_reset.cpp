#include "../Ath9kMac/Hardware/Families/AR9002/AR9002Reset.hpp"

#include <assert.h>
#include <stdint.h>
#include <string.h>

using namespace Ath9k;

static void barrier() {}

int main()
{
    using namespace AR9002Reset;
    static_assert(kRTCResetControl == 0x7000, "AR9002 PCIe RTC reset control");
    static_assert(kRTCPLLControl == 0x7014, "AR9002 PCIe PLL control");
    static_assert(kRTCStatus == 0x7044, "AR9002 PCIe RTC status");
    static_assert(kRTCForceWake == 0x704c, "AR9002 PCIe RTC wake");
    static_assert(kPll2G20 == 0x142c, "AR9287 2.4GHz PLL computation");
    static_assert(kWarmMacResetStepCount == 7, "AR9002 staged warm reset plan");
    static_assert(kWarmMacResetPlan[3].operation == Operation::DelayUs &&
                  kWarmMacResetPlan[3].timeoutUs == 100,
                  "Reset plan includes settle delay");
    static_assert(kWarmMacResetPlan[5].operation == Operation::WaitMasked &&
                  kWarmMacResetPlan[5].mask == kRTCResetMask,
                  "Reset plan includes timeout-bounded reset clear check");

    static uint32_t registers[0x8000 / sizeof(uint32_t)] = {};
    registers[kRTCStatus / 4] = kRTCStatusOn;
    registers[kRTCResetControl / 4] = 0;
    registers[kRTCReset / 4] = 1;
    registers[kRTCForceWake / 4] = 3;
    registers[kHostReset / 4] = 0;
    registers[kRTCPLLControl / 4] = kPll2G20;

    ReadOnlyMMIO mmio;
    mmio.attach(registers, sizeof(registers), barrier);
    const SiliconRevision ar9287 = decodeSREV(0x001812ff);
    assert(isAR9287(ar9287));
    Survey survey;
    uint32_t original[sizeof(registers) / sizeof(uint32_t)] = {};
    memcpy(original, registers, sizeof(registers));
    assert(inspect(mmio, ar9287, survey) == SurveyStatus::RTCAwake);
    assert(survey.statusRead && survey.registersRead && survey.pllMatchesDefault2G);
    assert(survey.rtcStatus == kRTCStatusOn && survey.rtcReset == 1);
    assert(survey.forceWake == 3 && survey.pllControl == 0x142c);
    assert(strcmp(rtcStateName(survey.rtcStatus), "on") == 0);
    assert(strcmp(surveyStatusName(SurveyStatus::RTCAwake), "rtc-awake-read-only") == 0);
    assert(memcmp(original, registers, sizeof(registers)) == 0); // no writes

    registers[kRTCPLLControl / 4] = 0;
    assert(inspect(mmio, ar9287, survey) == SurveyStatus::RTCAwake);
    assert(survey.registersRead && !survey.pllMatchesDefault2G);

    registers[kRTCResetControl / 4] = 1;
    assert(inspect(mmio, ar9287, survey) == SurveyStatus::ResetActive);
    assert(survey.registersRead && survey.resetControl == 1);
    registers[kRTCResetControl / 4] = 0;

    registers[kRTCStatus / 4] = kRTCStatusSleep;
    assert(inspect(mmio, ar9287, survey) == SurveyStatus::RTCNotAwake);
    assert(survey.statusRead && !survey.registersRead);
    assert(strcmp(rtcStateName(survey.rtcStatus), "sleep") == 0);

    registers[kRTCStatus / 4] = kRTCStatusShutdown;
    assert(inspect(mmio, ar9287, survey) == SurveyStatus::RTCNotAwake);
    assert(strcmp(rtcStateName(survey.rtcStatus), "shutdown") == 0);
    registers[kRTCStatus / 4] = kRTCStatusWakeup;
    assert(inspect(mmio, ar9287, survey) == SurveyStatus::RTCNotAwake);
    assert(strcmp(rtcStateName(survey.rtcStatus), "wakeup") == 0);
    registers[kRTCStatus / 4] = 0;
    assert(inspect(mmio, ar9287, survey) == SurveyStatus::RTCNotAwake);
    assert(strcmp(rtcStateName(survey.rtcStatus), "unknown") == 0);

    registers[kRTCStatus / 4] = 0xffffffffU;
    assert(inspect(mmio, ar9287, survey) == SurveyStatus::Unresponsive);
    assert(survey.statusRead && !survey.registersRead);

    registers[kRTCStatus / 4] = kRTCStatusOn;
    registers[kRTCForceWake / 4] = 0xffffffffU;
    assert(inspect(mmio, ar9287, survey) == SurveyStatus::Unresponsive);
    assert(survey.statusRead && !survey.registersRead);
    registers[kRTCForceWake / 4] = 3;

    const SiliconRevision ar9280 = decodeSREV(0x000012ff);
    assert(!isAR9287(ar9280));
    assert(inspect(mmio, ar9280, survey) == SurveyStatus::UnsupportedSilicon);
    assert(!survey.statusRead);

    mmio.attach(registers, kRTCStatus + sizeof(uint32_t), barrier);
    assert(inspect(mmio, ar9287, survey) == SurveyStatus::ReadUnavailable);
    assert(survey.statusRead && !survey.registersRead);
    mmio.detach();
    assert(inspect(mmio, ar9287, survey) == SurveyStatus::ReadUnavailable);
    assert(!survey.statusRead);
}
