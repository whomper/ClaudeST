# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# FFmpeg's files in VDEC.OVL (vdecovl/Makefile, tests/vdec's host build): what the MOV
# demuxer, the H.264 and AAC decoders and their parsers bring (README.md says how the list was made)
FF_SRC := \
  libavcodec/aac_ac3_parser.c libavcodec/aac_parser.c libavcodec/aac/aacdec.c \
  libavcodec/aac/aacdec_ac.c libavcodec/aac/aacdec_float.c libavcodec/aac/aacdec_lpd.c \
  libavcodec/aac/aacdec_tab.c libavcodec/aac/aacdec_usac.c libavcodec/aacps_common.c \
  libavcodec/aacps_float.c libavcodec/aacpsdsp_float.c libavcodec/aacsbr.c libavcodec/aactab.c \
  libavcodec/ac3_channel_layout_tab.c libavcodec/adts_header.c libavcodec/allcodecs.c \
  libavcodec/atsc_a53.c libavcodec/avcodec.c libavcodec/bitstream_filters.c libavcodec/bsf.c \
  libavcodec/cabac.c libavcodec/cbrt_data.c libavcodec/codec_desc.c libavcodec/codec_par.c \
  libavcodec/decode.c libavcodec/encode.c libavcodec/error_resilience.c libavcodec/get_buffer.c \
  libavcodec/golomb.c libavcodec/h2645_parse.c libavcodec/h2645_sei.c libavcodec/h2645_vui.c \
  libavcodec/h2645data.c libavcodec/h264_cabac.c libavcodec/h264_cavlc.c libavcodec/h264_direct.c \
  libavcodec/h264_loopfilter.c libavcodec/h264_mb.c libavcodec/h264_parse.c libavcodec/h264_parser.c \
  libavcodec/h264_picture.c libavcodec/h264_ps.c libavcodec/h264_refs.c libavcodec/h264_sei.c \
  libavcodec/h264_slice.c libavcodec/h264chroma.c libavcodec/h264data.c libavcodec/h264dec.c \
  libavcodec/h264dsp.c libavcodec/h264idct.c libavcodec/h264pred.c libavcodec/h264qpel.c \
  libavcodec/h274.c libavcodec/kbdwin.c libavcodec/lcevcdec.c libavcodec/mathtables.c \
  libavcodec/me_cmp.c libavcodec/mpeg4audio.c libavcodec/mpeg4audio_sample_rates.c \
  libavcodec/mpegaudiotabs.c libavcodec/options.c libavcodec/packet.c libavcodec/parser.c \
  libavcodec/parsers.c libavcodec/profiles.c libavcodec/raw.c libavcodec/refstruct.c \
  libavcodec/sbrdsp.c libavcodec/simple_idct.c libavcodec/sinewin.c libavcodec/startcode.c \
  libavcodec/threadprogress.c libavcodec/to_upper4.c libavcodec/utils.c libavcodec/videodsp.c \
  libavcodec/vlc.c libavformat/allformats.c libavformat/avformat.c libavformat/avio.c \
  libavformat/aviobuf.c libavformat/demux.c libavformat/demux_utils.c libavformat/dovi_isom.c \
  libavformat/format.c libavformat/id3v1.c libavformat/id3v2.c libavformat/isom.c \
  libavformat/isom_tags.c libavformat/metadata.c libavformat/mov.c libavformat/mov_chan.c \
  libavformat/mov_esds.c libavformat/options.c libavformat/protocols.c libavformat/qtpalette.c \
  libavformat/replaygain.c libavformat/riff.c libavformat/riffdec.c libavformat/seek.c \
  libavformat/url.c libavformat/utils.c libavutil/aes.c libavutil/aes_ctr.c \
  libavutil/ambient_viewing_environment.c libavutil/avsscanf.c libavutil/avstring.c \
  libavutil/bprint.c libavutil/buffer.c libavutil/channel_layout.c libavutil/cpu.c libavutil/crc.c \
  libavutil/dict.c libavutil/display.c libavutil/dovi_meta.c libavutil/encryption_info.c \
  libavutil/error.c libavutil/eval.c libavutil/file_open.c libavutil/film_grain_params.c \
  libavutil/float_dsp.c libavutil/frame.c libavutil/hwcontext.c libavutil/iamf.c libavutil/imgutils.c \
  libavutil/log.c libavutil/log2_tab.c libavutil/mastering_display_metadata.c libavutil/mathematics.c \
  libavutil/mem.c libavutil/opt.c libavutil/parseutils.c libavutil/pixdesc.c libavutil/random_seed.c \
  libavutil/rational.c libavutil/reverse.c libavutil/samplefmt.c libavutil/sha.c \
  libavutil/spherical.c libavutil/stereo3d.c libavutil/time.c libavutil/timecode.c \
  libavutil/timestamp.c libavutil/tx.c libavutil/tx_double.c libavutil/tx_float.c \
  libavutil/tx_int32.c libavutil/utils.c libavutil/video_enc_params.c
