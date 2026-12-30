#pragma once
#include "../../IOKitShims.hpp"
struct IOPMPowerState {unsigned long version,capabilityFlags,outputPowerCharacter,inputPowerRequirement,staticPower,stateOrder,powerToAttain,timeToAttain,settleUpTime,timeToLower,settleDownTime,powerDomainBudget;};
