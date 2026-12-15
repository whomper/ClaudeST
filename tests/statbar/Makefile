# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# the family's status bar (ui/statbar.c) on the build machine, against a
# stand-in screen, with AddressSanitizer: make test
CFLAGS := -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
          -Istub -I../../ui
build/test_statbar: test_statbar.c ../../ui/statbar.c ../../ui/statbar.h stub/gem.h stub/ui.h | build
	cc $(CFLAGS) -o $@ test_statbar.c ../../ui/statbar.c
build:
	mkdir -p $@
test: build/test_statbar
	./build/test_statbar
clean:
	rm -rf build
.PHONY: test clean
