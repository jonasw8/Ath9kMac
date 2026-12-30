#pragma once
#include "../IOKitShims.hpp"
struct IOExternalMethodDispatch {};
struct IOExternalMethodArguments {
 uint32_t scalarInputCount=0,scalarOutputCount=0,asyncReferenceCount=0;
 IOMemoryDescriptor *structureInputDescriptor=nullptr,*structureOutputDescriptor=nullptr;
 const void *structureInput=nullptr;void *structureOutput=nullptr;
 uint32_t structureInputSize=0,structureOutputSize=0;
};
#define kIOClientPrivilegeAdministrator "root"
#define kIOClientPrivilegeLocalUser "local"
#define kIOClientPrivilegeForeground "foreground"
class IOUserClient:public IOService {public:
 virtual bool initWithTask(task_t,void*,UInt32);
 virtual IOReturn clientClose();
 virtual IOReturn externalMethod(uint32_t,IOExternalMethodArguments*,IOExternalMethodDispatch* =nullptr,OSObject* =nullptr,void* =nullptr);
 static IOReturn clientHasPrivilege(void*,const char*);
};
