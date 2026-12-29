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
#include <IOKit/IOLocks.h>

#include "BCM2837DWC2.h"

class IOUSBDevice;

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

    // The family's Read()/Write() drop the caller's timeout and byte count and
    // move the whole descriptor. IOUSBPipe always calls these two overloads.
    using IOUSBController::Read;
    using IOUSBController::Write;
    IOReturn Read(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                  Endpoint *endpoint, IOUSBCompletion *completion,
                  UInt32 noDataTimeout, UInt32 completionTimeout,
                  IOByteCount reqCount) override;
    IOReturn Write(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                   Endpoint *endpoint, IOUSBCompletion *completion,
                   UInt32 noDataTimeout, UInt32 completionTimeout,
                   IOByteCount reqCount) override;

    // Sound and pictures. `frameStart` is not used: each packet goes out in the
    // first interval after the one before it, as with PureDarwin's xHCI driver.
    using IOUSBController::IsocIO;
    IOReturn IsocIO(IOMemoryDescriptor *buffer, UInt64 frameStart,
                    UInt32 numFrames, void *frameList, USBDeviceAddress address,
                    Endpoint *endpoint, IOUSBCompletion *completion) override;
    IOReturn IsocIO(IOMemoryDescriptor *buffer, UInt64 frameStart,
                    UInt32 numFrames, void *frameList, USBDeviceAddress address,
                    Endpoint *endpoint, IOUSBCompletion *completion,
                    UInt32 updateFrequency) override;

    void UpdateBootHeader(void);
    IOReturn PublishEnumeratedDevice(const DWC2USBDevice *dev);
    void RemoveAllDevices(void);
    void PurgeAllEndpoints(void);
    void RootPortReconnected(void);
    IOReturn DetachAddress(UInt8 address, UInt32 recoveryGen);
    IOReturn ReEnumerateAddress(UInt8 address, bool extraResetDelay,
                                UInt32 recoveryGen);
    UInt32 recoveryGeneration(void) const;
    void RemoveNub(IOUSBDevice *device);
    // Unplugged: start its termination without waiting for it.
    void DeviceUnplugged(UInt8 address);
    // True once nothing of the device at `address` is left.
    bool AddressReleased(UInt8 address);

private:
    IOUSBDevice *copyNub(UInt8 address);
    struct EndpointEntry {
        EndpointEntry *next;
        UInt8 address;
        UInt8 endpointNumber;
        UInt8 direction;
        UInt32 openCount;
        UInt32 abortGeneration;
        Endpoint geometry;
        DWC2Endpoint hardware;
        int parkedChannel;      // bulk IN left on a channel of its own, 0 if none
        UInt32 parkedLength;
        bool reading;           // a thread is waiting on it
    };

    BCM2837DWC2 *fDWC2;
    DWC2FairLock *fEndpointLock;
    // Never reused, so a sleeping read cannot mistake a reopened pipe for its own.
    UInt32 fLastGeneration;
    EndpointEntry *fEndpoints;
    UInt8 *fStaging;
    UInt32 fStagingSize;

    EndpointEntry *findEndpointLocked(USBDeviceAddress address,
                                      UInt8 endpointNumber, UInt8 direction);
    void unparkLocked(EndpointEntry *entry);
    bool readParkedLocked(EndpointEntry **entryRef, IOMemoryDescriptor *buffer,
                          UInt32 totalLength, UInt32 timeoutMS,
                          UInt32 *completed, IOReturn *result);
    IOReturn transferSync(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                          Endpoint *endpoint, bool isWrite,
                          IOByteCount totalLength, UInt32 timeoutMS,
                          IOByteCount *actualLength);
};

#endif /* _BCM2837_USB_CONTROLLER_H */
