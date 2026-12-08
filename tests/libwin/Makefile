# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# The media library window's logic (ui/libwin.c), the podcasts' source
# (ui/libpod.c) and the podcasts' files and feeds (src/pod.c, src/rss.c),
# under AddressSanitizer: make test
B     := build
LIB   := ../../ui/libwin.c ../../ui/libpod.c ../../src/medialib.c ../../src/libjf.c ../../src/json.c \
	 ../../src/pod.c ../../src/rss.c ../../src/charset.c ../../src/bidi.c
HDR   := ../../ui/libwin.h ../../ui/libpod.h ../../src/medialib.h ../../src/libjf.h ../../src/json.h \
	 ../../src/pod.h ../../src/rss.h
CF    := -O1 -g -Wall -Wextra -I../../src -I../../ui -fsanitize=address,undefined

$(B)/test_libwin: test_libwin.c $(LIB) $(HDR) | $(B)
	cc $(CF) -o $@ test_libwin.c $(LIB)
$(B)/test_pod: test_pod.c ../../src/pod.c ../../src/medialib.c ../../src/charset.c ../../src/bidi.c $(HDR) | $(B)
	cc $(CF) -o $@ test_pod.c ../../src/pod.c ../../src/medialib.c ../../src/charset.c ../../src/bidi.c
$(B)/test_rss: test_rss.c ../../src/rss.c ../../src/charset.c ../../src/bidi.c $(HDR) | $(B)
	cc $(CF) -o $@ test_rss.c ../../src/rss.c ../../src/charset.c ../../src/bidi.c
$(B):
	mkdir -p $@
test: $(B)/test_libwin $(B)/test_pod $(B)/test_rss
	./$(B)/test_pod
	./$(B)/test_rss
	./$(B)/test_libwin
clean:
	rm -rf $(B)
.PHONY: test clean
