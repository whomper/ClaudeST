# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# ui/tcpix.c: a picture's 5-6-5 and 32-bit pixels made each true-colour screen's form, byte by byte: make test
CFLAGS := -O1 -g -std=gnu99 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined -I../../ui
B      := build

$(B)/test_tcpix: test_tcpix.c ../../ui/tcpix.c ../../ui/tcpix.h
	@mkdir -p $(B)
	cc $(CFLAGS) -o $@ test_tcpix.c ../../ui/tcpix.c
test: $(B)/test_tcpix
	./$(B)/test_tcpix
clean:
	rm -rf $(B)
.PHONY: test clean
