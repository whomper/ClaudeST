# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/repo.c, the Library's client: repotest (a script on stdin, a real
# server) and run.py's stand-in Library. make test
CFLAGS := -O1 -g -Wall -Wextra -Wno-unused-parameter -Istub -I../../src
B      := build
SRC    := ../../src/repo.c ../../src/ftp.c ../../src/conn.c ../../src/tls_none.c ../../src/util.c \
          ../../src/charset.c ../../src/ctime.c

$(B)/repotest: repotest.c posix.c $(SRC) ../../src/repo.h ../../src/ftp.h stub/plat.h
	@mkdir -p $(B)
	cc $(CFLAGS) -fsanitize=address,undefined -o $@ repotest.c posix.c $(SRC)
test: $(B)/repotest
	python3 run.py $(B)/repotest
clean:
	rm -rf $(B)
.PHONY: test clean
