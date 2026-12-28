#include "BCM2837HDMIAudio.h"

#include <IOKit/IOLib.h>
#include <pexpert/pexpert.h>

extern "C" {
void _disable_preemption(void);
void _enable_preemption(void);
}

// ---------------------------------------------- vc_vchi_audioserv_defs.h

enum {
	kAudsVersion    = 2,
	kAudsMinVersion = 1,
	kAudsMaxPacket  = 4000,     // bcm2835_audio_open(), peers of version 2
	kAudsDestHDMI   = 2,        // bcm2835.h AUDIO_DEST_HDMI0
};

enum {
	kAudsResult = 0, kAudsComplete, kAudsConfig, kAudsControl, kAudsOpen,
	kAudsClose, kAudsStart, kAudsStop, kAudsWrite,
};

#define AUDS_COOKIE1 VCHIQ_MAKE_FOURCC('B', 'C', 'M', 'A')
#define AUDS_COOKIE2 VCHIQ_MAKE_FOURCC('D', 'A', 'T', 'A')

struct vc_audio_msg {
	int32_t type;
	union {
		struct { uint32_t channels, samplerate, bps; } config;
		struct { uint32_t volume, dest; } control;
		struct { uint32_t draining; } stop;
		struct { uint32_t count, cookie1, cookie2; int16_t silence, max_packet; } write;
		struct { int32_t success; } result;
		struct { int32_t count; uint32_t cookie1, cookie2; } complete;
	};
};
static_assert(sizeof(struct vc_audio_msg) == 20, "the VPU's struct vc_audio_msg");

enum {
	kDefaultRate = 48000,
	kVolumeMax   = 100,
	kPeriodBytes = kHDMIAudioFramesPerPeriod * kHDMIAudioBytesPerFrame,
	kRingBytes   = kHDMIAudioFrames * kHDMIAudioBytesPerFrame,
};

// ------------------------------------------------------------- the device

#define super IOAudioDevice
OSDefineMetaClassAndStructors(BCM2837HDMIAudioDevice, IOAudioDevice)

bool
BCM2837HDMIAudioDevice::initHardware(IOService *provider)
{
	uint32_t audio = 1;
	PE_parse_boot_argn("audio", &audio, sizeof(audio));
	if (audio == 0 || !super::initHardware(provider)) {
		return false;
	}
	setDeviceName("Raspberry Pi HDMI Output");
	setDeviceShortName("HDMI");
	setManufacturerName("Raspberry Pi");
	setDeviceTransportType(kIOAudioDeviceTransportTypeHdmi);
	setDeviceCanBeDefault(kIOAudioDeviceCanBeDefaultOutput | kIOAudioDeviceCanBeSystemOutput);

	BCM2837HDMIAudioEngine *engine = new BCM2837HDMIAudioEngine;
	if (engine == NULL) {
		return false;
	}
	bool ok = engine->init(NULL) && activateAudioEngine(engine) == kIOReturnSuccess;
	engine->release();
	return ok;
}

// ------------------------------------------------------------- the engine

#undef super
#define super IOAudioEngine
OSDefineMetaClassAndStructors(BCM2837HDMIAudioEngine, IOAudioEngine)

bool
BCM2837HDMIAudioEngine::initHardware(IOService *provider)
{
	if (!super::initHardware(provider)) {
		return false;
	}
	// provider is the audio device; its provider is the message queue.
	BCM2837VCHIQ *vchiq = OSDynamicCast(BCM2837VCHIQ, provider->getProvider());
	fVCHIQ = vchiq != NULL ? vchiq->instance() : NULL;
	fSendLock = IOLockAlloc();
	fLock = IOLockAlloc();
	fSampleBuffer = (uint8_t *)IOMallocZero(kRingBytes + kPeriodBytes);
	if (fVCHIQ == NULL || fSendLock == NULL || fLock == NULL || fSampleBuffer == NULL) {
		return false;
	}
	fRate = kDefaultRate;
	fVolume = kVolumeMax;

	// No device in the menu for a firmware without the service (start_cd.elf).
	if (!openService()) {
		return false;
	}
	closeService();

	setDescription("Raspberry Pi HDMI Output");
	setNumSampleFramesPerBuffer(kHDMIAudioFrames);
	IOAudioSampleRate r441 = { 44100, 0 }, r48 = { 48000, 0 };
	setSampleRate(&r48);
	setOutputSampleLatency(kHDMIAudioAhead * kHDMIAudioFramesPerPeriod);
	// The position moves by whole periods: clients stay clear of the one that
	// may be on its way out.
	setSampleOffset(kHDMIAudioFramesPerPeriod / 2);

	IOAudioStream *stream = new IOAudioStream;
	if (stream == NULL || !stream->initWithAudioEngine(this, kIOAudioStreamDirectionOutput, 1, "Output")) {
		OSSafeReleaseNULL(stream);
		return false;
	}
	stream->setSampleBuffer(fSampleBuffer, kRingBytes);
	IOAudioStreamFormat fmt;
	bzero(&fmt, sizeof(fmt));
	fmt.fNumChannels = kHDMIAudioChannels;
	fmt.fSampleFormat = kIOAudioStreamSampleFormatLinearPCM;
	fmt.fNumericRepresentation = kIOAudioStreamNumericRepresentationSignedInt;
	fmt.fBitDepth = 16;
	fmt.fBitWidth = 16;
	fmt.fAlignment = kIOAudioStreamAlignmentHighByte;
	fmt.fByteOrder = kIOAudioStreamByteOrderLittleEndian;
	fmt.fIsMixable = 1;
	stream->addAvailableFormat(&fmt, &r441, &r441);
	stream->addAvailableFormat(&fmt, &r48, &r48);
	stream->setFormat(&fmt);
	IOReturn r = addAudioStream(stream);
	stream->release();
	if (r != kIOReturnSuccess) {
		return false;
	}

	IOAudioLevelControl *vol = IOAudioLevelControl::createVolumeControl(kVolumeMax, 0, kVolumeMax,
	    (IOFixed)(-40 * 65536), 0, kIOAudioControlChannelIDAll, kIOAudioControlChannelNameAll, 0,
	    kIOAudioControlUsageOutput);
	if (vol != NULL) {
		vol->setValueChangeHandler((IOAudioControl::IntValueChangeHandler)&BCM2837HDMIAudioEngine::volumeChanged, this);
		addDefaultAudioControl(vol);
		vol->release();
	}
	IOAudioToggleControl *mute = IOAudioToggleControl::createMuteControl(false, kIOAudioControlChannelIDAll,
	    kIOAudioControlChannelNameAll, 0, kIOAudioControlUsageOutput);
	if (mute != NULL) {
		mute->setValueChangeHandler((IOAudioControl::IntValueChangeHandler)&BCM2837HDMIAudioEngine::muteChanged, this);
		addDefaultAudioControl(mute);
		mute->release();
	}
	IOLog("BCM2837HDMIAudio: engine ready, firmware takes %s\n", fMaxPacket != 0 ? "messages" : "bulk transfers");
	return true;
}

void
BCM2837HDMIAudioEngine::free()
{
	if (fSampleBuffer != NULL) {
		IOFree(fSampleBuffer, kRingBytes + kPeriodBytes);
		fSampleBuffer = NULL;
	}
	if (fSendLock != NULL) {
		IOLockFree(fSendLock);
		fSendLock = NULL;
	}
	if (fLock != NULL) {
		IOLockFree(fLock);
		fLock = NULL;
	}
	super::free();
}

// ------------------------------------------------------- the AUDS service

int
BCM2837HDMIAudioEngine::serviceCallback(struct vchiq_instance *instance, enum vchiq_reason reason,
    struct vchiq_header *header, unsigned int handle, void *)
{
	// On the core's slot handler thread: note what came, never send from here.
	BCM2837HDMIAudioEngine *me = (BCM2837HDMIAudioEngine *)vchiq_get_service_userdata(instance, handle);
	if (reason != VCHIQ_MESSAGE_AVAILABLE) {
		return 0;
	}
	struct vc_audio_msg m;
	bzero(&m, sizeof(m));
	memcpy(&m, header->data, header->size < sizeof(m) ? header->size : sizeof(m));
	if (me != NULL) {
		IOLockLock(me->fLock);
		if (m.type == kAudsResult) {
			me->fResult = m.result.success;
			me->fHaveResult = true;
			IOLockWakeup(me->fLock, &me->fHaveResult, false);
		} else if (m.type == kAudsComplete && m.complete.cookie1 == AUDS_COOKIE1 &&
		    m.complete.cookie2 == AUDS_COOKIE2) {
			me->fInFlight -= m.complete.count;
			if (me->fInFlight < 0) {
				me->fInFlight = 0;
			}
			IOLockWakeup(me->fLock, &me->fInFlight, false);
		}
		IOLockUnlock(me->fLock);
	}
	vchiq_release_message(instance, handle, header);
	return 0;
}

// bcm2835_audio_send_msg(); fSendLock is held for the wait, so an answer
// always belongs to the message that asked for it.
IOReturn
BCM2837HDMIAudioEngine::sendMessage(struct vc_audio_msg *m, bool wait)
{
	IOReturn r = kIOReturnSuccess;
	IOLockLock(fSendLock);
	IOLockLock(fLock);
	fHaveResult = false;
	IOLockUnlock(fLock);
	vchiq_use_service(fVCHIQ, fHandle);
	if (vchiq_queue_kernel_message(fVCHIQ, fHandle, m, sizeof(*m)) != 0) {
		r = kIOReturnIOError;
	} else if (wait) {
		uint64_t deadline;
		clock_interval_to_deadline(10000, kMillisecondScale, &deadline);
		IOLockLock(fLock);
		while (!fHaveResult) {
			if (IOLockSleepDeadline(fLock, &fHaveResult, deadline, THREAD_UNINT) == THREAD_TIMED_OUT) {
				break;
			}
		}
		r = !fHaveResult ? kIOReturnTimeout : fResult != 0 ? kIOReturnError : kIOReturnSuccess;
		IOLockUnlock(fLock);
	}
	vchiq_release_service(fVCHIQ, fHandle);
	IOLockUnlock(fSendLock);
	if (r != kIOReturnSuccess) {
		IOLog("BCM2837HDMIAudio: message %d failed, %#x\n", m->type, r);
	}
	return r;
}

bool
BCM2837HDMIAudioEngine::openService(void)
{
	struct vchiq_service_params_kernel params;
	bzero(&params, sizeof(params));
	params.version = kAudsVersion;
	params.version_min = kAudsMinVersion;
	params.fourcc = VCHIQ_MAKE_FOURCC('A', 'U', 'D', 'S');
	params.callback = &BCM2837HDMIAudioEngine::serviceCallback;
	params.userdata = this;
	int err = vchiq_open_service(fVCHIQ, &params, &fHandle);
	if (err != 0) {
		IOLog("BCM2837HDMIAudio: the firmware has no audio service (%d)\n", err);
		return false;
	}
	short peer = 0;
	vchiq_get_peer_version(fVCHIQ, fHandle, &peer);
	fMaxPacket = peer >= 2 ? kAudsMaxPacket : 0;
	vchiq_release_service(fVCHIQ, fHandle);
	fOpen = true;

	struct vc_audio_msg m;
	bzero(&m, sizeof(m));
	m.type = kAudsOpen;
	if (sendMessage(&m, false) != kIOReturnSuccess) {
		closeService();
		return false;
	}
	return true;
}

void
BCM2837HDMIAudioEngine::closeService(void)
{
	struct vc_audio_msg m;
	bzero(&m, sizeof(m));
	m.type = kAudsClose;
	sendMessage(&m, true);
	IOLockLock(fSendLock);
	fOpen = false;
	vchiq_use_service(fVCHIQ, fHandle);
	vchiq_close_service(fVCHIQ, fHandle);
	IOLockUnlock(fSendLock);
}

// The firmware counts attenuation in 1/256 dB (bcm2835.h alsa2chip()); the
// control runs from -40 dB at 0 to 0 dB at 100.
IOReturn
BCM2837HDMIAudioEngine::sendControl(void)
{
	struct vc_audio_msg m;
	bzero(&m, sizeof(m));
	m.type = kAudsControl;
	m.control.dest = kAudsDestHDMI;
	// CHIP_MIN_VOLUME, what Linux sends for mute
	m.control.volume = fMute || fVolume <= 0 ? 26214 : (uint32_t)(kVolumeMax - fVolume) * 1024 / 10;
	return sendMessage(&m, true);
}

IOReturn
BCM2837HDMIAudioEngine::sendPeriod(const void *samples)
{
	struct vc_audio_msg m;
	bzero(&m, sizeof(m));
	m.type = kAudsWrite;
	m.write.count = kPeriodBytes;
	m.write.max_packet = (int16_t)fMaxPacket;
	m.write.cookie1 = AUDS_COOKIE1;
	m.write.cookie2 = AUDS_COOKIE2;

	IOLockLock(fLock);
	fInFlight += kPeriodBytes;
	IOLockUnlock(fLock);

	IOLockLock(fSendLock);
	vchiq_use_service(fVCHIQ, fHandle);
	int err = vchiq_queue_kernel_message(fVCHIQ, fHandle, &m, sizeof(m));
	if (err == 0 && fMaxPacket == 0) {
		err = vchiq_bulk_transmit(fVCHIQ, fHandle, samples, kPeriodBytes, NULL, VCHIQ_BULK_MODE_BLOCKING);
	} else {
		uint8_t *p = (uint8_t *)(uintptr_t)samples;
		for (uint32_t left = kPeriodBytes; err == 0 && left > 0; ) {
			uint32_t n = left < fMaxPacket ? left : fMaxPacket;
			err = vchiq_queue_kernel_message(fVCHIQ, fHandle, p, n);
			p += n;
			left -= n;
		}
	}
	vchiq_release_service(fVCHIQ, fHandle);
	IOLockUnlock(fSendLock);
	return err == 0 ? kIOReturnSuccess : kIOReturnIOError;
}

// ---------------------------------------------------------------- playback

void
BCM2837HDMIAudioEngine::feederEntry(void *arg, wait_result_t)
{
	((BCM2837HDMIAudioEngine *)arg)->feeder();
	thread_terminate(current_thread());
}

void
BCM2837HDMIAudioEngine::feeder(void)
{
	IOLockLock(fLock);
	while (fRunning) {
		if (fInFlight > (kHDMIAudioAhead - 1) * kPeriodBytes) {
			IOLockSleep(fLock, &fInFlight, THREAD_UNINT);
			continue;
		}
		uint32_t at = fPosition;
		IOLockUnlock(fLock);
		IOReturn r = sendPeriod(fSampleBuffer + at * kHDMIAudioBytesPerFrame);
		if (r != kIOReturnSuccess) {
			IOLog("BCM2837HDMIAudio: the firmware took no more samples\n");
		}
		at = (at + kHDMIAudioFramesPerPeriod) % kHDMIAudioFrames;
		fPosition = at;
		if (at == 0) {
			takeTimeStamp();
		}
		IOLockLock(fLock);
		if (r != kIOReturnSuccess) {
			break;
		}
	}
	fFeeding = false;
	IOLockWakeup(fLock, &fFeeding, false);
	IOLockUnlock(fLock);
}

IOReturn
BCM2837HDMIAudioEngine::performAudioEngineStart()
{
	fInFlight = 0;
	fPosition = 0;
	if (!openService()) {
		return kIOReturnNoDevice;
	}
	struct vc_audio_msg m;
	bzero(&m, sizeof(m));
	m.type = kAudsConfig;
	m.config.channels = kHDMIAudioChannels;
	m.config.samplerate = fRate;
	m.config.bps = 16;
	IOReturn r = sendControl();
	if (r == kIOReturnSuccess) {
		r = sendMessage(&m, true);
	}
	// Silence fills what stays ahead, so from its first COMPLETE on the ring
	// leaves at the rate it plays and the first loop is as long as the others.
	for (int i = 0; i < kHDMIAudioAhead && r == kIOReturnSuccess; i++) {
		r = sendPeriod(fSampleBuffer + kRingBytes);
	}
	if (r == kIOReturnSuccess) {
		bzero(&m, sizeof(m));
		m.type = kAudsStart;
		r = sendMessage(&m, false);
	}
	if (r == kIOReturnSuccess) {
		takeTimeStamp(false);
		fRunning = true;
		fFeeding = true;
		thread_t t;
		if (kernel_thread_start(&BCM2837HDMIAudioEngine::feederEntry, this, &t) == KERN_SUCCESS) {
			thread_deallocate(t);
			return kIOReturnSuccess;
		}
		fRunning = fFeeding = false;
		r = kIOReturnNoResources;
	}
	closeService();
	return r;
}

IOReturn
BCM2837HDMIAudioEngine::performAudioEngineStop()
{
	IOLockLock(fLock);
	fRunning = false;
	IOLockWakeup(fLock, &fInFlight, false);
	while (fFeeding) {
		IOLockSleep(fLock, &fFeeding, THREAD_UNINT);
	}
	IOLockUnlock(fLock);
	if (fOpen) {
		struct vc_audio_msg m;
		bzero(&m, sizeof(m));
		m.type = kAudsStop;
		sendMessage(&m, false);
		closeService();
	}
	return kIOReturnSuccess;
}

UInt32
BCM2837HDMIAudioEngine::getCurrentSampleFrame()
{
	return fPosition;
}

IOReturn
BCM2837HDMIAudioEngine::performFormatChange(IOAudioStream *, const IOAudioStreamFormat *,
    const IOAudioSampleRate *rate)
{
	if (rate != NULL) {
		if (rate->fraction != 0 || (rate->whole != 44100 && rate->whole != 48000)) {
			return kIOReturnUnsupported;
		}
		// Sent by performAudioEngineStart(); the family stops the engine
		// around a change.
		fRate = rate->whole;
	}
	return kIOReturnSuccess;
}

IOReturn
BCM2837HDMIAudioEngine::clipOutputSamples(const void *mixBuf, void *sampleBuf, UInt32 firstSampleFrame,
    UInt32 numSampleFrames, const IOAudioStreamFormat *streamFormat, IOAudioStream *)
{
	if (mixBuf == NULL || sampleBuf == NULL || streamFormat == NULL ||
	    streamFormat->fNumChannels != kHDMIAudioChannels || streamFormat->fBitDepth != 16 ||
	    firstSampleFrame >= kHDMIAudioFrames || numSampleFrames > kHDMIAudioFrames - firstSampleFrame) {
		return kIOReturnBadArgument;
	}
	const float *mix = (const float *)mixBuf + firstSampleFrame * kHDMIAudioChannels;
	int16_t *out = (int16_t *)sampleBuf + firstSampleFrame * kHDMIAudioChannels;
	// Kernel FP registers are not kept across a context switch (see
	// BCM2837PWMAudio.h), so no switch while they are in use.
	_disable_preemption();
	for (UInt32 i = 0; i < numSampleFrames * kHDMIAudioChannels; i++) {
		float f = mix[i];
		f = f > 1.0f ? 1.0f : f < -1.0f ? -1.0f : f;
		out[i] = (int16_t)(f * 32767.0f);
	}
	_enable_preemption();
	return kIOReturnSuccess;
}

IOReturn
BCM2837HDMIAudioEngine::volumeChanged(OSObject *target, IOAudioControl *, SInt32, SInt32 newValue)
{
	BCM2837HDMIAudioEngine *me = OSDynamicCast(BCM2837HDMIAudioEngine, target);
	if (me == NULL || newValue < 0 || newValue > kVolumeMax) {
		return kIOReturnBadArgument;
	}
	me->fVolume = newValue;
	return me->fOpen ? me->sendControl() : kIOReturnSuccess;
}

IOReturn
BCM2837HDMIAudioEngine::muteChanged(OSObject *target, IOAudioControl *, SInt32, SInt32 newValue)
{
	BCM2837HDMIAudioEngine *me = OSDynamicCast(BCM2837HDMIAudioEngine, target);
	if (me == NULL) {
		return kIOReturnBadArgument;
	}
	me->fMute = newValue != 0;
	return me->fOpen ? me->sendControl() : kIOReturnSuccess;
}
