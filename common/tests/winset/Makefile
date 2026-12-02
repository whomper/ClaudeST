# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# ui/winset.c, a program's set of windows, on the build machine: make test
CFLAGS := -O1 -Wall -Wextra -Istub -I../../ui -fsanitize=address,undefined
B      := build

$(B)/test_winset: test_winset.c ../../ui/winset.c ../../ui/winset.h stub/gem.h stub/alert.h
	@mkdir -p $(B)
	cc $(CFLAGS) -o $@ test_winset.c ../../ui/winset.c
test: $(B)/test_winset
	./$(B)/test_winset
clean:
	rm -rf $(B)
.PHONY: test clean
