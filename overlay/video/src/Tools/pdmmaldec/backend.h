// backend.h - the decoder under pdmmaldec's socket: MMAL on the board, libavcodec in the host test
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PDMMALDEC_BACKEND_H
#define PDMMALDEC_BACKEND_H

#include <stdint.h>

// one picture, NV12: the luma stays where the decoder left it, so it is not copied on its way out
typedef struct BEFrame {
	struct BEFrame *next;
	int64_t pts;
	uint32_t width, height, stride;         // stride of both planes, bytes
	const uint8_t *y;
	uint8_t *uv;
	void *owner;                            // the backend's
	void *buffer;
} BEFrame;

typedef struct BESession BESession;

// 0 with the decoder there, or an errno
int be_init(void (*log)(const char *fmt, ...));
const char *be_name(void);
int be_open(BESession **out, uint32_t width, uint32_t height);
// one access unit, Annex B. Waits for room in the decoder. 0 or an errno, after which the session is dead
int be_decode(BESession *s, const uint8_t *data, uint32_t len, int64_t pts);
// the next picture, in display order, waiting up to ms: NULL when there is none yet
BEFrame *be_take(BESession *s, int ms);
void be_release(BESession *s, BEFrame *f);
// every access unit sent so far comes out as frames on be_take(), which then needs no wait. The next
// one starts a new stream
int be_drain(BESession *s);
int be_failed(BESession *s);
void be_close(BESession *s);

#endif
