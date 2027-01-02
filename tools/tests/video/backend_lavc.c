// backend_lavc.c - pdmmaldec's decoder replaced by libavcodec, for the test on the build machine. It behaves as
// the board's does: pictures come out late and in display order, and only a drain brings the last ones
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <libavcodec/avcodec.h>
#include "backend.h"

struct BESession { AVCodecContext *c; AVFrame *f; BEFrame *head, *tail; int failed; unsigned long aus; int out; };
static void (*say)(const char *fmt, ...);
int be_init(void (*log)(const char *fmt, ...)) { say = log; return 0; }
const char *be_name(void) { return "libavcodec (test)"; }
int be_failed(BESession *s) { return s->failed; }

static void collect(BESession *s)
{
	while (avcodec_receive_frame(s->c, s->f) == 0) {
		BEFrame *f = calloc(1, sizeof(*f));
		int w = s->f->width, h = s->f->height, st = (w + 31) & ~31;
		uint8_t *y = malloc(st * h);
		f->uv = malloc(st * ((h + 1) / 2));
		for (int r = 0; r < h; r++) memcpy(y + r * st, s->f->data[0] + r * s->f->linesize[0], w);
		for (int r = 0; r < (h + 1) / 2; r++)
			for (int x = 0; x < (w + 1) / 2; x++) {
				f->uv[r * st + 2 * x] = s->f->data[1][r * s->f->linesize[1] + x];
				f->uv[r * st + 2 * x + 1] = s->f->data[2][r * s->f->linesize[2] + x];
			}
		const char *off = getenv("BE_OFF"), *keep = getenv("BE_KEEP");   // samples moved, pictures lost at the end
		if (off) y[w / 2] += y[w / 2] < 128 ? atoi(off) : -atoi(off);
		if (keep && s->out++ >= atoi(keep)) { free(y); free(f); av_frame_unref(s->f); continue; }
		f->pts = s->f->pts; f->width = w; f->height = h; f->stride = st; f->y = y;
		if (s->tail) s->tail->next = f; else s->head = f;
		s->tail = f;
		av_frame_unref(s->f);
	}
}
int be_open(BESession **out, uint32_t w, uint32_t h)
{
	BESession *s = calloc(1, sizeof(*s));
	const AVCodec *c = avcodec_find_decoder(AV_CODEC_ID_H264);
	(void)w; (void)h;
	s->c = avcodec_alloc_context3(c);
	s->c->thread_count = 4;
	s->f = av_frame_alloc();
	*out = s;
	return avcodec_open2(s->c, c, NULL) < 0 ? EIO : 0;
}
int be_decode(BESession *s, const uint8_t *data, uint32_t len, int64_t pts)
{
	const char *die = getenv("BE_FAIL_AFTER");
	AVPacket *p = av_packet_alloc();
	if (die && s->aus++ >= strtoul(die, NULL, 0)) { s->failed = 1; av_packet_free(&p); return EIO; }
	av_new_packet(p, len);
	memcpy(p->data, data, len);
	p->pts = pts;
	avcodec_send_packet(s->c, p);
	av_packet_free(&p);
	collect(s);
	return 0;
}
BEFrame *be_take(BESession *s, int ms)
{
	BEFrame *f = s->head;
	(void)ms;
	if (f) { s->head = f->next; if (!s->head) s->tail = NULL; f->next = NULL; }
	return f;
}
void be_release(BESession *s, BEFrame *f) { (void)s; free((void *)f->y); free(f->uv); free(f); }
int be_drain(BESession *s) { avcodec_send_packet(s->c, NULL); collect(s); avcodec_flush_buffers(s->c); return 0; }
void be_close(BESession *s)
{
	BEFrame *f;
	while ((f = be_take(s, 0))) be_release(s, f);
	avcodec_free_context(&s->c); av_frame_free(&s->f); free(s);
}
