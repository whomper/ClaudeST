# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# a pane's list in columns (ui/listview.c) on the build machine, against
# stand-ins for gemui.h's drawing and panebar's bar, with
# AddressSanitizer: make test
CFLAGS := -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
          -Istub -I../../ui -I../../atari
build/test_listview: test_listview.c ../../ui/listview.c ../../ui/listview.h | build
	cc $(CFLAGS) -o $@ test_listview.c ../../ui/listview.c
build:
	mkdir -p $@
test: build/test_listview
	./build/test_listview
clean:
	rm -rf build
.PHONY: test clean
