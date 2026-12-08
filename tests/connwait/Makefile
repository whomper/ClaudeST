# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# conn_waiting (TLS.OVL 1.24's time): the bytes come and not yet read on a
# plain connection, its own buffer's and the stack's (net_avail), and the
# same program without net_avail (conn.c's weak reference), on the build
# machine: make test. tls_waiting's own: tests/tlsfiles, ahead
CFLAGS := -O1 -Wall -Wextra -Wno-unused-parameter -Istub -I../../src
B      := build
SRC    := ../../src/conn.c ../../src/tls_none.c ../../src/util.c

$(B)/test_connwait: test_connwait.c $(SRC) stub/plat.h
	@mkdir -p $(B)
	cc $(CFLAGS) -fsanitize=address,undefined -o $@ test_connwait.c $(SRC)
$(B)/test_connwait_noavail: test_connwait.c $(SRC) stub/plat.h
	@mkdir -p $(B)
	cc $(CFLAGS) -DNO_AVAIL -fsanitize=address,undefined -o $@ test_connwait.c $(SRC)
test: $(B)/test_connwait $(B)/test_connwait_noavail
	./$(B)/test_connwait
	./$(B)/test_connwait_noavail
clean:
	rm -rf $(B)
.PHONY: test clean
