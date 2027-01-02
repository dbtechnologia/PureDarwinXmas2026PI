/*
 * Isochronous transfers for BCM2837DWC2: USB sound cards, headsets, cameras.
 *
 * The transaction rules (start-split and complete-split of isochronous
 * endpoints, 188 byte pieces, the DATA PIDs) follow FreeBSD's
 * sys/dev/usb/controller/dwc_otg.c (BSD-2-Clause) and USB 2.0 sections 5.9,
 * 5.12 and 11.21. The interfaces are Darwin's: IOUSBController::IsocIO() in,
 * IOUSBIsocCompletion out.
 *
 * An isochronous packet has a time and no second chance, so the interrupt
 * handler alone runs a stream; threads only queue transfers and take back the
 * finished ones. A stream borrows one of the split channels while it is open.
 * One always stays for keyboards and mice, which makes two streams at a time:
 * a headset plays and records.
 *
 * Times are microframes of HFNUM, 125 us, behind a high speed root port. A
 * periodic channel waits for a microframe of the parity in HCCHAR.ODDFRM, so
 * it can be armed two ahead at most. What lies further ahead waits for the
 * start-of-frame interrupt, which is on only while a stream is waiting.
 */
#include "BCM2837DWC2.h"

#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/usb/IOUSBController.h>

// A hub's translator takes and gives at most this much in a microframe.
static const uint32_t kPiece = 188;

struct DWC2IsocTransfer {
	DWC2IsocTransfer *next;
	IOMemoryDescriptor *client;
	IOUSBIsocFrame *frames;
	uint32_t count;
	uint32_t index;                 // the packet that is on its way
	uint32_t offset;                // of that packet, in the DMA memory
	IOUSBIsocCompletion completion;
	bool aborted;
	// DMA memory, kept with the stream for the next transfer of its size
	IOBufferMemoryDescriptor *memory;
	uint8_t *virt;
	uint64_t bus;
	uint32_t size;
};

// HCTSIZ counts and HCDMA addresses words, a packet can have any length.
static inline uint32_t
slotOf(const IOUSBIsocFrame *frame)
{
	return ((uint32_t)frame->frReqCount + 3) & ~3U;
}

static inline int32_t
ahead(uint32_t to, uint32_t from)
{
	return (int32_t)((to - from) << 18) >> 18; // 14 bits, signed
}

#pragma mark - Interrupt side, fStatusLock held

void
BCM2837DWC2::isocArm(DWC2IsocStream *s)
{
	const uint32_t chan = s->chan;
	DWC2IsocTransfer *t = s->head;
	const uint32_t length = t->frames[t->index].frReqCount;
	uint32_t size, packets = 1, pid = kHCPID_DATA0, hcsplt = 0;
	uint64_t dma = t->bus + t->offset;

	if (!s->split) {
		packets = length <= s->maxPacket ? 1 : (length + s->maxPacket - 1) / s->maxPacket;
		size = s->in ? packets * s->maxPacket : length;
		if (packets > 1) {
			pid = !s->in ? kHCPID_MDATA : packets == 2 ? kHCPID_DATA1 : kHCPID_DATA2;
		}
		// The device may send less than a whole packet, never more than
		// was asked for: the staging takes what would not fit.
		if (s->in && size > slotOf(&t->frames[t->index])) {
			dma = s->stagingBus;
		}
	} else if (s->in) {
		hcsplt = s->hcsplt | (s->state == DWC2IsocStream::kComplete ? kHCSPLT_COMPSPLT : 0);
		size = s->state == DWC2IsocStream::kComplete ? s->maxPacket : 0;
		// A piece can end on any byte, DMA starts on a word.
		dma = s->stagingBus;
	} else {
		const uint32_t rest = length - s->moved;

		size = rest > kPiece ? kPiece : rest;
		// Bits 14 and 15: middle 0, end 1, begin 2, all 3.
		const uint32_t position = s->moved == 0 ? (rest > kPiece ? 2 : 3) : (rest > kPiece ? 0 : 1);
		hcsplt = s->hcsplt | (position << 14);
		dma += s->moved;
	}

	regWrite(hcOffset(chan, kDWC2_HCSPLT), hcsplt);
	regWrite(hcOffset(chan, kDWC2_HCTSIZ), size | (packets << kHCTSIZ_PKTCNT_SHIFT) |
	    (pid << kHCTSIZ_PID_SHIFT));
	regWrite(hcOffset(chan, kDWC2_HCDMA), (uint32_t)dma);
	regWrite(hcOffset(chan, kDWC2_HCINT), kHCINT_ALL);
	regWrite(hcOffset(chan, kDWC2_HCINTMSK), kHCINT_CHHLTD);
	s->armedSize = size;
	s->armed = true;
	__asm__ volatile ("dsb sy" ::: "memory");
	regWrite(hcOffset(chan, kDWC2_HCCHAR), s->hcchar |
	    (packets << kHCCHAR_MULTICNT_SHIFT) |
	    ((s->frame & 1) ? kHCCHAR_ODDFRM : 0) | kHCCHAR_CHEN);
}

// Arms the stream for s->frame, or leaves it to the start-of-frame interrupt.
void
BCM2837DWC2::isocSchedule(DWC2IsocStream *s)
{
	const uint32_t now = regRead(kDWC2_HFNUM) & kHFNUM_MAX_FRNUM;
	int32_t distance = ahead(s->frame, now);

	while (distance < 1) {
		// Too late for this one. The next packet goes in the next interval.
		s->frame = (s->frame + s->interval) & kHFNUM_MAX_FRNUM;
		distance += (int32_t)s->interval;
		s->late++;
	}
	s->waiting = distance > 2;
	if (s->waiting) {
		regWrite(kDWC2_GINTSTS, kGINTSTS_SOF);
		regModify(kDWC2_GINTMSK, 0, kGINTSTS_SOF);
	} else {
		isocArm(s);
	}
}

void
BCM2837DWC2::isocPacketDone(DWC2IsocStream *s, uint32_t actual, IOReturn status)
{
	DWC2IsocTransfer *t = s->head;
	IOUSBIsocFrame *frame = &t->frames[t->index];

	frame->frActCount = actual > frame->frReqCount ? frame->frReqCount : actual;
	frame->frStatus = (UInt16)status;
	if (status != kIOReturnSuccess) {
		s->errors++;
	}
	t->offset += slotOf(frame);
	s->moved = 0;
	s->state = DWC2IsocStream::kStart;
	s->frame = (s->packetFrame + s->interval) & kHFNUM_MAX_FRNUM;
	if (++t->index == t->count) {
		s->head = t->next;
		if (s->head == NULL) {
			s->tail = NULL;
		}
		t->next = NULL;
		if (s->doneTail != NULL) {
			s->doneTail->next = t;
		} else {
			s->doneHead = t;
		}
		s->doneTail = t;
		thread_call_enter(s->deliver);
	}
	if (s->head != NULL) {
		isocSchedule(s);
		s->packetFrame = s->frame;
	} else {
		s->idle = true;
	}
}

// Returns false if the channel carries no stream.
bool
BCM2837DWC2::isocInterrupt(uint32_t chan)
{
	IOInterruptState istate = IOSimpleLockLockDisableInterrupt(fStatusLock);
	DWC2IsocStream *s = NULL;

	for (uint32_t i = 0; i < kDWC2IsocStreams; i++) {
		if (fIsoc[i].open && !fIsoc[i].closing && fIsoc[i].chan == chan) {
			s = &fIsoc[i];
		}
	}
	if (s == NULL) {
		IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);
		return false;
	}

	const uint32_t hcint = regRead(hcOffset(chan, kDWC2_HCINT));
	regWrite(hcOffset(chan, kDWC2_HCINT), hcint);
	if (!(hcint & kHCINT_CHHLTD) || !s->armed || s->head == NULL) {
		IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);
		return true;
	}
	s->armed = false;

	DWC2IsocTransfer *t = s->head;
	const uint32_t requested = t->frames[t->index].frReqCount;
	const uint32_t now = regRead(kDWC2_HFNUM) & kHFNUM_MAX_FRNUM;
	const bool failed = (hcint & (kHCINT_XACTERR | kHCINT_BBLERR | kHCINT_AHBERR | kHCINT_STALL)) != 0;

	if (!s->split) {
		if (hcint & kHCINT_XFERCOMP) {
			uint32_t moved = s->in ? channelInBytesDone(chan, s->armedSize) : requested;
			if (s->in && s->armedSize > slotOf(&t->frames[t->index])) {
				if (moved > requested) {
					moved = requested;
				}
				memcpy(t->virt + t->offset, s->staging, moved);
			}
			isocPacketDone(s, moved, kIOReturnSuccess);
		} else {
			// A frame overrun is a microframe that went by unused.
			isocPacketDone(s, 0, failed ? kIOReturnNotResponding : kIOReturnOverrun);
		}
	} else if (failed) {
		isocPacketDone(s, 0, kIOReturnNotResponding);
	} else if (s->state == DWC2IsocStream::kStart && !(hcint & (kHCINT_ACK | kHCINT_XFERCOMP))) {
		isocPacketDone(s, 0, kIOReturnOverrun);
	} else if (!s->in) {
		s->moved += s->armedSize;
		if (s->moved < requested) {
			// The rest in the microframes right after, or the hub drops it.
			s->frame = (now + 1) & kHFNUM_MAX_FRNUM;
			isocArm(s);
		} else {
			isocPacketDone(s, requested, kIOReturnSuccess);
		}
	} else if (s->state == DWC2IsocStream::kStart) {
		s->state = DWC2IsocStream::kComplete;
		s->frame = (s->frame + 2) & kHFNUM_MAX_FRNUM;
		if (ahead(s->frame, now) < 1) {
			s->frame = (now + 1) & kHFNUM_MAX_FRNUM;
		}
		isocArm(s);
	} else {
		bool more = false;

		if (hcint & kHCINT_XFERCOMP) {
			uint32_t piece = channelInBytesDone(chan, s->armedSize);
			if (piece > requested - s->moved) {
				piece = requested - s->moved;
			}
			memcpy(t->virt + t->offset + s->moved, s->staging, piece);
			s->moved += piece;
			// MDATA: the device's packet goes on. DATA0 was its end.
			more = channelNextPid(chan) != kHCPID_DATA0 && s->moved < requested;
		} else {
			more = (hcint & (kHCINT_NYET | kHCINT_FRMOVRUN)) != 0;
		}
		// Microframe 8 is the last in which the hub still holds a piece.
		if (more && ahead(now, s->packetFrame) < 8) {
			s->frame = (now + 1) & kHFNUM_MAX_FRNUM;
			isocArm(s);
		} else {
			isocPacketDone(s, s->moved, more && s->moved == 0 ? kIOReturnOverrun : kIOReturnSuccess);
		}
	}
	IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);
	return true;
}

// Start of a microframe, only while a stream waits for one.
void
BCM2837DWC2::isocStartOfFrame(void)
{
	IOInterruptState istate = IOSimpleLockLockDisableInterrupt(fStatusLock);
	bool waiting = false;

	regWrite(kDWC2_GINTSTS, kGINTSTS_SOF);
	for (uint32_t i = 0; i < kDWC2IsocStreams; i++) {
		DWC2IsocStream *s = &fIsoc[i];

		if (s->open && s->waiting && s->head != NULL) {
			isocSchedule(s);
			s->packetFrame = s->frame;
			waiting |= s->waiting;
		}
	}
	if (!waiting) {
		regModify(kDWC2_GINTMSK, kGINTSTS_SOF, 0);
	}
	IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);
}

#pragma mark - Thread side

bool
BCM2837DWC2::isocInit(void)
{
	void *virt = NULL;

	if (!allocateContiguousDMA(kDWC2IsocStreams * kDWC2IsocStagingSize,
	    "isochronous staging", &fIsocStaging, &virt, &fIsocStagingBus)) {
		return false;
	}
	for (uint32_t i = 0; i < kDWC2IsocStreams; i++) {
		DWC2IsocStream *s = &fIsoc[i];

		s->owner = this;
		s->staging = (uint8_t *)virt + i * kDWC2IsocStagingSize;
		s->stagingBus = fIsocStagingBus + i * kDWC2IsocStagingSize;
		s->deliver = thread_call_allocate_with_options(isocDeliverFired, s,
		    THREAD_CALL_PRIORITY_KERNEL_HIGH, (thread_call_options_t)0);
		if (s->deliver == NULL) {
			return false;
		}
	}
	return true;
}

static void
freeTransfer(DWC2IsocTransfer *t)
{
	t->memory->complete();
	t->memory->release();
	IOFree(t, sizeof(*t));
}

// Hands every finished transfer back, in the order they were queued.
void
BCM2837DWC2::isocDeliver(DWC2IsocStream *s)
{
	for (;;) {
		IOInterruptState istate = IOSimpleLockLockDisableInterrupt(fStatusLock);
		DWC2IsocTransfer *t = s->doneHead;
		const bool in = s->in;
		if (t != NULL) {
			s->doneHead = t->next;
			if (s->doneHead == NULL) {
				s->doneTail = NULL;
			}
		}
		IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);
		if (t == NULL) {
			return;
		}

		IOReturn status = t->aborted ? kIOReturnAborted : kIOReturnSuccess;
		uint32_t from = 0, to = 0, moved = 0;
		__asm__ volatile ("dsb sy" ::: "memory");
		for (uint32_t i = 0; i < t->count; i++) {
			IOUSBIsocFrame *frame = &t->frames[i];

			if (i >= t->index) {
				frame->frActCount = 0;
				frame->frStatus = (UInt16)kIOReturnAborted;
			}
			if (in && frame->frActCount != 0) {
				t->client->writeBytes(to, t->virt + from, frame->frActCount);
			}
			moved += frame->frActCount;
			from += slotOf(frame);
			to += frame->frReqCount;
		}
		t->client->release();
		t->client = NULL;

		IOUSBIsocCompletion completion = t->completion;
		istate = IOSimpleLockLockDisableInterrupt(fStatusLock);
		const bool keep = s->open && !s->closing && !t->aborted;
		if (keep) {
			t->next = s->spare;
			s->spare = t;
		}
		IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);
		if (!keep) {
			freeTransfer(t);
		}
		// One lost packet is a click, not the end of the stream: each
		// packet carries its own status.
		(*completion.action)(completion.target, completion.parameter, status, to - moved);
	}
}

void
BCM2837DWC2::isocDeliverFired(thread_call_param_t stream, thread_call_param_t)
{
	DWC2IsocStream *s = (DWC2IsocStream *)stream;
	s->deliverer = current_thread();
	s->owner->isocDeliver(s);
	s->deliverer = THREAD_NULL;
}

DWC2IsocStream *
BCM2837DWC2::isocFind(const DWC2Endpoint *ep)
{
	for (uint32_t i = 0; i < kDWC2IsocStreams; i++) {
		if (fIsoc[i].open && fIsoc[i].address == ep->devAddr &&
		    fIsoc[i].endpoint == ep->epNum && fIsoc[i].in == ep->epIsIn) {
			return &fIsoc[i];
		}
	}
	return NULL;
}

// fIsocLock held. Takes a channel from the split pool.
IOReturn
BCM2837DWC2::isocOpen(const DWC2Endpoint *ep, uint8_t interval, DWC2IsocStream **out)
{
	const bool highRoot = fRootSpeed == kUSBSpeedHigh;
	DWC2IsocStream *s = NULL;
	uint32_t open = 0;

	for (uint32_t i = 0; i < kDWC2IsocStreams; i++) {
		if (fIsoc[i].open) {
			open++;
		} else if (s == NULL) {
			s = &fIsoc[i];
		}
	}
	if (s == NULL || s->deliver == NULL ||
	    fNumChannels < kDWC2SplitFirst + kDWC2SplitChannels) {
		return kIOReturnNoResources;
	}
	if (interval < 1 || interval > 16) {
		interval = 1;
	}

	uint32_t chan = 0;
	// An interrupt endpoint has a channel for less than a millisecond.
	for (uint32_t tries = 0; chan == 0 && tries < 50; tries++) {
		IOInterruptState istate = IOSimpleLockLockDisableInterrupt(fStatusLock);
		for (uint32_t i = kDWC2SplitChannels; i-- > 1;) {
			if (!fSplitClaimed[i] && !fAsyncWedged[kDWC2SplitFirst + i]) {
				fSplitClaimed[i] = true;
				chan = kDWC2SplitFirst + i;
				break;
			}
		}
		if (chan != 0) {
			s->chan = chan;
			s->address = ep->devAddr;
			s->endpoint = ep->epNum;
			s->in = ep->epIsIn;
			s->maxPacket = ep->maxPacket;
			s->split = ep->speed != kUSBSpeedHigh && ep->splitHubAddr != 0 && highRoot;
			// 2^(bInterval - 1) microframes, or frames of eight
			s->interval = 1U << (interval - 1);
			if (ep->speed != kUSBSpeedHigh && highRoot) {
				s->interval <<= 3;
			}
			if (s->interval > 4096) {
				s->interval = 4096;     // HFNUM has 14 bits
			}
			s->hcchar = ((uint32_t)ep->devAddr << kHCCHAR_DEVADDR_SHIFT) |
			    ((uint32_t)ep->epNum << kHCCHAR_EPNUM_SHIFT) |
			    (ep->epIsIn ? kHCCHAR_EPDIR : 0) |
			    ((uint32_t)kHCCHAR_EPTYPE_ISOC << kHCCHAR_EPTYPE_SHIFT) |
			    ((uint32_t)ep->maxPacket & kHCCHAR_MPS_MASK);
			s->hcsplt = kHCSPLT_SPLTENA |
			    ((uint32_t)ep->splitHubAddr << kHCSPLT_HUBADDR_SHIFT) |
			    ((uint32_t)ep->splitHubPort << kHCSPLT_PRTADDR_SHIFT);
			s->head = s->tail = s->doneHead = s->doneTail = s->spare = NULL;
			s->state = DWC2IsocStream::kStart;
			s->moved = s->late = s->errors = 0;
			s->armed = s->waiting = s->closing = false;
			s->idle = true;
			s->open = true;
			regModify(kDWC2_HAINTMSK, 0, 1U << chan);
		}
		IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);
		if (chan == 0) {
			IOSleep(1);
		}
	}
	if (chan == 0) {
		return kIOReturnNoResources;
	}
	IOLog("BCM2837DWC2: isochronous %s of device %u endpoint %u: %u bytes every %u %s, "
	      "channel %u%s\n", ep->epIsIn ? "IN" : "OUT", ep->devAddr, ep->epNum,
	    ep->maxPacket, highRoot ? s->interval * 125 : s->interval,
	    highRoot ? "us" : "ms", chan, s->split ? ", through the hub" : "");
	*out = s;
	return kIOReturnSuccess;
}

IOReturn
BCM2837DWC2::isocSubmit(const DWC2Endpoint *ep, uint8_t interval, IOMemoryDescriptor *buffer,
    uint32_t count, IOUSBIsocFrame *frames, const IOUSBIsocCompletion *completion)
{
	uint32_t size = 0, length = 0;

	if (ep == NULL || buffer == NULL || frames == NULL || completion == NULL ||
	    completion->action == NULL || count == 0 || count > 1024 || ep->maxPacket == 0) {
		return kIOReturnBadArgument;
	}
	const uint32_t most = (ep->speed == kUSBSpeedHigh ? 3 : 1) * ep->maxPacket;
	for (uint32_t i = 0; i < count; i++) {
		if (frames[i].frReqCount > most) {
			return kIOReturnBadArgument;
		}
		size += slotOf(&frames[i]);
		length += frames[i].frReqCount;
	}
	if (length > buffer->getLength()) {
		return kIOReturnBadArgument;
	}
	if (fChannelWedged || fStopping) {
		return kIOReturnNotAttached;
	}
	if (fIsocLock == NULL) {
		return kIOReturnUnsupported;
	}
	size = size == 0 ? 4 : size;

	IOLockLock(fIsocLock);
	DWC2IsocStream *s = isocFind(ep);
	if (s != NULL && s->closing) {
		IOLockUnlock(fIsocLock);
		return kIOReturnAborted;
	}
	if (s == NULL) {
		IOReturn ret = isocOpen(ep, interval, &s);
		if (ret != kIOReturnSuccess) {
			IOLockUnlock(fIsocLock);
			return ret;
		}
	}

	// The memory of a finished transfer, or new.
	IOInterruptState istate = IOSimpleLockLockDisableInterrupt(fStatusLock);
	DWC2IsocTransfer *t = s->spare;
	if (t != NULL) {
		s->spare = t->next;
	}
	IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);
	if (t != NULL && t->size < size) {
		freeTransfer(t);
		t = NULL;
	}
	if (t == NULL) {
		void *virt = NULL;

		t = (DWC2IsocTransfer *)IOMalloc(sizeof(*t));
		if (t == NULL) {
			IOLockUnlock(fIsocLock);
			return kIOReturnNoMemory;
		}
		bzero(t, sizeof(*t));
		// Whole pages, so that packets of changing length find room.
		t->size = (uint32_t)round_page(size);
		if (!allocateContiguousDMA(t->size, "isochronous buffer", &t->memory, &virt, &t->bus)) {
			IOFree(t, sizeof(*t));
			IOLockUnlock(fIsocLock);
			return kIOReturnNoMemory;
		}
		t->virt = (uint8_t *)virt;
	}
	t->next = NULL;
	t->client = buffer;
	buffer->retain();
	t->frames = frames;
	t->count = count;
	t->index = t->offset = 0;
	t->aborted = false;
	t->completion = *completion;
	uint32_t from = 0, to = 0;
	for (uint32_t i = 0; i < count; i++) {
		if (!s->in && frames[i].frReqCount != 0) {
			buffer->readBytes(from, t->virt + to, frames[i].frReqCount);
		}
		from += frames[i].frReqCount;
		to += slotOf(&frames[i]);
		frames[i].frActCount = 0;
		frames[i].frStatus = (UInt16)kIOReturnNotReady;
	}

	istate = IOSimpleLockLockDisableInterrupt(fStatusLock);
	if (s->tail != NULL) {
		s->tail->next = t;
	} else {
		s->head = t;
	}
	s->tail = t;
	if (s->idle) {
		// A full speed frame begins with microframe 0. A few ahead leave
		// time to queue more before the first one is on its way.
		uint32_t frame = (regRead(kDWC2_HFNUM) & kHFNUM_MAX_FRNUM) + 4;
		if (s->interval >= 8 && fRootSpeed == kUSBSpeedHigh) {
			frame = (frame + 7) & ~7U;
		}
		s->frame = frame & kHFNUM_MAX_FRNUM;
		s->idle = false;
		isocSchedule(s);
		s->packetFrame = s->frame;
	}
	IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);
	IOLockUnlock(fIsocLock);
	return kIOReturnSuccess;
}

void
BCM2837DWC2::isocClose(uint8_t address, uint8_t endpoint, bool in)
{
	if (fIsocLock == NULL) {
		return;
	}
	IOLockLock(fIsocLock);
	for (uint32_t i = 0; i < kDWC2IsocStreams; i++) {
		DWC2IsocStream *s = &fIsoc[i];

		if (s->open && !s->closing && (address == 0 ||
		    (s->address == address && s->endpoint == endpoint && s->in == in))) {
			isocEnd(s);
		}
	}
	IOLockUnlock(fIsocLock);
}

// fIsocLock held, but not while completions run: they queue their next transfer,
// which a closing stream refuses. What is queued goes back as aborted, the
// channel to the pool.
void
BCM2837DWC2::isocEnd(DWC2IsocStream *s)
{
	IOInterruptState istate = IOSimpleLockLockDisableInterrupt(fStatusLock);
	s->closing = true;
	s->waiting = false;
	const bool armed = s->armed;
	s->armed = false;
	fPendingHcInt[s->chan] = 0;
	IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);

	if (armed) {
		uint32_t hcint = 0;
		haltChannel(s->chan, &hcint);
	}
	regWrite(hcOffset(s->chan, kDWC2_HCINTMSK), 0);
	regModify(kDWC2_HAINTMSK, 1U << s->chan, 0);
	clearHcInt(s->chan);

	istate = IOSimpleLockLockDisableInterrupt(fStatusLock);
	for (DWC2IsocTransfer *t = s->head; t != NULL; t = t->next) {
		t->aborted = true;
	}
	if (s->head != NULL) {
		if (s->doneTail != NULL) {
			s->doneTail->next = s->head;
		} else {
			s->doneHead = s->head;
		}
		s->doneTail = s->tail;
	}
	s->head = s->tail = NULL;
	DWC2IsocTransfer *spare = s->spare;
	s->spare = NULL;
	IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);

	while (spare != NULL) {
		DWC2IsocTransfer *next = spare->next;
		freeTransfer(spare);
		spare = next;
	}
	IOLockUnlock(fIsocLock);
	isocDeliver(s);
	// The thread call may still be inside the last completion, or be the one
	// that is closing.
	if (s->deliverer != current_thread()) {
		thread_call_cancel_wait(s->deliver);
	}
	IOLockLock(fIsocLock);

	if (s->late != 0 || s->errors != 0) {
		IOLog("BCM2837DWC2: isochronous %s of device %u closed: %u intervals missed, "
		      "%u packets failed\n", s->in ? "IN" : "OUT", s->address, s->late, s->errors);
	}
	istate = IOSimpleLockLockDisableInterrupt(fStatusLock);
	fSplitClaimed[s->chan - kDWC2SplitFirst] = false;
	s->open = false;
	s->closing = false;
	IOSimpleLockUnlockEnableInterrupt(fStatusLock, istate);
}
