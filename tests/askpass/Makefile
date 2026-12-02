# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# The family's password prompt (ui/askpass.c) with the builder (ui/dlgbuild.c), the dialog loop
# (ui/dialog.c) and its fields (ui/field.c) on the build machine, against the Settings test's
# stand-in AES, with AddressSanitizer and UndefinedBehaviorSanitizer: make test
CFLAGS := -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
          -I../settings/stub -I../settings -I../../ui -I../../atari
B      := build
SRC    := test_askpass.c ../settings/aes_stub.c ../../ui/askpass.c ../../ui/dlgbuild.c ../../ui/dialog.c \
          ../../ui/field.c ../../ui/eye.c
HDR    := ../settings/aes_stub.h ../../ui/askpass.h ../../ui/dlgbuild.h ../../ui/dialog.h ../../ui/field.h

$(B)/test_askpass: $(SRC) $(HDR) | $(B)
	cc $(CFLAGS) -Wl,--wrap=free -Wl,--wrap=objc_draw -o $@ $(SRC)
$(B):
	mkdir -p $@
test: $(B)/test_askpass
	./$(B)/test_askpass
clean:
	rm -rf $(B)
.PHONY: test clean
