/*
 * BCM2837USBController - IOUSBFamily bridge for the PureDarwin synchronous
 * IOUSBController contract.  The DWC2 engine remains the sole owner of USB
 * MMIO, DMA, transaction toggles, split routing and bus enumeration.
 *
 * The pinned PureDarwin IOUSBController.h is a local synchronous
 * reconstruction (UIMOpenPipe/UIMDeviceRequest/UIMReadWrite), not Apple's
 * historical command-gated UIMCreate*Transfer ABI.  This adapter deliberately
 * implements the API that is actually built and used by RavynXHCIUSBBus.
 */

#ifndef _BCM2837_USB_CONTROLLER_H
#define _BCM2837_USB_CONTROLLER_H

#include <IOKit/usb/IOUSBController.h>
#include <IOKit/usb/IOUSBHubPolicyMaker.h>
#include <IOKit/IOLocks.h>

#include "BCM2837DWC2.h"

class IOUSBDevice;
class BCM2837USBController;

class BCM2837USBPortPolicy : public IOUSBHubPolicyMaker
{
    OSDeclareDefaultStructors(BCM2837USBPortPolicy);

public:
    static BCM2837USBPortPolicy *withDevice(BCM2837USBController *controller,
                                            IOUSBDevice *device);

    bool ConfigureHubDriver(void) override;
    IOReturn HubPowerChange(unsigned long powerStateOrdinal) override;
    IOReturn SuspendPort(UInt32 portNum, bool suspend) override;
    IOReturn ResetPort(UInt32 portNum) override;
    IOReturn GetPortInformation(UInt32 portNum, UInt32 *info) override;
    IOReturn ReEnumeratePort(UInt32 portNum, UInt32 options) override;
    UInt32 RequestExtraPower(UInt32 portNum, UInt32 type,
                             UInt32 requestedPower) override;
    IOReturn ReturnExtraPower(UInt32 portNum, UInt32 type,
                              UInt32 returnedPower) override;

private:
    IOUSBDevice *fDevice;
    BCM2837USBController *fController;
};

class BCM2837USBController : public IOUSBController
{
    OSDeclareDefaultStructors(BCM2837USBController);

public:
    bool init(OSDictionary *propTable) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free(void) override;

    IOReturn UIMOpenPipe(USBDeviceAddress address, UInt8 speed,
                         Endpoint *endpoint) override;
    IOReturn UIMClosePipe(USBDeviceAddress address, Endpoint *endpoint) override;
    IOReturn UIMAbortPipe(USBDeviceAddress address, Endpoint *endpoint) override;
    IOReturn UIMClearPipeStall(USBDeviceAddress address, Endpoint *endpoint) override;
    IOReturn UIMDeviceRequest(IOUSBDevRequest *request,
                              USBDeviceAddress address) override;
    IOReturn UIMReadWrite(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                          Endpoint *endpoint, bool isWrite) override;

    // The Pi USB patch adds this actual-length overload to the pinned
    // IOUSBController reconstruction so short IN packets are reported exactly.
    IOReturn UIMReadWrite(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                          Endpoint *endpoint, bool isWrite,
                          IOByteCount *actualLength) override;

    IOReturn PublishEnumeratedDevice(const DWC2USBDevice *dev);
    void RemoveAllDevices(void);
    void PurgeAllEndpoints(void);
    void RootPortReconnected(void);
    IOReturn DetachAddress(UInt8 address, UInt32 recoveryGen);
    IOReturn ReEnumerateAddress(UInt8 address, bool extraResetDelay,
                                UInt32 recoveryGen);
    UInt32 recoveryGeneration(void) const;
    void RemoveNub(IOUSBDevice *device);

private:
    struct EndpointEntry {
        EndpointEntry *next;
        UInt8 address;
        UInt8 endpointNumber;
        UInt8 direction;
        UInt32 openCount;
        Endpoint geometry;
        DWC2Endpoint hardware;
    };

    BCM2837DWC2 *fDWC2;
    IOLock *fEndpointLock;
    EndpointEntry *fEndpoints;
    UInt8 *fStaging;
    UInt32 fStagingSize;

    EndpointEntry *findEndpointLocked(USBDeviceAddress address,
                                      UInt8 endpointNumber, UInt8 direction);
    IOReturn transferDescriptor(EndpointEntry *entry,
                                IOMemoryDescriptor *buffer,
                                bool isWrite, IOByteCount *actualLength);
};

#endif /* _BCM2837_USB_CONTROLLER_H */
