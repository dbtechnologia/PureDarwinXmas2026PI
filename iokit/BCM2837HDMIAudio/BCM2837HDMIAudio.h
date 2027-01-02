/*
 * IOAudioFamily device and engine for the sound of the HDMI output, on all
 * three boards. The HDMI block belongs to the VideoCore firmware, which mixes
 * PCM into it through its "AUDS" service over VCHIQ; the messages are those of
 * Linux drivers/staging/vc04_services/bcm2835-audio (vc_vchi_audioserv_defs.h,
 * bcm2835-vchiq.c, raspberrypi/linux rpi-6.6.y), and so is their order:
 * open, control, config, write, start, stop, close.
 *
 * Data path. IOAudioFamily mixes 32-bit float frames and calls
 * clipOutputSamples(), which writes signed 16-bit stereo into the ring. A
 * thread hands the ring to the firmware one period at a time, the next as
 * soon as a COMPLETE says one has been played, so kHDMIAudioAhead periods are
 * always with the firmware. The engine's position is therefore what has been
 * handed over, and the periods ahead are its output latency.
 *
 * Volume and mute are the firmware's own (the CONTROL message), so the samples
 * are never scaled here.
 */
#ifndef BCM2837HDMIAUDIO_H
#define BCM2837HDMIAUDIO_H

#include <IOKit/audio/IOAudioDefines.h>
#include <IOKit/audio/IOAudioDevice.h>
#include <IOKit/audio/IOAudioEngine.h>
#include <IOKit/audio/IOAudioStream.h>
#include <IOKit/audio/IOAudioLevelControl.h>
#include <IOKit/audio/IOAudioToggleControl.h>
#include <IOKit/IOLocks.h>
#include <kern/thread.h>

#include "BCM2837VCHIQ.h"

struct vc_audio_msg;

// 8192 frames (171 ms at 48 kHz) in 8 periods; three are with the firmware.
enum {
	kHDMIAudioFrames          = 8192,
	kHDMIAudioFramesPerPeriod = 1024,
	kHDMIAudioAhead           = 3,
	kHDMIAudioChannels        = 2,
	kHDMIAudioBytesPerFrame   = 4,
};

class BCM2837HDMIAudioDevice : public IOAudioDevice
{
	OSDeclareDefaultStructors(BCM2837HDMIAudioDevice)

public:
	virtual bool initHardware(IOService *provider) APPLE_KEXT_OVERRIDE;
};

class BCM2837HDMIAudioEngine : public IOAudioEngine
{
	OSDeclareDefaultStructors(BCM2837HDMIAudioEngine)

public:
	virtual bool initHardware(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void free() APPLE_KEXT_OVERRIDE;
	virtual IOReturn performAudioEngineStart() APPLE_KEXT_OVERRIDE;
	virtual IOReturn performAudioEngineStop() APPLE_KEXT_OVERRIDE;
	virtual UInt32 getCurrentSampleFrame() APPLE_KEXT_OVERRIDE;
	virtual IOReturn performFormatChange(IOAudioStream *stream, const IOAudioStreamFormat *format,
	    const IOAudioSampleRate *rate) APPLE_KEXT_OVERRIDE;
	virtual IOReturn clipOutputSamples(const void *mixBuf, void *sampleBuf, UInt32 firstSampleFrame,
	    UInt32 numSampleFrames, const IOAudioStreamFormat *streamFormat, IOAudioStream *stream) APPLE_KEXT_OVERRIDE;
	virtual bool driverDesiresHiResSampleIntervals(void) APPLE_KEXT_OVERRIDE { return false; }

private:
	// The AUDS service.
	bool openService(void);
	void closeService(void);
	IOReturn sendMessage(struct vc_audio_msg *m, bool wait);
	IOReturn sendControl(void);
	IOReturn sendPeriod(const void *samples);
	static int serviceCallback(struct vchiq_instance *instance, enum vchiq_reason reason,
	    struct vchiq_header *header, unsigned int handle, void *bulkUserdata);

	static void feederEntry(void *arg, wait_result_t wr);
	void feeder(void);

	static IOReturn volumeChanged(OSObject *target, IOAudioControl *control, SInt32 oldValue, SInt32 newValue);
	static IOReturn muteChanged(OSObject *target, IOAudioControl *control, SInt32 oldValue, SInt32 newValue);

	struct vchiq_instance *fVCHIQ;
	unsigned int fHandle;
	bool     fOpen;
	uint32_t fMaxPacket;        // 0: the firmware wants bulk transfers

	uint8_t *fSampleBuffer;     // s16 stereo, kHDMIAudioFrames frames, then one silent period
	uint32_t fRate;
	SInt32   fVolume;
	bool     fMute;

	IOLock  *fSendLock;         // one message with its data at a time
	IOLock  *fLock;             // what follows
	bool     fHaveResult;
	int32_t  fResult;
	int32_t  fInFlight;         // bytes the firmware has not played yet
	bool     fRunning;
	bool     fFeeding;          // the feeder thread exists
	volatile uint32_t fPosition;    // frame up to which the ring was handed over
};

#endif
