/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * vdec.c - VDEC.OVL's decoding (vdec.h): FFmpeg's MOV demuxer on the
 * caller's byte source (an AVIOContext of our own: no protocols in the
 * build), its H.264 and AAC decoders, the sound made signed 16-bit and
 * interleaved here (no swresample).
 */
#include <string.h>
#include "libavformat/avformat.h"
#include "libavcodec/avcodec.h"
#include "libavutil/mem.h"
#include "vdec.h"

#define IOBUF 32768

struct VDEC {
	VDEC_READ read;
	void *u;
	long size, pos;
	AVIOContext *io;
	AVFormatContext *fmt;
	AVCodecContext *vc, *ac;
	int vi, ai;
	AVPacket *pkt;
	AVFrame *fr;
	short *pcm;
	long pcm_cap;
	int channels, draining, eof;
};

static void say(char *err, int errlen, const char *what, int e)
{
	char b[64];
	if (e < 0 && av_strerror(e, b, sizeof(b)) == 0)
		snprintf(err, (size_t)errlen, "%s: %s", what, b);
	else
		snprintf(err, (size_t)errlen, "%s", what);
}

static int io_read(void *opaque, uint8_t *buf, int n)
{
	VDEC *d = opaque;
	long got = d->read(d->u, d->pos, buf, n);
	if (got < 0)
		return AVERROR(EIO);
	if (got == 0)
		return AVERROR_EOF;
	d->pos += got;
	return (int)got;
}

static int64_t io_seek(void *opaque, int64_t off, int whence)
{
	VDEC *d = opaque;
	whence &= ~AVSEEK_FORCE;
	if (whence == AVSEEK_SIZE)
		return d->size >= 0 ? d->size : AVERROR(ENOSYS);
	if (whence == SEEK_CUR)
		off += d->pos;
	else if (whence == SEEK_END) {
		if (d->size < 0)
			return AVERROR(ENOSYS);
		off += d->size;
	}
	if (off < 0 || off > 0x7fffffffL)
		return AVERROR(EINVAL);
	d->pos = (long)off;
	return off;
}

static AVCodecContext *opener(AVStream *s, int fast, char *err, int errlen)
{
	const AVCodec *c = avcodec_find_decoder(s->codecpar->codec_id);
	AVCodecContext *x;
	int e;
	if (!c) {
		say(err, errlen, s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO ? "its pictures aren't H.264" :
				 "its sound isn't AAC", 0);
		return NULL;
	}
	x = avcodec_alloc_context3(c);
	if (!x) {
		say(err, errlen, "not enough memory", 0);
		return NULL;
	}
	avcodec_parameters_to_context(x, s->codecpar);
	x->pkt_timebase = s->time_base;
	if (fast)
		x->skip_loop_filter = AVDISCARD_ALL;
	e = avcodec_open2(x, c, NULL);
	if (e < 0) {
		say(err, errlen, s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO ? "its pictures can't be decoded" :
				 "its sound can't be decoded", e);
		avcodec_free_context(&x);
	}
	return x;
}

static long ms_of(VDEC *d, int si, int64_t ts)
{
	AVStream *s = d->fmt->streams[si];
	if (ts == AV_NOPTS_VALUE)
		return -1;
	if (s->start_time != AV_NOPTS_VALUE)
		ts -= s->start_time;
	return (long)av_rescale_q(ts, s->time_base, (AVRational){ 1, 1000 });
}

VDEC *vdec_open(VDEC_READ read, void *u, long size, int want, VDEC_INFO *info, char *err, int errlen)
{
	VDEC *d = av_mallocz(sizeof(*d));
	unsigned char *buf;
	int e;
	memset(info, 0, sizeof(*info));
	if (!d) {
		say(err, errlen, "not enough memory", 0);
		return NULL;
	}
	av_log_set_level(AV_LOG_QUIET);
	d->read = read;
	d->u = u;
	d->size = size;
	d->vi = d->ai = -1;
	buf = av_malloc(IOBUF);
	d->io = buf ? avio_alloc_context(buf, IOBUF, 0, d, io_read, NULL, io_seek) : NULL;
	d->fmt = avformat_alloc_context();
	d->pkt = av_packet_alloc();
	d->fr = av_frame_alloc();
	if (!d->io || !d->fmt || !d->pkt || !d->fr) {
		if (!d->io)
			av_free(buf);
		say(err, errlen, "not enough memory", 0);
		goto fail;
	}
	d->fmt->pb = d->io;
	d->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
	e = avformat_open_input(&d->fmt, NULL, NULL, NULL);
	if (e < 0) {
		say(err, errlen, "not an MP4", e);
		goto fail;
	}
	e = avformat_find_stream_info(d->fmt, NULL);
	if (e < 0) {
		say(err, errlen, "its index can't be read", e);
		goto fail;
	}
	if (want & VDEC_PICTURES)
		d->vi = av_find_best_stream(d->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
	if (want & VDEC_SOUND)
		d->ai = av_find_best_stream(d->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
	if (d->vi < 0 && d->ai < 0) {
		say(err, errlen, want & VDEC_PICTURES ? "no pictures in it" : "no sound in it", 0);
		goto fail;
	}
	if (d->vi >= 0 && !(d->vc = opener(d->fmt->streams[d->vi], want & VDEC_FAST, err, errlen)))
		goto fail;
	if (d->ai >= 0 && !(d->ac = opener(d->fmt->streams[d->ai], 0, err, errlen))) {
		if (d->vi < 0)
			goto fail;
		d->ai = -1;		/* (pictures without the sound: the caller is told by info) */
	}
	for (e = 0; e < (int)d->fmt->nb_streams; e++)
		d->fmt->streams[e]->discard = e == d->vi || e == d->ai ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
	if (d->vi >= 0) {
		AVStream *s = d->fmt->streams[d->vi];
		info->pictures = 1;
		info->w = d->vc->width;
		info->h = d->vc->height;
		if (s->avg_frame_rate.den && s->avg_frame_rate.num)
			info->fps_x100 = (long)av_rescale(s->avg_frame_rate.num, 100, s->avg_frame_rate.den);
	}
	if (d->ai >= 0) {
		info->sound = 1;
		info->rate = d->ac->sample_rate;
		d->channels = info->channels = d->ac->ch_layout.nb_channels > 1 ? 2 : 1;
	}
	if (d->fmt->duration != AV_NOPTS_VALUE && d->fmt->duration > 0)
		info->length_ms = (long)(d->fmt->duration / 1000);
	return d;
fail:
	vdec_close(d);
	return NULL;
}

/* the frame in d->fr, sound: made 16-bit, interleaved, at most 2 channels */
static int piece(VDEC *d, VDEC_OUT *o)
{
	AVFrame *f = d->fr;
	long n = f->nb_samples, i;
	int ch = d->channels, src = f->ch_layout.nb_channels, c;
	if (n * ch > d->pcm_cap) {
		short *p = av_realloc(d->pcm, (size_t)(n * ch) * sizeof(short));
		if (!p)
			return 0;
		d->pcm = p;
		d->pcm_cap = n * ch;
	}
	for (c = 0; c < ch; c++) {
		int sc = c < src ? c : src - 1;
		short *out = d->pcm + c;
		switch (f->format) {
		case AV_SAMPLE_FMT_FLTP: {
			const float *in = (const float *)f->extended_data[sc];
			for (i = 0; i < n; i++, out += ch) {
				/* (swresample's: times 32768, to the nearest, clipped) */
				float v = in[i] * 32768.0f;
				*out = (short)(v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 :
					       (int)(v < 0 ? v - 0.5f : v + 0.5f));
			}
			break;
		}
		case AV_SAMPLE_FMT_S16P: {
			const short *in = (const short *)f->extended_data[sc];
			for (i = 0; i < n; i++, out += ch)
				*out = in[i];
			break;
		}
		default:
			return 0;
		}
	}
	o->kind = VDEC_PIECE;
	o->pcm = d->pcm;
	o->frames = n;
	return 1;
}

int vdec_next(VDEC *d, VDEC_OUT *o, char *err, int errlen)
{
	for (;;) {
		AVCodecContext *x;
		int e, si;
		/* what the decoders have ready first */
		for (si = 0; si < 2; si++) {
			x = si ? d->ac : d->vc;
			if (!x)
				continue;
			av_frame_unref(d->fr);
			e = avcodec_receive_frame(x, d->fr);
			if (e == 0) {
				memset(o, 0, sizeof(*o));
				o->ms = ms_of(d, si ? d->ai : d->vi, d->fr->best_effort_timestamp);
				if (si)
					return piece(d, o) ? 1 : (say(err, errlen, "its sound is in a form not kept", 0), -1);
				o->kind = VDEC_PICTURE;
				for (e = 0; e < 3; e++) {
					o->plane[e] = d->fr->data[e];
					o->lines[e] = d->fr->linesize[e];
				}
				return 1;
			}
			if (e != AVERROR(EAGAIN) && e != AVERROR_EOF) {
				say(err, errlen, "it can't be decoded", e);
				return -1;
			}
		}
		if (d->eof)
			return 0;
		if (d->draining) {
			d->eof = 1;
			continue;
		}
		av_packet_unref(d->pkt);
		e = av_read_frame(d->fmt, d->pkt);
		if (e == AVERROR_EOF) {
			if (d->vc)
				avcodec_send_packet(d->vc, NULL);
			if (d->ac)
				avcodec_send_packet(d->ac, NULL);
			d->draining = 1;
			continue;
		}
		if (e < 0) {
			say(err, errlen, "it can't be read", e);
			return -1;
		}
		x = d->pkt->stream_index == d->vi ? d->vc : d->pkt->stream_index == d->ai ? d->ac : NULL;
		if (x) {
			e = avcodec_send_packet(x, d->pkt);
			if (e < 0 && e != AVERROR(EAGAIN) && e != AVERROR_INVALIDDATA) {
				say(err, errlen, "it can't be decoded", e);
				return -1;
			}
		}
	}
}

int vdec_seek(VDEC *d, long ms)
{
	int si = d->vi >= 0 ? d->vi : d->ai;
	AVStream *s = d->fmt->streams[si];
	int64_t ts = av_rescale_q(ms, (AVRational){ 1, 1000 }, s->time_base);
	if (s->start_time != AV_NOPTS_VALUE)
		ts += s->start_time;
	if (av_seek_frame(d->fmt, si, ts, AVSEEK_FLAG_BACKWARD) < 0)
		return 0;
	if (d->vc)
		avcodec_flush_buffers(d->vc);
	if (d->ac)
		avcodec_flush_buffers(d->ac);
	d->draining = d->eof = 0;
	return 1;
}

void vdec_close(VDEC *d)
{
	if (!d)
		return;
	avcodec_free_context(&d->vc);
	avcodec_free_context(&d->ac);
	if (d->fmt)
		avformat_close_input(&d->fmt);
	if (d->io) {
		av_freep(&d->io->buffer);
		avio_context_free(&d->io);
	}
	av_packet_free(&d->pkt);
	av_frame_free(&d->fr);
	av_free(d->pcm);
	av_free(d);
}
