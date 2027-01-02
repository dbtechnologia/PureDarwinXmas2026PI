/*
 * BCM2837USBController - bridge from the BCM2837 DWC2 engine to the
 * synchronous IOUSBController API implemented by the pinned PureDarwin tree.
 */

#include "BCM2837USBController.h"
#include "BCM2837BootHeader.h"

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
    fEndpointLock = DWC2FairLock::create();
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
            fEndpointLock->destroy();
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
        fEndpointLock->destroy();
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

    if (endpoint->transferType == kUSBIsoc) {
        return kIOReturnSuccess;    // its channel comes with the first transfer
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

    fEndpointLock->lock();
    EndpointEntry *existing = findEndpointLocked(address, number, direction);
    if (existing != NULL) {
        if (existing->geometry.transferType != endpoint->transferType ||
            existing->geometry.maxPacketSize != endpoint->maxPacketSize) {
            fEndpointLock->unlock();
            return kIOReturnBadArgument;
        }
        existing->openCount++;
        fEndpointLock->unlock();
        return kIOReturnSuccess;
    }

    EndpointEntry *entry = (EndpointEntry *)IOMalloc(sizeof(*entry));
    if (entry == NULL) {
        fEndpointLock->unlock();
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
    fEndpointLock->unlock();

    return kIOReturnSuccess;
}

IOReturn
BCM2837USBController::UIMClosePipe(USBDeviceAddress address, Endpoint *endpoint)
{
    if (endpoint == NULL || fEndpointLock == NULL) {
        return kIOReturnBadArgument;
    }
    if (endpoint->transferType == kUSBIsoc) {
        fDWC2->isocClose(address, endpoint->number & 0x0f,
                         endpointDirection(endpoint) == kUSBIn);
        return kIOReturnSuccess;
    }

    const UInt8 number = (UInt8)(endpoint->number & 0x0f);
    const UInt8 direction = endpoint->transferType == kUSBControl
        ? 0 : endpointDirection(endpoint);

    fEndpointLock->lock();
    EndpointEntry **cursor = &fEndpoints;
    while (*cursor != NULL) {
        EndpointEntry *entry = *cursor;
        if (entry->address == address &&
            entry->endpointNumber == number &&
            entry->direction == direction) {
            if (entry->openCount > 1) {
                entry->openCount--;
            } else {
                unparkLocked(entry);
                *cursor = entry->next;
                IOFree(entry, sizeof(*entry));
            }
            fEndpointLock->unlock();
            return kIOReturnSuccess;
        }
        cursor = &entry->next;
    }
    fEndpointLock->unlock();
    return kIOReturnNoDevice;
}

IOReturn
BCM2837USBController::UIMAbortPipe(USBDeviceAddress address, Endpoint *endpoint)
{
    if (endpoint == NULL || fEndpointLock == NULL) {
        return kIOReturnBadArgument;
    }
    if (endpoint->transferType == kUSBIsoc) {
        fDWC2->isocClose(address, endpoint->number & 0x0f,
                         endpointDirection(endpoint) == kUSBIn);
        return kIOReturnSuccess;
    }

    /*
     * The pinned IOUSBController implementation dispatches transfers
     * synchronously. A bulk OUT or control request holds fEndpointLock until
     * it completes, so there is nothing left to abort once we have the lock.
     * An IN read drops it between polls: the new generation ends it.
     */
    const UInt8 number = (UInt8)(endpoint->number & 0x0f);
    const UInt8 direction = endpoint->transferType == kUSBControl
        ? 0 : endpointDirection(endpoint);
    fEndpointLock->lock();
    EndpointEntry *entry = findEndpointLocked(address, number, direction);
    const bool exists = entry != NULL;
    if (exists) {
        entry->abortGeneration = ++fLastGeneration;
        unparkLocked(entry);
    }
    fEndpointLock->unlock();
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

    fEndpointLock->lock();
    EndpointEntry *entry = findEndpointLocked(address, number, direction);
    if (entry == NULL) {
        fEndpointLock->unlock();
        return kIOReturnNoDevice;
    }

    const DWC2USBDevice *device = fDWC2->findDevice(address);
    DWC2Endpoint controlEndpoint;
    if (device == NULL ||
        !fDWC2->makeEndpoint(device, 0, &controlEndpoint)) {
        fEndpointLock->unlock();
        return kIOReturnNoDevice;
    }

    // The halt and the toggle reset below also end whatever is parked.
    entry->abortGeneration = ++fLastGeneration;
    unparkLocked(entry);

    const UInt8 endpointAddr = (UInt8)(number |
        (direction == kUSBIn ? 0x80 : 0));
    // CLEAR_FEATURE(ENDPOINT_HALT), bmRequestType = host-to-device,
    // standard, endpoint recipient.
    IOReturn ret = fDWC2->controlRequest(&controlEndpoint, 0x02, 0x01,
                                         0, endpointAddr, 0, NULL, NULL);
    if (ret == kIOReturnSuccess) {
        entry->hardware.toggle = kHCPID_DATA0;
    }
    fEndpointLock->unlock();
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
BCM2837USBController::IsocIO(IOMemoryDescriptor *buffer, UInt64 frameStart,
                             UInt32 numFrames, void *frameList,
                             USBDeviceAddress address, Endpoint *endpoint,
                             IOUSBCompletion *completion)
{
    (void)frameStart;
    if (fDWC2 == NULL || endpoint == NULL || endpoint->transferType != kUSBIsoc) {
        return kIOReturnBadArgument;
    }

    const DWC2USBDevice *device = fDWC2->findDevice(address);
    if (device == NULL || !device->inUse) {
        return kIOReturnNoDevice;
    }

    // The family gives the bytes of a whole interval, the controller wants
    // those of one packet: high speed can send three.
    const UInt32 packets = endpoint->mult + 1;
    DWC2Endpoint hardware;
    if (!fDWC2->makeEndpointFromDescriptor(device, endpointAddress(endpoint),
            kHCCHAR_EPTYPE_ISOC,
            (uint16_t)((endpoint->maxPacketSize + packets - 1) / packets), &hardware)) {
        return kIOReturnNoBandwidth;
    }
    return fDWC2->isocSubmit(&hardware, endpoint->interval, buffer, numFrames,
                             (IOUSBIsocFrame *)frameList, completion);
}

IOReturn
BCM2837USBController::IsocIO(IOMemoryDescriptor *buffer, UInt64 frameStart,
                             UInt32 numFrames, void *frameList,
                             USBDeviceAddress address, Endpoint *endpoint,
                             IOUSBCompletion *completion, UInt32 updateFrequency)
{
    (void)updateFrequency;
    return IsocIO(buffer, frameStart, numFrames, frameList, address, endpoint,
                  completion);
}

// Take back a bulk IN that is still parked. What it had received is dropped, as
// for any aborted read; the data toggle stays right.
void
BCM2837USBController::unparkLocked(EndpointEntry *entry)
{
    if (entry->parkedChannel != 0) {
        UInt32 dropped = 0;
        fDWC2->asyncAbort(entry->parkedChannel, &entry->hardware, fStaging,
                          fStagingSize, &dropped);
        entry->parkedChannel = 0;
    }
}

/*
 * Bulk IN on a channel of its own. The core repeats a NAKed IN by itself for as
 * long as the channel stays enabled, so a read that times out leaves it there
 * and the next read picks it up. Halting it instead, once per idle read, is
 * what hung channel 0, and every other device with it, on the Pi 3B+. The lock
 * is dropped between looks: a slow disk does not hold up the keyboard.
 *
 * Returns false if the endpoint cannot be parked (split transactions) or no
 * channel is free; the caller then uses channel 0. On return *entryRef is NULL
 * if the pipe closed meanwhile.
 */
bool
BCM2837USBController::readParkedLocked(EndpointEntry **entryRef,
                                       IOMemoryDescriptor *buffer,
                                       UInt32 totalLength, UInt32 timeoutMS,
                                       UInt32 *completed, IOReturn *result)
{
    static const UInt32 kSpins = 20, kSpinUS = 25, kErrorRetries = 3;
    EndpointEntry *entry = *entryRef;
    const UInt8 address = entry->address;
    const UInt8 number = entry->endpointNumber;
    const UInt32 generation = entry->abortGeneration;
    UInt32 errors = 0;

    if (!fDWC2->asyncEligible(&entry->hardware, true)) {
        return false;
    }
    if (entry->reading) {
        *result = kIOReturnBusy;
        return true;
    }

    while (*completed < totalLength) {
        const UInt32 remaining = totalLength - *completed;
        if (entry->parkedChannel == 0) {
            const int channel = fDWC2->asyncStart(&entry->hardware, remaining,
                                                  &entry->parkedLength);
            if (channel < 0) {
                return false;
            }
            entry->parkedChannel = channel;
        }

        UInt32 moved = 0, hcint = 0, looks = 0, waited = 0;
        IOReturn status = kIOReturnSuccess;
        while (!fDWC2->asyncCollect(entry->parkedChannel, &entry->hardware,
                                    fStaging, fStagingSize, &moved, &status,
                                    &hcint)) {
            if (looks >= kSpins && waited >= timeoutMS) {
                *result = kIOReturnTimeout;
                return true;            // still parked, for the next read
            }
            entry->reading = true;
            fEndpointLock->unlock();
            if (looks < kSpins) {
                looks++;
                IODelay(kSpinUS);
            } else {
                waited++;
                IOSleep(1);
            }
            fEndpointLock->lock();
            entry = *entryRef = findEndpointLocked(address, number, kUSBIn);
            if (entry == NULL) {
                *result = isInactive() ? kIOReturnNotAttached : kIOReturnNoDevice;
                return true;
            }
            if (entry->abortGeneration != generation) {
                // Aborted, or the pipe was closed and opened again.
                entry->reading = false;
                *result = kIOReturnAborted;
                return true;
            }
            entry->reading = false;
        }

        const UInt32 armed = entry->parkedLength;
        entry->parkedChannel = 0;
        // A transfer parked by an earlier, longer read can hold more than this
        // one asked for.
        const UInt32 wanted = moved < remaining ? moved : remaining;
        if (wanted != 0) {
            const UInt32 copied = (UInt32)buffer->writeBytes(*completed, fStaging,
                                                              wanted);
            *completed += copied;
            if (copied != wanted) {
                *result = kIOReturnUnderrun;
                return true;
            }
        }
        if (moved > remaining) {
            *result = kIOReturnOverrun;
            return true;
        }
        if (status != kIOReturnSuccess) {
            // Bus errors are worth another try, a STALL is an answer.
            if (status == kIOReturnIOError && ++errors < kErrorRetries) {
                continue;
            }
            *result = status;
            return true;
        }
        errors = 0;
        if (moved < armed) {
            break;                      // a short packet ends the transfer
        }
    }
    *result = kIOReturnSuccess;
    return true;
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
    fEndpointLock->lock();
    EndpointEntry *entry = findEndpointLocked(address, number, direction);
    if (entry == NULL) {
        fEndpointLock->unlock();
        return kIOReturnNoDevice;
    }

    if (entry->hardware.epIsIn == isWrite) {
        fEndpointLock->unlock();
        return kIOReturnBadArgument;
    }

    if (totalLength > 0xffffffffULL) {
        fEndpointLock->unlock();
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
            if (fDWC2->deviceLeaving(address)) {
                // Unplugged, its driver not stopped yet: nothing answers any more.
                ret = kIOReturnNoDevice;
                break;
            }
            UInt32 moved = 0;
            if (fDWC2->splitEligible(&entry->hardware, chunk)) {
                // A keyboard or mouse. It has a channel of its own and sleeps
                // without any lock, so nothing here waits for a busy device.
                UInt8 data[kDWC2SplitBufferSize];
                DWC2Endpoint hardware = entry->hardware;

                fEndpointLock->unlock();
                ret = fDWC2->splitRead(&hardware, data, chunk, &moved,
                                       kBCM2837USBInterruptPollMS);
                if (isInactive()) {
                    return kIOReturnNotAttached;
                }
                fEndpointLock->lock();
                entry = findEndpointLocked(address, number, direction);
                if (entry == NULL) {
                    fEndpointLock->unlock();
                    return kIOReturnNoDevice;
                }
                if (entry->abortGeneration != generation) {
                    ret = kIOReturnAborted;
                    break;
                }
                entry->hardware.toggle = hardware.toggle;
                if (moved != 0) {
                    completed = (UInt32)buffer->writeBytes(0, data, moved);
                    ret = completed == moved ? kIOReturnSuccess : kIOReturnUnderrun;
                }
                if (ret == kIOReturnTimeout) {
                    continue;
                }
                if (ret == kIOReturnOverrun) {
                    // A report is lost. An error would stall the pipe, so a
                    // read of no bytes says it, and PDUSBHIDDevice asks the
                    // keyboard for its present state.
                    ret = kIOReturnSuccess;
                }
                break;
            }
            ret = fDWC2->transfer(&entry->hardware, fStaging, chunk, &moved,
                                  kBCM2837USBInterruptAttemptMS);
            if (moved != 0) {
                completed = (UInt32)buffer->writeBytes(0, fStaging, moved);
                ret = completed == moved ? kIOReturnSuccess : kIOReturnUnderrun;
            }
            if (moved != 0 || ret != kIOReturnTimeout) {
                break;
            }
            fEndpointLock->unlock();
            IOSleep(kBCM2837USBInterruptPollMS);
            if (isInactive()) {
                return kIOReturnNotAttached;
            }
            fEndpointLock->lock();
            entry = findEndpointLocked(address, number, direction);
            if (entry == NULL) {
                fEndpointLock->unlock();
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
        fEndpointLock->unlock();
        return ret;
    }

    if (totalLength == 0) {
        if (isWrite) {
            UInt32 moved = 0;
            ret = fDWC2->transfer(&entry->hardware, NULL, 0, &moved,
                                   timeoutMS);
            completed = moved;
        }
    } else if (isWrite || entry->geometry.transferType != kUSBBulk ||
               !readParkedLocked(&entry, buffer, (UInt32)totalLength, timeoutMS,
                                 &completed, &ret)) {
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
    if (ret == kIOReturnNotResponding && entry != NULL && entry->geometry.transferType == kUSBBulk) {
        ret = kIOUSBPipeStalled;
    }
    if (actualLength != NULL) {
        *actualLength = completed;
    }
    fEndpointLock->unlock();
    return ret;
}

void
BCM2837USBController::UpdateBootHeader(void)
{
    char text[96] = "";

    for (UInt32 i = 0; i < kDWC2MaxDevices; i++) {
        const DWC2USBDevice *dev = fDWC2->deviceAt(i);
        char other[12];
        const char *name = other;

        if (dev == NULL || !dev->inUse || dev->deviceClass == 9 || dev->interfaceClass == 9) {
            continue;
        }
        if (dev->idVendor == 0x0424 && (dev->idProduct == 0x7800 || dev->idProduct == 0xEC00)) {
            name = "Ethernet";
        } else if ((dev->bootProtocols & 0x06) == 0x06) {
            name = "keyboard+mouse";
        } else if (dev->bootProtocols & 0x02) {
            name = "keyboard";
        } else if (dev->bootProtocols & 0x04) {
            name = "mouse";
        } else if (dev->interfaceClass == 8) {
            name = "storage";
        } else {
            snprintf(other, sizeof(other), "%04x:%04x", dev->idVendor, dev->idProduct);
        }
        if (text[0] != '\0') {
            strlcat(text, ", ", sizeof(text));
        }
        strlcat(text, name, sizeof(text));
    }
    vc_boot_header_set(kBootHeaderUSB, text[0] != '\0' ? text : "no devices");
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
    UpdateBootHeader();
    return kIOReturnSuccess;
}

void
BCM2837USBController::PurgeAllEndpoints(void)
{
    if (fEndpointLock == NULL) {
        return;
    }

    fDWC2->isocClose(0, 0, false);
    fEndpointLock->lock();
    while (fEndpoints != NULL) {
        EndpointEntry *entry = fEndpoints;
        fEndpoints = entry->next;
        unparkLocked(entry);
        IOFree(entry, sizeof(*entry));
    }
    fEndpointLock->unlock();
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
    for (UInt32 retries = 3000; device->getBusyState() && retries > 0; retries--) {
        IOSleep(10);
    }
    if (device->getBusyState()) {
        IOLog("BCM2837USBController: device %u still busy after 30 s; terminating\n",
              device->GetAddress());
    }
    device->terminate(kIOServiceRequired | kIOServiceSynchronous);
}

IOUSBDevice *
BCM2837USBController::copyNub(UInt8 address)
{
    IOUSBDevice *found = NULL;
    OSIterator *iterator = getClientIterator();
    if (iterator != NULL) {
        OSObject *object;
        while (found == NULL && (object = iterator->getNextObject()) != NULL) {
            IOUSBDevice *device = OSDynamicCast(IOUSBDevice, object);
            if (device != NULL && device->GetAddress() == address) {
                device->retain();
                found = device;
            }
        }
        iterator->release();
    }
    return found;
}

void
BCM2837USBController::DeviceUnplugged(UInt8 address)
{
    IOUSBDevice *device = copyNub(address);
    if (device != NULL) {
        IOLog("BCM2837USBController: device %u unplugged\n", address);
        // Not synchronous: a mounted volume can hold its disk for long, and the
        // other ports still have to be watched.
        device->terminate(kIOServiceRequired);
        device->release();
    }
    UpdateBootHeader();
}

bool
BCM2837USBController::AddressReleased(UInt8 address)
{
    IOUSBDevice *device = copyNub(address);
    if (device != NULL) {
        device->release();
        return false;
    }

    // Pipes a driver left open would otherwise meet the next device.
    fEndpointLock->lock();
    EndpointEntry **cursor = &fEndpoints;
    while (*cursor != NULL) {
        EndpointEntry *entry = *cursor;
        if (entry->address == address) {
            unparkLocked(entry);
            *cursor = entry->next;
            IOFree(entry, sizeof(*entry));
        } else {
            cursor = &entry->next;
        }
    }
    fEndpointLock->unlock();
    return true;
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
