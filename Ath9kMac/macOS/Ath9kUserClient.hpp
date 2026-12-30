#pragma once
#include <IOKit/IOUserClient.h>
class Ath9kPCIDevice;
class IOWorkLoop;
class Ath9kUserClient:public IOUserClient {
    OSDeclareDefaultStructors(Ath9kUserClient)
public:
    bool initWithTask(task_t,void *,UInt32) override;
    bool start(IOService *) override;
    IOReturn clientClose() override;
    IOReturn externalMethod(uint32_t,IOExternalMethodArguments *,IOExternalMethodDispatch * =nullptr,
                           OSObject * =nullptr,void * =nullptr) override;
    void free() override;
    static bool authorized(task_t);
private:
    task_t _task=nullptr;
    Ath9kPCIDevice *_device=nullptr;
    IOWorkLoop *_loop=nullptr;
};
