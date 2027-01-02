// pdvideotest.c - decodes an H.264 file on the CPU and through the decoder daemon, compares every picture and times both
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// H.264 defines the decoded picture to the last bit, so the two must be equal. One line comes out, for the board's
// report and for tests:
//   video: chip ok pictures=90 different=0 chip_fps=113.0 cpu_fps=93.0
//   video: chip absent pictures=90 cpu_fps=93.0
// It exits 0 when the chip's pictures are right, 2 without a daemon, 1 otherwise.
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <libavcodec/avcodec.h>
#include <libavcodec/bsf.h>
#include <libavformat/avformat.h>
#include <libavutil/adler32.h>

#include "pdvideod_proto.h"

enum { kMax = 4096 };

typedef struct {
	uint32_t sum[kMax];
	int64_t pts[kMax];
	int n;
	double spent;
} Run;

static double
now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

// the picture as luma lines, then the two chroma planes interleaved, whatever the decoder's own layout
static void
note(Run *r, int64_t pts, int w, int h, const uint8_t *y, int ys, const uint8_t *u, const uint8_t *v, int cs, int step)
{
	uint8_t line[4096];
	uint32_t a = 1;

	if (r->n >= kMax || w > (int)sizeof(line))
		return;
	for (int i = 0; i < h; i++)
		a = av_adler32_update(a, y + (ptrdiff_t)i * ys, w);
	for (int i = 0; i < (h + 1) / 2; i++) {
		for (int x = 0; x < (w + 1) / 2; x++) {
			line[2 * x] = u[(ptrdiff_t)i * cs + x * step];
			line[2 * x + 1] = v[(ptrdiff_t)i * cs + x * step];
		}
		a = av_adler32_update(a, line, (w + 1) / 2 * 2);
	}
	r->pts[r->n] = pts;
	r->sum[r->n++] = a;
}

// packets of the video stream, to a file read once so the card's speed is not in the times
static AVPacket *packets[kMax];
static int nPackets;

static AVCodecParameters *
load(const char *path)
{
	AVFormatContext *fc = NULL;
	AVPacket *pkt = av_packet_alloc();
	AVCodecParameters *par;
	int s;

	if (pkt == NULL || avformat_open_input(&fc, path, NULL, NULL) < 0 || avformat_find_stream_info(fc, NULL) < 0 ||
	    (s = av_find_best_stream(fc, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0)) < 0 || (par = avcodec_parameters_alloc()) == NULL ||
	    avcodec_parameters_copy(par, fc->streams[s]->codecpar) < 0 || par->codec_id != AV_CODEC_ID_H264)
		return NULL;
	while (nPackets < kMax && av_read_frame(fc, pkt) >= 0) {
		if (pkt->stream_index == s)
			packets[nPackets++] = av_packet_clone(pkt);
		av_packet_unref(pkt);
	}
	av_packet_free(&pkt);
	avformat_close_input(&fc);
	return par;
}

static int
cpu(AVCodecParameters *par, Run *r)
{
	AVCodecContext *c = avcodec_alloc_context3(avcodec_find_decoder(AV_CODEC_ID_H264));
	AVFrame *f = av_frame_alloc();
	double t, noting = 0;

	if (c == NULL || f == NULL || avcodec_parameters_to_context(c, par) < 0)
		return -1;
	c->thread_count = 0;
	if (avcodec_open2(c, NULL, NULL) < 0)
		return -1;
	t = now();
	for (int i = 0; i <= nPackets; i++) {
		if (avcodec_send_packet(c, i < nPackets ? packets[i] : NULL) < 0)
			return -1;
		while (avcodec_receive_frame(c, f) == 0) {
			double before = now();
			if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P)
				return -1;
			note(r, f->pts, f->width, f->height, f->data[0], f->linesize[0], f->data[1], f->data[2], f->linesize[1], 1);
			noting += now() - before;
		}
	}
	r->spent = now() - t - noting;
	av_frame_free(&f);
	avcodec_free_context(&c);
	return 0;
}

static int
all(int fd, void *buf, size_t n, int writing)
{
	for (uint8_t *p = buf; n > 0;) {
		ssize_t k = writing ? write(fd, p, n) : read(fd, p, n);
		if (k < 0 && errno == EINTR)
			continue;
		if (k <= 0)
			return -1;
		p += k;
		n -= (size_t)k;
	}
	return 0;
}

static int
ask(int fd, uint32_t session, uint32_t op, const void *a, uint32_t an, const void *b, uint32_t bn, pdvd_resp_hdr_t *resp, uint8_t **data)
{
	pdvd_req_hdr_t h = { PDVD_MAGIC, op, session, an + bn };

	*data = NULL;
	if (all(fd, &h, sizeof(h), 1) < 0 || (an > 0 && all(fd, (void *)a, an, 1) < 0) || (bn > 0 && all(fd, (void *)b, bn, 1) < 0) ||
	    all(fd, resp, sizeof(*resp), 0) < 0 || resp->magic != PDVD_MAGIC || resp->payload_len > PDVD_MAX_PAYLOAD)
		return -1;
	if (resp->payload_len > 0 && ((*data = malloc(resp->payload_len)) == NULL || all(fd, *data, resp->payload_len, 0) < 0))
		return -1;
	return resp->status == 0 ? 0 : -1;
}

static int
pictures(Run *r, const uint8_t *data, uint32_t len)
{
	pdvd_frame_hdr_t f;

	while (len > 0) {
		if (len < sizeof(f))
			return -1;
		memcpy(&f, data, sizeof(f));
		data += sizeof(f);
		len -= sizeof(f);
		if (f.data_len > len || f.width == 0 || f.height == 0 || f.width > 4096 || f.height > 4096 || f.y_stride < f.width ||
		    f.uv_stride < f.width || (uint64_t)f.y_stride * f.height + (uint64_t)f.uv_stride * ((f.height + 1) / 2) > f.data_len)
			return -1;
		const uint8_t *uv = data + (size_t)f.y_stride * f.height;
		note(r, f.pts, f.width, f.height, data, f.y_stride, uv, uv + 1, f.uv_stride, 2);
		data += f.data_len;
		len -= f.data_len;
	}
	return 0;
}

// 1 without a daemon, -1 when it is there and fails
static int
chip(AVCodecParameters *par, Run *r)
{
	const char *path = getenv("PDVIDEOD_SOCK");
	struct sockaddr_un sa = { .sun_family = AF_UNIX };
	struct timeval limit = { 10, 0 };
	AVBSFContext *bsf;
	pdvd_resp_hdr_t resp;
	uint8_t *data;
	double t, noting = 0;
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);

	snprintf(sa.sun_path, sizeof(sa.sun_path), "%s", path != NULL ? path : PDVD_SOCKET_DEFAULT);
	if (fd < 0 || connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0)
		return 1;
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
	if (av_bsf_alloc(av_bsf_get_by_name("h264_mp4toannexb"), &bsf) < 0 || avcodec_parameters_copy(bsf->par_in, par) < 0 || av_bsf_init(bsf) < 0)
		return -1;
	pdvd_create_req_t cr = { 0x61766331u, (uint32_t)par->width, (uint32_t)par->height, (uint32_t)bsf->par_out->extradata_size };
	if (ask(fd, 0, PDVD_OP_CREATE_SESSION, &cr, sizeof(cr), bsf->par_out->extradata, cr.extradata_len, &resp, &data) < 0)
		return -1;
	free(data);
	uint32_t session = resp.aux;
	t = now();
	for (int i = 0; i <= nPackets; i++) {
		AVPacket *p = i < nPackets ? av_packet_clone(packets[i]) : NULL;
		if (av_bsf_send_packet(bsf, p) < 0)
			return -1;
		for (AVPacket *out = av_packet_alloc();; av_packet_unref(out)) {
			if (av_bsf_receive_packet(bsf, out) < 0) {
				av_packet_free(&out);
				break;
			}
			pdvd_decode_req_t dr = { out->pts, 0, (uint32_t)out->size };
			if (ask(fd, session, PDVD_OP_DECODE, &dr, sizeof(dr), out->data, (uint32_t)out->size, &resp, &data) < 0)
				return -1;
			double before = now();
			if (pictures(r, data, resp.payload_len) < 0)
				return -1;
			noting += now() - before;
			free(data);
		}
		av_packet_free(&p);
	}
	if (ask(fd, session, PDVD_OP_FLUSH, NULL, 0, NULL, 0, &resp, &data) < 0 || pictures(r, data, resp.payload_len) < 0)
		return -1;
	r->spent = now() - t - noting;
	free(data);
	ask(fd, session, PDVD_OP_DESTROY_SESSION, NULL, 0, NULL, 0, &resp, &data);
	close(fd);
	av_bsf_free(&bsf);
	return 0;
}

int
main(int argc, char **argv)
{
	static Run c, h;
	AVCodecParameters *par;
	int rc, different = 0;

	av_log_set_level(AV_LOG_ERROR);
	if (argc != 2) {
		fprintf(stderr, "usage: pdvideotest file.mp4\n");
		return 64;
	}
	if ((par = load(argv[1])) == NULL || nPackets == 0 || cpu(par, &c) < 0 || c.n == 0) {
		printf("video: file not decoded\n");
		return 1;
	}
	rc = chip(par, &h);
	if (rc == 1) {
		printf("video: chip absent pictures=%d cpu_fps=%.1f\n", c.n, c.n / c.spent);
		return 2;
	}
	for (int i = 0; i < c.n && i < h.n; i++)
		different += c.sum[i] != h.sum[i] || c.pts[i] != h.pts[i];
	different += abs(c.n - h.n);
	printf("video: chip %s pictures=%d different=%d chip_fps=%.1f cpu_fps=%.1f\n", rc < 0 ? "failed" : different ? "wrong" : "ok", h.n, different,
	    h.spent > 0 ? h.n / h.spent : 0, c.n / c.spent);
	return rc < 0 || different != 0;
}
