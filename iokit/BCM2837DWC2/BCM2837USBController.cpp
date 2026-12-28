/*
 * BCM2837USBController - bridge from the BCM2837 DWC2 engine to the
 * synchronous IOUSBController API implemented by the pinned PureDarwin tree.
 */

#include "BCM2837USBController.h"

#include <IOKit/IOLib.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/usb/IOUSBDevice.h>
#include <IOKit/usb/USB.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSIterator.h>

#define super IOUSBController
OSDefineMetaClassAndStructors(BCM2837USBController, IOUSBController);

namespace {
static const UInt32 kBCM2837USBStagingBytes = 64U * 1024U;
// Same bound as upstream's RavynXHCIUSBBus for bulk transfers.
static const UInt32 kBCM2837USBTransferTimeoutMS = 5000U;
// An interrupt IN read is asked again at this rate until the device has data.
static const UInt32 kBCM2837USBInterruptAttemptMS = 1U;
static const UInt32 kBCM2837USBInterruptPollMS = 8U;

static UInt8
endpointDirection(const IOUSBController::Endpoint *endpoint)
{
    return endpoint->direction == kUSBIn ? kUSBIn : kUSBOut;
}

static UInt8
endpointAddress(const IOUSBController::Endpoint *endpoint)
{
    return (UInt8)((endpoint->number & 0x0f) |
        (endpointDirection(endpoint) == kUSBIn ? 0x80 : 0));
}

static UInt8
deviceSpeedForIOKit(UInt8 speed)
{
    switch (speed) {
    case kUSBSpeedHigh:
        return kUSBDeviceSpeedHigh;
    case kUSBSpeedLow:
        return kUSBDeviceSpeedLow;
    default:
        return kUSBDeviceSpeedFull;
    }
}
} // namespace

bool
BCM2837USBController::init(OSDictionary *propTable)
{
    if (!super::init(propTable)) {
        return false;
    }

    fDWC2 = NULL;
    fEndpointLock = IOLockAlloc();
    fLastGeneration = 0;
    fEndpoints = NULL;
    fStagingSize = kBCM2837USBStagingBytes;
    fStaging = (UInt8 *)IOMalloc(fStagingSize);
    if (fEndpointLock == NULL || fStaging == NULL) {
        if (fStaging != NULL) {
            IOFree(fStaging, fStagingSize);
            fStaging = NULL;
        }
        if (fEndpointLock != NULL) {
            IOLockFree(fEndpointLock);
            fEndpointLock = NULL;
        }
        return false;
    }
    return true;
}

bool
BCM2837USBController::start(IOService *provider)
{
    fDWC2 = OSDynamicCast(BCM2837DWC2, provider);
    if (fDWC2 == NULL) {
        IOLog("BCM2837USBController: provider is not BCM2837DWC2\n");
        return false;
    }

    if (!super::start(provider)) {
        fDWC2 = NULL;
        return false;
    }

    IOLog("BCM2837USBController: started with PureDarwin IOUSBController "
          "synchronous UIM contract\n");
    return true;
}

void
BCM2837USBController::stop(IOService *provider)
{
    PurgeAllEndpoints();
    super::stop(provider);
}

void
BCM2837USBController::free(void)
{
    PurgeAllEndpoints();

    if (fStaging != NULL) {
        IOFree(fStaging, fStagingSize);
        fStaging = NULL;
        fStagingSize = 0;
    }
    if (fEndpointLock != NULL) {
        IOLockFree(fEndpointLock);
        fEndpointLock = NULL;
    }
    fDWC2 = NULL;
    super::free();
}

BCM2837USBController::EndpointEntry *
BCM2837USBController::findEndpointLocked(USBDeviceAddress address,
                                          UInt8 endpointNumber,
                                          UInt8 direction)
{
    for (EndpointEntry *entry = fEndpoints; entry != NULL; entry = entry->next) {
        if (entry->address == address &&
            entry->endpointNumber == endpointNumber &&
            entry->direction == direction) {
            return entry;
        }
    }
    return NULL;
}

IOReturn
BCM2837USBController::UIMOpenPipe(USBDeviceAddress address, UInt8 speed,
                                  Endpoint *endpoint)
{
    (void)speed;
    if (fDWC2 == NULL || endpoint == NULL || address == 0 || address >= 128) {
        return kIOReturnBadArgument;
    }

    const DWC2USBDevice *device = fDWC2->findDevice(address);
    if (device == NULL || !device->inUse) {
        return kIOReturnNoDevice;
    }

    const UInt8 number = (UInt8)(endpoint->number & 0x0f);
    const UInt8 direction = endpoint->transferType == kUSBControl
        ? 0 : endpointDirection(endpoint);
    const UInt8 addressByte = endpoint->transferType == kUSBControl
        ? 0 : endpointAddress(endpoint);

    DWC2Endpoint hardwareEndpoint;
    bool supported = false;
    if (endpoint->transferType == kUSBControl && number == 0) {
        supported = fDWC2->makeEndpoint(device, 0, &hardwareEndpoint);
    } else if (endpoint->transferType == kUSBBulk) {
        supported = fDWC2->makeEndpointFromDescriptor(
            device, addressByte, kHCCHAR_EPTYPE_BULK,
            endpoint->maxPacketSize, &hardwareEndpoint);
    } else if (endpoint->transferType == kUSBInterrupt) {
        supported = fDWC2->makeEndpointFromDescriptor(
            device, addressByte, kHCCHAR_EPTYPE_INTR,
            endpoint->maxPacketSize, &hardwareEndpoint);
    } else {
        return kIOReturnUnsupported;
    }

    if (!supported) {
        IOLog("BCM2837USBController: unsupported endpoint %u on device %u\n",
              number, address);
        return kIOReturnUnsupported;
    }

    IOLockLock(fEndpointLock);
    EndpointEntry *existing = findEndpointLocked(address, number, direction);
    if (existing != NULL) {
        if (existing->geometry.transferType != endpoint->transferType ||
            existing->geometry.maxPacketSize != endpoint->maxPacketSize) {
            IOLockUnlock(fEndpointLock);
            return kIOReturnBadArgument;
        }
        existing->openCount++;
        IOLockUnlock(fEndpointLock);
        return kIOReturnSuccess;
    }

    EndpointEntry *entry = (EndpointEntry *)IOMalloc(sizeof(*entry));
    if (entry == NULL) {
        IOLockUnlock(fEndpointLock);
        return kIOReturnNoMemory;
    }
    bzero(entry, sizeof(*entry));
    entry->address = address;
    entry->endpointNumber = number;
    entry->direction = direction;
    entry->openCount = 1;
    entry->abortGeneration = ++fLastGeneration;
    entry->geometry = *endpoint;
    entry->hardware = hardwareEndpoint;
    entry->next = fEndpoints;
    fEndpoints = entry;
    IOLockUnlock(fEndpointLock);

    return kIOReturnSuccess;
}

IOReturn
BCM2837USBController::UIMClosePipe(USBDeviceAddress address, Endpoint *endpoint)
{
    if (endpoint == NULL || fEndpointLock == NULL) {
        return kIOReturnBadArgument;
    }

    const UInt8 number = (UInt8)(endpoint->number & 0x0f);
    const UInt8 direction = endpoint->transferType == kUSBControl
        ? 0 : endpointDirection(endpoint);

    IOLockLock(fEndpointLock);
    EndpointEntry **cursor = &fEndpoints;
    while (*cursor != NULL) {
        EndpointEntry *entry = *cursor;
        if (entry->address == address &&
            entry->endpointNumber == number &&
            entry->direction == direction) {
            if (entry->openCount > 1) {
                entry->openCount--;
            } else {
                *cursor = entry->next;
                IOFree(entry, sizeof(*entry));
            }
            IOLockUnlock(fEndpointLock);
            return kIOReturnSuccess;
        }
        cursor = &entry->next;
    }
    IOLockUnlock(fEndpointLock);
    return kIOReturnNoDevice;
}

IOReturn
BCM2837USBController::UIMAbortPipe(USBDeviceAddress address, Endpoint *endpoint)
{
    if (endpoint == NULL || fEndpointLock == NULL) {
        return kIOReturnBadArgument;
    }

    /*
     * The pinned IOUSBController implementation dispatches transfers
     * synchronously. A bulk or control request holds fEndpointLock until it
     * completes, so there is nothing left to abort once we have the lock. An
     * interrupt IN read drops it between polls: the new generation ends it.
     */
    const UInt8 number = (UInt8)(endpoint->number & 0x0f);
    const UInt8 direction = endpoint->transferType == kUSBControl
        ? 0 : endpointDirection(endpoint);
    IOLockLock(fEndpointLock);
    EndpointEntry *entry = findEndpointLocked(address, number, direction);
    const bool exists = entry != NULL;
    if (exists) {
        entry->abortGeneration = ++fLastGeneration;
    }
    IOLockUnlock(fEndpointLock);
    return exists ? kIOReturnSuccess : kIOReturnNoDevice;
}

IOReturn
BCM2837USBController::UIMClearPipeStall(USBDeviceAddress address,
                                        Endpoint *endpoint)
{
    if (fDWC2 == NULL || endpoint == NULL) {
        return kIOReturnBadArgument;
    }

    const UInt8 number = (UInt8)(endpoint->number & 0x0f);
    const UInt8 direction = endpoint->transferType == kUSBControl
        ? 0 : endpointDirection(endpoint);

    IOLockLock(fEndpointLock);
    EndpointEntry *entry = findEndpointLocked(address, number, direction);
    if (entry == NULL) {
        IOLockUnlock(fEndpointLock);
        return kIOReturnNoDevice;
    }

    const DWC2USBDevice *device = fDWC2->findDevice(address);
    DWC2Endpoint controlEndpoint;
    if (device == NULL ||
        !fDWC2->makeEndpoint(device, 0, &controlEndpoint)) {
        IOLockUnlock(fEndpointLock);
        return kIOReturnNoDevice;
    }

    const UInt8 endpointAddr = (UInt8)(number |
        (direction == kUSBIn ? 0x80 : 0));
    // CLEAR_FEATURE(ENDPOINT_HALT), bmRequestType = host-to-device,
    // standard, endpoint recipient.
    IOReturn ret = fDWC2->controlRequest(&controlEndpoint, 0x02, 0x01,
                                         0, endpointAddr, 0, NULL, NULL);
    if (ret == kIOReturnSuccess) {
        entry->hardware.toggle = kHCPID_DATA0;
    }
    IOLockUnlock(fEndpointLock);
    return ret;
}

IOReturn
BCM2837USBController::UIMDeviceRequest(IOUSBDevRequest *request,
                                       USBDeviceAddress address)
{
    if (fDWC2 == NULL || request == NULL) {
        return kIOReturnBadArgument;
    }

    const DWC2USBDevice *device = fDWC2->findDevice(address);
    if (device == NULL || !device->inUse) {
        request->wLenDone = 0;
        return kIOReturnNoDevice;
    }

    DWC2Endpoint controlEndpoint;
    if (!fDWC2->makeEndpoint(device, 0, &controlEndpoint)) {
        request->wLenDone = 0;
        return kIOReturnNoDevice;
    }

    USBSetupPacket setup;
    setup.bmRequestType = request->bmRequestType;
    setup.bRequest = request->bRequest;
    setup.wValue = request->wValue;
    setup.wIndex = request->wIndex;
    setup.wLength = request->wLength;

    UInt32 actualLength = 0;
    IOReturn ret = fDWC2->controlTransfer(&controlEndpoint, &setup,
                                           request->pData, &actualLength);
    request->wLenDone = (UInt16)actualLength;
    return ret;
}

IOReturn
BCM2837USBController::UIMReadWrite(IOMemoryDescriptor *buffer,
                                   USBDeviceAddress address,
                                   Endpoint *endpoint, bool isWrite)
{
    return UIMReadWrite(buffer, address, endpoint, isWrite, NULL);
}

IOReturn
BCM2837USBController::UIMReadWrite(IOMemoryDescriptor *buffer,
                                   USBDeviceAddress address,
                                   Endpoint *endpoint, bool isWrite,
                                   IOByteCount *actualLength)
{
    return transferSync(buffer, address, endpoint, isWrite,
                        buffer != NULL ? buffer->getLength() : 0,
                        kBCM2837USBTransferTimeoutMS, actualLength);
}

static UInt32
transferTimeout(UInt32 noDataTimeout, UInt32 completionTimeout)
{
    // Zero means "no limit" to the family. This synchronous path holds the
    // endpoint lock while it waits, so it always needs one.
    return noDataTimeout != 0 ? noDataTimeout
        : completionTimeout != 0 ? completionTimeout
        : kBCM2837USBTransferTimeoutMS;
}

IOReturn
BCM2837USBController::Read(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                           Endpoint *endpoint, IOUSBCompletion *completion,
                           UInt32 noDataTimeout, UInt32 completionTimeout,
                           IOByteCount reqCount)
{
    IOByteCount actualLength = 0;
    IOByteCount length = buffer != NULL ? buffer->getLength() : 0;
    if (reqCount != 0 && reqCount < length) {
        length = reqCount;
    }
    IOReturn ret = transferSync(buffer, address, endpoint, false, length,
                                transferTimeout(noDataTimeout, completionTimeout),
                                &actualLength);
    if (completion != NULL && completion->action != NULL) {
        (*completion->action)(completion->target, completion->parameter, ret,
                              (UInt32)actualLength);
    }
    return ret;
}

IOReturn
BCM2837USBController::Write(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                            Endpoint *endpoint, IOUSBCompletion *completion,
                            UInt32 noDataTimeout, UInt32 completionTimeout,
                            IOByteCount reqCount)
{
    // A count of zero is a zero-length packet, not "the whole buffer".
    IOByteCount actualLength = 0;
    IOReturn ret = kIOReturnBadArgument;
    if (reqCount == 0 || (buffer != NULL && reqCount <= buffer->getLength())) {
        ret = transferSync(buffer, address, endpoint, true, reqCount,
                           transferTimeout(noDataTimeout, completionTimeout),
                           &actualLength);
    }
    if (completion != NULL && completion->action != NULL) {
        (*completion->action)(completion->target, completion->parameter, ret,
                              (UInt32)actualLength);
    }
    return ret;
}

IOReturn
BCM2837USBController::transferSync(IOMemoryDescriptor *buffer,
                                   USBDeviceAddress address,
                                   Endpoint *endpoint, bool isWrite,
                                   IOByteCount totalLength, UInt32 timeoutMS,
                                   IOByteCount *actualLength)
{
    if (actualLength != NULL) {
        *actualLength = 0;
    }
    if (fDWC2 == NULL || endpoint == NULL || fEndpointLock == NULL ||
        (buffer == NULL && (!isWrite || endpoint->transferType != kUSBBulk))) {
        return kIOReturnBadArgument;
    }

    const UInt8 number = (UInt8)(endpoint->number & 0x0f);
    const UInt8 direction = endpointDirection(endpoint);
    IOLockLock(fEndpointLock);
    EndpointEntry *entry = findEndpointLocked(address, number, direction);
    if (entry == NULL) {
        IOLockUnlock(fEndpointLock);
        return kIOReturnNoDevice;
    }

    if (entry->hardware.epIsIn == isWrite) {
        IOLockUnlock(fEndpointLock);
        return kIOReturnBadArgument;
    }

    if (totalLength > 0xffffffffULL) {
        IOLockUnlock(fEndpointLock);
        return kIOReturnBadArgument;
    }

    UInt32 completed = 0;
    IOReturn ret = kIOReturnSuccess;

    if (entry->geometry.transferType == kUSBInterrupt && !isWrite &&
        totalLength != 0) {
        // An idle keyboard NAKs for as long as nobody types. That is not an
        // error: like upstream's xHCI bus, wait until there is data, the pipe
        // is aborted or closed, or the controller goes away. Neither this lock
        // nor the engine's is held between polls, so other devices proceed.
        const UInt32 generation = entry->abortGeneration;
        const UInt32 chunk = totalLength > fStagingSize
            ? fStagingSize : (UInt32)totalLength;
        for (;;) {
            UInt32 moved = 0;
            ret = fDWC2->transfer(&entry->hardware, fStaging, chunk, &moved,
                                  kBCM2837USBInterruptAttemptMS);
            if (moved != 0) {
                completed = (UInt32)buffer->writeBytes(0, fStaging, moved);
                ret = completed == moved ? kIOReturnSuccess : kIOReturnUnderrun;
            }
            if (moved != 0 || ret != kIOReturnTimeout) {
                break;
            }
            IOLockUnlock(fEndpointLock);
            IOSleep(kBCM2837USBInterruptPollMS);
            if (isInactive()) {
                return kIOReturnNotAttached;
            }
            IOLockLock(fEndpointLock);
            entry = findEndpointLocked(address, number, direction);
            if (entry == NULL) {
                IOLockUnlock(fEndpointLock);
                return kIOReturnNoDevice;
            }
            if (entry->abortGeneration != generation) {
                ret = kIOReturnAborted;
                break;
            }
        }
        if (actualLength != NULL) {
            *actualLength = completed;
        }
        IOLockUnlock(fEndpointLock);
        return ret;
    }

    if (totalLength == 0) {
        if (isWrite) {
            UInt32 moved = 0;
            ret = fDWC2->transfer(&entry->hardware, NULL, 0, &moved,
                                   timeoutMS);
            completed = moved;
        }
    } else {
        while ((IOByteCount)completed < totalLength) {
            UInt32 remaining = (UInt32)(totalLength - completed);
            UInt32 chunk = remaining > fStagingSize ? fStagingSize : remaining;

            if (isWrite) {
                IOByteCount copied = buffer->readBytes(completed, fStaging, chunk);
                if (copied != chunk) {
                    ret = kIOReturnUnderrun;
                    break;
                }
            }

            UInt32 moved = 0;
            ret = fDWC2->transfer(&entry->hardware, fStaging, chunk, &moved,
                                   timeoutMS);

            if (!isWrite && moved != 0) {
                IOByteCount copied = buffer->writeBytes(completed, fStaging, moved);
                if (copied != moved) {
                    completed += (UInt32)copied;
                    ret = kIOReturnUnderrun;
                    break;
                }
            }

            completed += moved;
            if (ret != kIOReturnSuccess) {
                break;
            }
            if (moved < chunk) {
                // A short IN packet terminates the read successfully. A
                // short OUT packet is not a completed host-to-device write.
                if (isWrite) {
                    ret = kIOReturnError;
                }
                break;
            }
        }
    }

    // BCM2837DWC2 reports a STALL as kIOReturnNotResponding; the family's bulk
    // clients recover from kIOUSBPipeStalled.
    if (ret == kIOReturnNotResponding && entry->geometry.transferType == kUSBBulk) {
        ret = kIOUSBPipeStalled;
    }
    if (actualLength != NULL) {
        *actualLength = completed;
    }
    IOLockUnlock(fEndpointLock);
    return ret;
}

IOReturn
BCM2837USBController::PublishEnumeratedDevice(const DWC2USBDevice *dev)
{
    if (fDWC2 == NULL || dev == NULL || !dev->inUse || !dev->address) {
        return kIOReturnBadArgument;
    }

    IOUSBDevice *nub = CreateAndConfigureDevice(
        dev->address, deviceSpeedForIOKit(dev->speed), (UInt8)dev->maxPacket0);
    if (nub == NULL) {
        IOLog("BCM2837USBController: device %u descriptor/configuration fetch failed\n",
              dev->address);
        return kIOReturnError;
    }

    if (!nub->attach(this)) {
        IOLog("BCM2837USBController: attach failed for device %u\n", dev->address);
        nub->release();
        return kIOReturnError;
    }

    // No hub parent: the pinned IOUSBFamily declares IOUSBHubPolicyMaker but
    // does not implement it, and a subclass leaves an unresolved superclass
    // metaclass in the kernel collection. BCM2837DWC2 recovers ports itself.

    // CreateAndConfigureDevice() fetches descriptors but does not start the
    // nub. Complete the normal IOKit lifecycle before matching class drivers.
    if (!nub->start(this)) {
        IOLog("BCM2837USBController: start failed for device %u\n", dev->address);
        nub->detach(this);
        nub->release();
        return kIOReturnError;
    }

    IOLog("BCM2837USBController: publishing IOUSBDevice %04x:%04x at address %u "
          "(class %u)\n", dev->idVendor, dev->idProduct, dev->address,
          dev->deviceClass);
    nub->registerService();
    nub->release();
    return kIOReturnSuccess;
}

void
BCM2837USBController::PurgeAllEndpoints(void)
{
    if (fEndpointLock == NULL) {
        return;
    }

    IOLockLock(fEndpointLock);
    while (fEndpoints != NULL) {
        EndpointEntry *entry = fEndpoints;
        fEndpoints = entry->next;
        IOFree(entry, sizeof(*entry));
    }
    IOLockUnlock(fEndpointLock);
}

void
BCM2837USBController::RemoveNub(IOUSBDevice *device)
{
    if (device == NULL) {
        return;
    }

    const IORegistryPlane *usbPlane = device->getPlane(kIOUSBPlane);
    if (usbPlane != NULL) {
        device->detachAll(usbPlane);
    }
    for (UInt32 retries = 100; device->getBusyState() && retries > 0; retries--) {
        IOSleep(100);
    }
    if (device->getBusyState()) {
        IOLog("BCM2837USBController: device %u still busy after 10 s; terminating\n",
              device->GetAddress());
    }
    device->terminate(kIOServiceRequired | kIOServiceSynchronous);
}

void
BCM2837USBController::RemoveAllDevices(void)
{
    if (fDWC2 == NULL) {
        return;
    }

    OSArray *devices = OSArray::withCapacity(8);
    if (devices == NULL) {
        return;
    }

    OSIterator *iterator = getClientIterator();
    if (iterator != NULL) {
        OSObject *object;
        while ((object = iterator->getNextObject()) != NULL) {
            IOUSBDevice *device = OSDynamicCast(IOUSBDevice, object);
            if (device != NULL) {
                devices->setObject(device);
            }
        }
        iterator->release();
    }

    UInt32 generation = fDWC2->recoveryGeneration();
    for (unsigned int i = 0; i < devices->getCount(); i++) {
        IOUSBDevice *device = OSDynamicCast(IOUSBDevice, devices->getObject(i));
        if (device == NULL) {
            continue;
        }
        fDWC2->detachDevice(device->GetAddress(), generation);
        RemoveNub(device);
    }
    devices->release();
    PurgeAllEndpoints();
}

IOReturn
BCM2837USBController::DetachAddress(UInt8 address, UInt32 recoveryGen)
{
    return fDWC2 != NULL
        ? fDWC2->detachDevice(address, recoveryGen)
        : kIOReturnNotReady;
}

IOReturn
BCM2837USBController::ReEnumerateAddress(UInt8 address, bool extraResetDelay,
                                          UInt32 recoveryGen)
{
    if (fDWC2 == NULL) {
        return kIOReturnNotReady;
    }

    const DWC2USBDevice *device = NULL;
    IOReturn ret = fDWC2->reenumerateDevice(address, extraResetDelay,
                                             recoveryGen, &device);
    if (ret != kIOReturnSuccess || device == NULL) {
        return ret != kIOReturnSuccess ? ret : kIOReturnNoDevice;
    }
    if (!fDWC2->publishable(device)) {
        return kIOReturnUnsupported;
    }
    return PublishEnumeratedDevice(device);
}

UInt32
BCM2837USBController::recoveryGeneration(void) const
{
    return fDWC2 != NULL ? fDWC2->recoveryGeneration() : 0;
}

void
BCM2837USBController::RootPortReconnected(void)
{
    // This product does not include AppleUSBHub. BCM2837DWC2 owns bus
    // enumeration and republishes IOUSBDevice nubs after recovery instead.
    IOLog("BCM2837USBController: root-hub notification ignored; DWC2 owns enumeration\n");
}
