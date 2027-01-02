// backend_mmal.c - H.264 on the VideoCore of the Raspberry Pi 2B v1.2, 3B and 3B+: vc.ril.video_decode over MMAL and VCHIQ
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#if defined(__aarch64__) || defined(__arm64__)
#include <arm_neon.h>
#endif

#include "interface/mmal/mmal.h"
#include "interface/mmal/util/mmal_default_components.h"
#include "interface/mmal/util/mmal_util.h"
#include "interface/mmal/util/mmal_util_params.h"
#include "interface/mmal/vc/mmal_vc_api.h"

#include "backend.h"

enum {
	kInputs = 12,                   // compressed buffers in flight
	kInputBytes = 256 << 10,        // a large key frame takes several
	kMoreOutputs = 4,               // pictures on their way to a client while the decoder goes on
	kStallMs = 3000,                // no room and no picture for this long: the decoder is gone
	kIdleMs = 300,                  // a drain ends this long after the last picture
	kEosMs = 1000,
};

typedef struct {
	MMAL_POOL_T *pool;
	int held;                       // pictures out of it that a client still has
	int retired;
} OutPool;

struct BESession {
	MMAL_COMPONENT_T *c;
	MMAL_PORT_T *in, *out;
	MMAL_POOL_T *inPool;
	OutPool *outPool;
	MMAL_QUEUE_T *done;             // pictures and events from the output port, in order
	pthread_mutex_t lock;           // failed and the wakeups
	pthread_cond_t cond;
	unsigned gen;
	int failed;
	uint32_t w, h, stride, sliceH;
	BEFrame *head, *tail, *spare;
	uint64_t sent, got;             // since the stream started
	int eos;
};

static void (*say)(const char *fmt, ...);

int
be_init(void (*log)(const char *fmt, ...))
{
	say = log;
	// this connection stays open: the later ones share it, and only root can make one
	MMAL_STATUS_T st = mmal_vc_init();
	if (st != MMAL_SUCCESS) {
		say("no MMAL service on the VideoCore: %s", mmal_status_to_string(st));
		return ENXIO;
	}
	MMAL_COMPONENT_T *c = NULL;
	st = mmal_component_create(MMAL_COMPONENT_DEFAULT_VIDEO_DECODER, &c);
	if (st != MMAL_SUCCESS) {
		say("the firmware has no video decoder: %s", mmal_status_to_string(st));
		return ENODEV;
	}
	mmal_component_destroy(c);
	return 0;
}

const char *
be_name(void)
{
	return "VideoCore IV (MMAL)";
}

static void
wake(BESession *s, int failed)
{
	pthread_mutex_lock(&s->lock);
	s->gen++;
	if (failed)
		s->failed = 1;
	pthread_cond_broadcast(&s->cond);
	pthread_mutex_unlock(&s->lock);
}

static unsigned
generation(BESession *s)
{
	pthread_mutex_lock(&s->lock);
	unsigned g = s->gen;
	pthread_mutex_unlock(&s->lock);
	return g;
}

// until a callback has run since `gen` was read. 0 when ms went by first
static int
waitChange(BESession *s, unsigned gen, int ms)
{
	struct timeval now;
	struct timespec until;
	int rc = 0;

	gettimeofday(&now, NULL);
	until.tv_sec = now.tv_sec + ms / 1000;
	until.tv_nsec = (now.tv_usec + (ms % 1000) * 1000L) * 1000L;
	if (until.tv_nsec >= 1000000000L) {
		until.tv_sec++;
		until.tv_nsec -= 1000000000L;
	}
	pthread_mutex_lock(&s->lock);
	while (s->gen == gen && rc == 0)
		rc = pthread_cond_timedwait(&s->cond, &s->lock, &until);
	int changed = s->gen != gen;
	pthread_mutex_unlock(&s->lock);
	return changed;
}

// ---- callbacks, on the VCHIQ client's thread

static void
controlCB(MMAL_PORT_T *port, MMAL_BUFFER_HEADER_T *b)
{
	BESession *s = (BESession *)port->userdata;
	int failed = 0;

	if (b->cmd == MMAL_EVENT_ERROR) {
		say("the decoder reports: %s", mmal_status_to_string(*(MMAL_STATUS_T *)b->data));
		failed = 1;
	}
	mmal_buffer_header_release(b);
	wake(s, failed);
}

static void
inputCB(MMAL_PORT_T *port, MMAL_BUFFER_HEADER_T *b)
{
	BESession *s = (BESession *)port->userdata;

	mmal_buffer_header_release(b);
	wake(s, 0);
}

static void
outputCB(MMAL_PORT_T *port, MMAL_BUFFER_HEADER_T *b)
{
	BESession *s = (BESession *)port->userdata;

	mmal_queue_put(s->done, b);
	wake(s, 0);
}

// ---- the output side

static void
poolDrop(OutPool *p)
{
	if (p != NULL && p->retired && p->held == 0) {
		mmal_pool_destroy(p->pool);
		free(p);
	}
}

static void
poolRetire(BESession *s)
{
	if (s->outPool != NULL) {
		s->outPool->retired = 1;
		poolDrop(s->outPool);
		s->outPool = NULL;
	}
}

static int
giveOutputs(BESession *s)
{
	MMAL_BUFFER_HEADER_T *b;

	if (s->outPool == NULL || !s->out->is_enabled)
		return 0;
	while ((b = mmal_queue_get(s->outPool->pool->queue)) != NULL) {
		mmal_buffer_header_reset(b);
		b->cmd = 0;
		MMAL_STATUS_T st = mmal_port_send_buffer(s->out, b);
		if (st != MMAL_SUCCESS) {
			say("output buffer refused: %s", mmal_status_to_string(st));
			mmal_buffer_header_release(b);
			return EIO;
		}
	}
	return 0;
}

// the output port with the size in its format, I420, as the board gave it when the decoder was first measured
static int
startOutput(BESession *s)
{
	MMAL_STATUS_T st;
	MMAL_VIDEO_FORMAT_T *v = &s->out->format->es->video;

	s->out->format->encoding = MMAL_ENCODING_I420;
	s->out->format->encoding_variant = 0;
	if ((st = mmal_port_format_commit(s->out)) != MMAL_SUCCESS) {
		say("output format refused: %s", mmal_status_to_string(st));
		return EIO;
	}
	s->stride = v->width;
	s->sliceH = v->height;
	s->w = v->crop.width > 0 ? (uint32_t)v->crop.width : v->width;
	s->h = v->crop.height > 0 ? (uint32_t)v->crop.height : v->height;
	s->out->buffer_size = s->out->buffer_size_recommended > s->out->buffer_size_min ? s->out->buffer_size_recommended :
	    s->out->buffer_size_min;
	if (s->out->buffer_size < s->stride * s->sliceH * 3 / 2)
		s->out->buffer_size = s->stride * s->sliceH * 3 / 2;
	s->out->buffer_num = (s->out->buffer_num_recommended > s->out->buffer_num_min ? s->out->buffer_num_recommended :
	    s->out->buffer_num_min) + kMoreOutputs;

	OutPool *p = calloc(1, sizeof(*p));
	if (p == NULL || (p->pool = mmal_pool_create(s->out->buffer_num, s->out->buffer_size)) == NULL) {
		free(p);
		say("no memory for %u pictures of %u bytes", s->out->buffer_num, s->out->buffer_size);
		return ENOMEM;
	}
	s->outPool = p;
	if ((st = mmal_port_enable(s->out, outputCB)) != MMAL_SUCCESS) {
		say("output port not enabled: %s", mmal_status_to_string(st));
		return EIO;
	}
	return giveOutputs(s);
}

static int frameFrom(BESession *s, MMAL_BUFFER_HEADER_T *b);

// a new picture size, from the stream itself. Pictures of the old size that are still out keep their pool
static int
formatChanged(BESession *s, MMAL_BUFFER_HEADER_T *b)
{
	MMAL_EVENT_FORMAT_CHANGED_T *ev = mmal_event_format_changed_get(b);
	MMAL_STATUS_T st;
	int rc = EIO;

	if (ev == NULL) {
		mmal_buffer_header_release(b);
		return EIO;
	}
	if ((st = mmal_port_disable(s->out)) != MMAL_SUCCESS) {
		say("output port not disabled: %s", mmal_status_to_string(st));
	} else {
		uint32_t num = ev->buffer_num_recommended, size = ev->buffer_size_recommended;

		if ((st = mmal_format_full_copy(s->out->format, ev->format)) != MMAL_SUCCESS)
			say("new output format not taken: %s", mmal_status_to_string(st));
		else
			rc = 0;
		s->out->buffer_num = num;
		s->out->buffer_size = size;
	}
	mmal_buffer_header_release(b);
	// what the port gave back when it went off is still of the old size, and out of the old pool
	while ((b = mmal_queue_get(s->done)) != NULL) {
		if (rc != 0 || b->cmd != 0 || b->length == 0 || frameFrom(s, b) != 0)
			mmal_buffer_header_release(b);
	}
	if (rc != 0)
		return rc;
	poolRetire(s);
	rc = startOutput(s);
	if (rc == 0)
		say("pictures of %ux%u, %u bytes a row", s->w, s->h, s->stride);
	return rc;
}

static void
interleave(uint8_t *dst, const uint8_t *u, const uint8_t *v, uint32_t n)
{
	uint32_t i = 0;
#if defined(__aarch64__) || defined(__arm64__)
	for (; i + 16 <= n; i += 16) {
		uint8x16x2_t uv = { { vld1q_u8(u + i), vld1q_u8(v + i) } };
		vst2q_u8(dst + 2 * i, uv);
	}
#endif
	for (; i < n; i++) {
		dst[2 * i] = u[i];
		dst[2 * i + 1] = v[i];
	}
}

static void
freeFrame(BEFrame *f)
{
	free(f->uv);
	free(f);
}

static int
frameFrom(BESession *s, MMAL_BUFFER_HEADER_T *b)
{
	uint32_t ySize = s->stride * s->sliceH, ch = (s->h + 1) / 2, cs = s->stride / 2;
	BEFrame *f = s->spare;

	if (b->length < ySize + 2 * (cs * (s->sliceH / 2))) {
		say("picture of %u bytes, %ux%u needs %u", b->length, s->stride, s->sliceH, ySize * 3 / 2);
		return EIO;
	}
	if (f != NULL && f->stride != s->stride) {
		s->spare = f->next;
		freeFrame(f);
		f = NULL;
	} else if (f != NULL) {
		s->spare = f->next;
	}
	if (f == NULL) {
		if ((f = calloc(1, sizeof(*f))) == NULL || (f->uv = malloc((size_t)s->stride * (s->sliceH / 2 + 1))) == NULL) {
			free(f);
			return ENOMEM;
		}
	}
	mmal_buffer_header_mem_lock(b);
	const uint8_t *base = b->data + b->offset, *u = base + ySize, *v = u + cs * (s->sliceH / 2);
	for (uint32_t r = 0; r < ch; r++)
		interleave(f->uv + r * s->stride, u + r * cs, v + r * cs, cs);
	f->next = NULL;
	f->pts = b->pts;
	f->width = s->w;
	f->height = s->h;
	f->stride = s->stride;
	f->y = base;
	f->buffer = b;
	f->owner = s->outPool;
	s->outPool->held++;
	if (s->tail != NULL)
		s->tail->next = f;
	else
		s->head = f;
	s->tail = f;
	s->got++;
	return 0;
}

// what the output port has given back so far, onto the list
static int
collect(BESession *s)
{
	MMAL_BUFFER_HEADER_T *b;
	int rc = 0;

	while (rc == 0 && (b = mmal_queue_get(s->done)) != NULL) {
		if (b->cmd == MMAL_EVENT_FORMAT_CHANGED) {
			rc = formatChanged(s, b);
			continue;
		}
		if (b->cmd != 0) {
			mmal_buffer_header_release(b);
			continue;
		}
		if (b->flags & MMAL_BUFFER_HEADER_FLAG_EOS)
			s->eos = 1;
		if (b->length == 0 || (b->flags & MMAL_BUFFER_HEADER_FLAG_TRANSMISSION_FAILED) != 0)
			mmal_buffer_header_release(b);
		else if ((rc = frameFrom(s, b)) != 0)
			mmal_buffer_header_release(b);
	}
	if (rc == 0)
		rc = giveOutputs(s);
	if (rc != 0)
		wake(s, 1);
	return rc;
}

BEFrame *
be_take(BESession *s, int ms)
{
	for (;;) {
		unsigned gen = generation(s);
		BEFrame *f;

		if (!be_failed(s))
			collect(s);
		if ((f = s->head) != NULL) {
			s->head = f->next;
			if (s->head == NULL)
				s->tail = NULL;
			f->next = NULL;
			return f;
		}
		if (ms <= 0 || be_failed(s) || !waitChange(s, gen, ms))
			return NULL;
	}
}

void
be_release(BESession *s, BEFrame *f)
{
	OutPool *p = f->owner;

	mmal_buffer_header_mem_unlock(f->buffer);
	mmal_buffer_header_release(f->buffer);
	p->held--;
	poolDrop(p);
	f->next = s->spare;
	s->spare = f;
}

// ---- the input side

static MMAL_BUFFER_HEADER_T *
inputBuffer(BESession *s)
{
	for (;;) {
		unsigned gen = generation(s);
		MMAL_BUFFER_HEADER_T *b = mmal_queue_get(s->inPool->queue);

		if (b != NULL) {
			mmal_buffer_header_reset(b);
			b->cmd = 0;
			b->offset = 0;
			b->length = 0;
			b->flags = 0;
			b->pts = b->dts = MMAL_TIME_UNKNOWN;
			return b;
		}
		// the decoder is full: it needs its pictures taken to go on
		if (be_failed(s) || collect(s) != 0)
			return NULL;
		if (!waitChange(s, gen, kStallMs)) {
			say("the decoder took nothing for %d ms", kStallMs);
			wake(s, 1);
			return NULL;
		}
	}
}

static int
sendInput(BESession *s, MMAL_BUFFER_HEADER_T *b)
{
	MMAL_STATUS_T st = mmal_port_send_buffer(s->in, b);

	if (st == MMAL_SUCCESS)
		return 0;
	say("input buffer refused: %s", mmal_status_to_string(st));
	mmal_buffer_header_release(b);
	wake(s, 1);
	return EIO;
}

static int
sendData(BESession *s, const uint8_t *data, uint32_t len, int64_t pts)
{
	int first = 1;

	while (len > 0) {
		MMAL_BUFFER_HEADER_T *b = inputBuffer(s);
		if (b == NULL)
			return EIO;
		uint32_t n = len < b->alloc_size ? len : b->alloc_size;

		memcpy(b->data, data, n);
		b->length = n;
		b->pts = pts;
		if (first)
			b->flags |= MMAL_BUFFER_HEADER_FLAG_FRAME_START;
		data += n;
		len -= n;
		first = 0;
		if (len == 0)
			b->flags |= MMAL_BUFFER_HEADER_FLAG_FRAME_END;
		if (sendInput(s, b) != 0)
			return EIO;
	}
	return 0;
}

int
be_decode(BESession *s, const uint8_t *data, uint32_t len, int64_t pts)
{
	if (be_failed(s))
		return EIO;
	int rc = sendData(s, data, len, pts);
	if (rc == 0) {
		s->sent++;
		rc = collect(s);
	}
	return rc;
}

static int
startInput(BESession *s)
{
	MMAL_STATUS_T st = mmal_port_enable(s->in, inputCB);

	if (st != MMAL_SUCCESS) {
		say("input port not enabled: %s", mmal_status_to_string(st));
		return EIO;
	}
	return 0;
}

// Measured on a Pi 3: at the end-of-stream flag the VPU gives up the pictures it still holds, up to 28 of
// them. So the stream is first ended in its own words (an end of sequence, which makes the decoder put
// out all it was reordering) and the flag only goes in once no more pictures come
int
be_drain(BESession *s)
{
	static const uint8_t end[] = { 0, 0, 0, 1, 0x0a, 0, 0, 0, 1, 0x0b };
	MMAL_BUFFER_HEADER_T *b;
	int waited = 0;

	if (be_failed(s))
		return EIO;
	if (s->sent == 0)
		return 0;
	if (sendData(s, end, sizeof(end), MMAL_TIME_UNKNOWN) != 0)
		return EIO;
	while (s->got < s->sent) {
		unsigned gen = generation(s);
		if (collect(s) != 0)
			return EIO;
		if (s->got >= s->sent || !waitChange(s, gen, kIdleMs))
			break;
	}
	s->eos = 0;
	if ((b = inputBuffer(s)) == NULL)
		return EIO;
	b->flags = MMAL_BUFFER_HEADER_FLAG_EOS;
	if (sendInput(s, b) != 0)
		return EIO;
	while (!s->eos && waited < kEosMs) {
		unsigned gen = generation(s);
		if (collect(s) != 0)
			return EIO;
		if (!s->eos && !waitChange(s, gen, 50))
			waited += 50;
	}
	// a decoder that has seen the end takes no more until its ports restart
	if (mmal_port_disable(s->in) != MMAL_SUCCESS || mmal_port_disable(s->out) != MMAL_SUCCESS) {
		wake(s, 1);
		return EIO;
	}
	// the output port is off, so this only takes the pictures it gave back when it went
	if (collect(s) != 0)
		return EIO;
	if ((!s->out->is_enabled && mmal_port_enable(s->out, outputCB) != MMAL_SUCCESS) || giveOutputs(s) != 0 || startInput(s) != 0) {
		wake(s, 1);
		return EIO;
	}
	if (s->got < s->sent)
		say("%llu access units in, %llu pictures out", (unsigned long long)s->sent, (unsigned long long)s->got);
	s->sent = s->got = 0;
	return 0;
}

int
be_failed(BESession *s)
{
	pthread_mutex_lock(&s->lock);
	int f = s->failed;
	pthread_mutex_unlock(&s->lock);
	return f;
}

int
be_open(BESession **out, uint32_t width, uint32_t height)
{
	BESession *s = calloc(1, sizeof(*s));
	MMAL_STATUS_T st;
	int rc = EIO;

	*out = NULL;
	if (s == NULL)
		return ENOMEM;
	pthread_mutex_init(&s->lock, NULL);
	pthread_cond_init(&s->cond, NULL);
	if ((s->done = mmal_queue_create()) == NULL) {
		rc = ENOMEM;
		goto fail;
	}
	if ((st = mmal_component_create(MMAL_COMPONENT_DEFAULT_VIDEO_DECODER, &s->c)) != MMAL_SUCCESS) {
		say("decoder not created: %s", mmal_status_to_string(st));
		rc = st == MMAL_ENOMEM ? ENOMEM : EIO;
		goto fail;
	}
	s->in = s->c->input[0];
	s->out = s->c->output[0];
	s->c->control->userdata = s->in->userdata = s->out->userdata = (struct MMAL_PORT_USERDATA_T *)s;

	MMAL_ES_FORMAT_T *f = s->in->format;
	f->type = MMAL_ES_TYPE_VIDEO;
	f->encoding = MMAL_ENCODING_H264;
	f->flags |= MMAL_ES_FORMAT_FLAG_FRAMED;
	f->es->video.width = (width + 31) & ~31u;
	f->es->video.height = (height + 15) & ~15u;
	f->es->video.crop.width = (int32_t)width;
	f->es->video.crop.height = (int32_t)height;
	f->es->video.frame_rate.num = 0;        // the pictures carry the times of their access units
	f->es->video.frame_rate.den = 1;
	mmal_port_parameter_set_boolean(s->in, MMAL_PARAMETER_VIDEO_INTERPOLATE_TIMESTAMPS, MMAL_FALSE);
	if ((st = mmal_port_format_commit(s->in)) != MMAL_SUCCESS) {
		say("%ux%u refused: %s", width, height, mmal_status_to_string(st));
		rc = ENOTSUP;
		goto fail;
	}
	s->in->buffer_num = s->in->buffer_num_min > kInputs ? s->in->buffer_num_min : kInputs;
	s->in->buffer_size = s->in->buffer_size_min > kInputBytes ? s->in->buffer_size_min : kInputBytes;
	if ((s->inPool = mmal_pool_create(s->in->buffer_num, s->in->buffer_size)) == NULL) {
		rc = ENOMEM;
		goto fail;
	}
	if ((st = mmal_port_enable(s->c->control, controlCB)) != MMAL_SUCCESS) {
		say("control port not enabled: %s", mmal_status_to_string(st));
		goto fail;
	}
	if ((rc = startInput(s)) != 0 || (rc = startOutput(s)) != 0)
		goto fail;
	rc = EIO;
	if ((st = mmal_component_enable(s->c)) != MMAL_SUCCESS) {
		say("decoder not enabled: %s", mmal_status_to_string(st));
		goto fail;
	}
	*out = s;
	return 0;
fail:
	be_close(s);
	return rc;
}

// every picture has been released by now
void
be_close(BESession *s)
{
	MMAL_BUFFER_HEADER_T *b;
	BEFrame *f;

	if (s->c != NULL) {
		if (s->in != NULL && s->in->is_enabled)
			mmal_port_disable(s->in);
		if (s->out != NULL && s->out->is_enabled)
			mmal_port_disable(s->out);
		if (s->c->control->is_enabled)
			mmal_port_disable(s->c->control);
		if (s->c->is_enabled)
			mmal_component_disable(s->c);
	}
	while ((f = s->head) != NULL) {
		s->head = f->next;
		be_release(s, f);
	}
	while (s->done != NULL && (b = mmal_queue_get(s->done)) != NULL)
		mmal_buffer_header_release(b);
	if (s->c != NULL)
		mmal_component_destroy(s->c);
	poolRetire(s);
	if (s->inPool != NULL)
		mmal_pool_destroy(s->inPool);
	if (s->done != NULL)
		mmal_queue_destroy(s->done);
	while ((f = s->spare) != NULL) {
		s->spare = f->next;
		freeFrame(f);
	}
	pthread_cond_destroy(&s->cond);
	pthread_mutex_destroy(&s->lock);
	free(s);
}
