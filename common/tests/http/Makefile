# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/http.c, the family's HTTP client, against a scripted stand-in network (the plat.h of
# tests/connslice): make test
CFLAGS := -O1 -Wall -Wextra -Wno-unused-parameter -I../connslice/stub -I../../src -I.
B      := build
SRC    := ../../src/http.c ../../src/conn.c ../../src/tls_none.c ../../src/util.c ../../src/inflate.c

$(B)/test_http: test_http.c hello_gz.h $(SRC) ../../src/http.h
	@mkdir -p $(B)
	cc $(CFLAGS) -fsanitize=address,undefined -o $@ test_http.c $(SRC)
test: $(B)/test_http
	./$(B)/test_http
clean:
	rm -rf $(B)
.PHONY: test clean
