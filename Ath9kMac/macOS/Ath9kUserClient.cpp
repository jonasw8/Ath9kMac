#include "Ath9kUserClient.hpp"
#include "Ath9kPCIDevice.hpp"
#include "../../Shared/Ath9kControlABI.h"
#include "../../Shared/Ath9kAdvancedABI.h"
#include "../Hardware/80211/WPA2Security.hpp"
#include <IOKit/IOLib.h>
#include <kern/task.h>
#include <libkern/libkern.h>

#define super IOUserClient
OSDefineMetaClassAndStructors(Ath9kUserClient,IOUserClient)
bool Ath9kUserClient::authorized(task_t task){
    return task&&(clientHasPrivilege(task,kIOClientPrivilegeAdministrator)==kIOReturnSuccess||
        (clientHasPrivilege(task,kIOClientPrivilegeLocalUser)==kIOReturnSuccess&&
         clientHasPrivilege(task,kIOClientPrivilegeForeground)==kIOReturnSuccess));
}
bool Ath9kUserClient::initWithTask(task_t task,void *token,UInt32 type){
    if(type!=ATH9K_CONTROL_TYPE||!authorized(task)||!super::initWithTask(task,token,type))return false;
    _task=task;return true;
}
bool Ath9kUserClient::start(IOService *provider){
    auto *d=OSDynamicCast(Ath9kPCIDevice,provider);
    if(!d||d->_serviceStopping||(!d->_control&&!d->_familyStation)||!d->_iqWorkLoop||!super::start(provider))return false;
    _device=d;_device->retain();_loop=d->_iqWorkLoop;_loop->retain();return true;
}
IOReturn Ath9kUserClient::clientClose(){if(_device)_device->releaseAdvancedClient(this);terminate();return kIOReturnSuccess;}
void Ath9kUserClient::free(){
    if(_device)_device->releaseAdvancedClient(this);
    if(_loop){_loop->release();_loop=nullptr;}
    if(_device){_device->release();_device=nullptr;}
    _task=nullptr;super::free();
}
IOReturn Ath9kUserClient::externalMethod(uint32_t selector,IOExternalMethodArguments *a,
    IOExternalMethodDispatch *,OSObject *,void *){
    if(current_task()!=_task||!authorized(_task))return kIOReturnNotPrivileged;
    if(!_device||!_loop)return kIOReturnNotAttached;
    if(selector==ATH9K_LINK_INFO_SELECTOR){
        if(!a||a->scalarInputCount||a->scalarOutputCount||a->asyncReferenceCount||
           a->structureInputDescriptor||a->structureOutputDescriptor||a->structureInputSize||
           !a->structureOutput||a->structureOutputSize!=sizeof(Ath9kLinkInfo))return kIOReturnBadArgument;
        Ath9kLinkInfo info={};
        const auto result=_loop->runAction(Ath9kPCIDevice::linkInfoAction,_device,&info);
        bzero(a->structureOutput,sizeof(info));
        if(result==kIOReturnSuccess)memcpy(a->structureOutput,&info,sizeof(info));
        a->structureOutputSize=sizeof(info);
        return result;
    }
    if(selector==ATH9K_CHANNEL_PLAN_SELECTOR){
        if(!a||a->scalarInputCount||a->scalarOutputCount||a->asyncReferenceCount||
           a->structureInputDescriptor||a->structureOutputDescriptor||a->structureInputSize||
           !a->structureOutput||a->structureOutputSize!=sizeof(Ath9kChannelPlan))return kIOReturnBadArgument;
        Ath9kChannelPlan plan={};
        const auto result=_loop->runAction(Ath9kPCIDevice::channelPlanAction,_device,&plan);
        bzero(a->structureOutput,sizeof(plan));
        if(result==kIOReturnSuccess)memcpy(a->structureOutput,&plan,sizeof(plan));
        a->structureOutputSize=sizeof(plan);
        return result;
    }
    if(selector==ATH9K_ADVANCED_SELECTOR){
        if(!a||a->scalarInputCount||a->scalarOutputCount||a->asyncReferenceCount||
           a->structureInputDescriptor||a->structureOutputDescriptor||!a->structureInput||!a->structureOutput||
           a->structureInputSize!=sizeof(Ath9kAdvancedRequest)||a->structureOutputSize!=sizeof(Ath9kAdvancedReply))return kIOReturnBadArgument;
        struct AdvancedWorkspace {Ath9kAdvancedRequest request;Ath9kAdvancedReply reply;};
        auto *w=static_cast<AdvancedWorkspace *>(IOMalloc(sizeof(AdvancedWorkspace)));if(!w)return kIOReturnNoMemory;
        bzero(w,sizeof(*w));memcpy(&w->request,a->structureInput,sizeof(w->request));
        const auto result=_loop->runAction(Ath9kPCIDevice::advancedAction,_device,&w->request,&w->reply,this);
        bzero(a->structureOutput,sizeof(w->reply));if(result==kIOReturnSuccess)memcpy(a->structureOutput,&w->reply,sizeof(w->reply));
        a->structureOutputSize=sizeof(w->reply);AthSecurity::wipe(w,sizeof(*w));IOFree(w,sizeof(*w));return result;
    }
    if(selector>Ath9kCancelScan||!a||a->scalarInputCount||a->scalarOutputCount||
       a->asyncReferenceCount||a->structureInputDescriptor||a->structureOutputDescriptor||
       !a->structureInput||!a->structureOutput||a->structureInputSize!=sizeof(Ath9kControlRequest)||
       a->structureOutputSize!=sizeof(Ath9kControlReply))return kIOReturnBadArgument;
    struct Workspace {Ath9kControlRequest request;Ath9kControlReply reply;};
    auto *w=static_cast<Workspace *>(IOMalloc(sizeof(Workspace)));
    if(!w)return kIOReturnNoMemory;
    bzero(w,sizeof(*w));memcpy(&w->request,a->structureInput,sizeof(w->request));
    // Heap workspace, copied input and exact bounds avoid the deep kernel
    // stack/controlRequest failure of the earlier userspace prototype.
    const auto result=_loop->runAction(Ath9kPCIDevice::controlAction,_device,
        &selector,&w->request,&w->reply);
    bzero(a->structureOutput,sizeof(w->reply));
    if(result==kIOReturnSuccess)memcpy(a->structureOutput,&w->reply,sizeof(w->reply));
    a->structureOutputSize=sizeof(w->reply);
    AthSecurity::wipe(w,sizeof(*w));IOFree(w,sizeof(*w));return result;
}
IOReturn Ath9kPCIDevice::newUserClient(task_t task,void *token,UInt32 type,
    OSDictionary *,IOUserClient **handler){
    if(!handler)return kIOReturnBadArgument;
    *handler=nullptr;
    if(type!=ATH9K_CONTROL_TYPE)return kIOReturnUnsupported;
    if(!Ath9kUserClient::authorized(task))return kIOReturnNotPrivileged;
    if(_serviceStopping||(!_control&&!_familyStation)||!_iqWorkLoop)return kIOReturnNotReady;
    auto *client=new Ath9kUserClient;if(!client)return kIOReturnNoMemory;
    if(!client->initWithTask(task,token,type)||!client->attach(this)){
        client->release();return kIOReturnError;}
    if(!client->start(this)){client->detach(this);client->release();return kIOReturnError;}
    *handler=client;return kIOReturnSuccess;
}
#undef super
