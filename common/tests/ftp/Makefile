# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/ftp.c, the family's FTP client (EFTP's): its parsers and lists on the
# build machine. make test
CFLAGS := -O1 -Wall -Wextra -Wno-unused-parameter -Istub -I../../src
B      := build
SRC    := ../../src/ftp.c ../../src/conn.c ../../src/tls_none.c ../../src/util.c ../../src/charset.c ../../src/ctime.c

$(B)/test_ftp: test_ftp.c stubs.c script.h $(SRC) ../../src/ftp.h stub/plat.h
	@mkdir -p $(B)
	cc $(CFLAGS) -fsanitize=address,undefined -o $@ test_ftp.c $(SRC) stubs.c
test: $(B)/test_ftp
	./$(B)/test_ftp
clean:
	rm -rf $(B)
.PHONY: test clean
