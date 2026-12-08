#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# Hatari 2.4.1 with an EtherNEC on the cartridge port (enec.c), for the
# driver's tests:   sh build.sh [DIR]   ->  DIR/build/src/hatari
# Needs git, cmake, a C compiler, SDL2's headers (libsdl2-dev), zlib.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
DIR=${1:-$HERE/build}
if [ ! -d "$DIR/hatari" ]; then
	git clone -q --depth 1 --branch v2.4.1 https://github.com/hatari/hatari.git "$DIR/hatari"
	cp "$HERE/enec.c" "$HERE/enec.h" "$DIR/hatari/src/cpu/"
	(cd "$DIR/hatari" && git apply "$HERE/hatari-2.4.1.patch")
fi
cp "$HERE/enec.c" "$HERE/enec.h" "$DIR/hatari/src/cpu/"
mkdir -p "$DIR/hatari/build"
cd "$DIR/hatari/build"
[ -f Makefile ] || cmake -DCMAKE_BUILD_TYPE=Release -DENABLE_SMALL_MEM=0 .. >/dev/null
make -j"$(nproc)" hatari >/dev/null
echo "$DIR/hatari/build/src/hatari"
