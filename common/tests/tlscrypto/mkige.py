#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""ige_vec.h for test_tlscrypto.c: AES-256-IGE by hand over the
cryptography package's AES-ECB, for 3 keys and 16, 32, 48, 4096 and
65536 bytes. The key, the iv and the data are made from a seed as the test
makes them (fill() there, the same sums); each case's SHA-256 of the data
encrypted, and of the same data decrypted (as ciphertext), and the first
32 bytes of each. Run it again only if the cases change:

    python3 mkige.py > ige_vec.h
"""
import hashlib
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

SIZES = (16, 32, 48, 4096, 65536)
SEEDS = (1, 0x5a, 0xc3)


def fill(n, seed):
    # as test_tlscrypto.c's fill(): x = x * 69069 + seed, its top byte
    x = seed
    out = bytearray()
    for _ in range(n):
        x = (x * 69069 + seed) & 0xffffffff
        out.append(x >> 24)
    return bytes(out)


def ige(key, iv, data, enc):
    aes = Cipher(algorithms.AES(key), modes.ECB())
    f = (aes.encryptor() if enc else aes.decryptor())
    x, y = iv[:16], iv[16:]   # the previous ciphertext, the previous plaintext
    out = bytearray()
    for i in range(0, len(data), 16):
        b = data[i:i + 16]
        if enc:
            t = f.update(bytes(a ^ c for a, c in zip(b, x)))
            o = bytes(a ^ c for a, c in zip(t, y))
            x, y = o, b
        else:
            t = f.update(bytes(a ^ c for a, c in zip(b, y)))
            o = bytes(a ^ c for a, c in zip(t, x))
            x, y = b, o
        out += o
    return bytes(out)


print("/* made by mkige.py: AES-256-IGE by hand over the cryptography package's AES-ECB */")
print("static const struct { unsigned seed; unsigned long n; const char *enc, *dec, *enc32, *dec32; } ige_vec[] = {")
for seed in SEEDS:
    key = fill(32, seed + 100)
    iv = fill(32, seed + 200)
    for n in SIZES:
        d = fill(n, seed)
        e = ige(key, iv, d, True)
        p = ige(key, iv, d, False)
        assert ige(key, iv, e, False) == d
        print('\t{ %u, %u,\n\t  "%s",\n\t  "%s",\n\t  "%s",\n\t  "%s" },' % (
            seed, n, hashlib.sha256(e).hexdigest(), hashlib.sha256(p).hexdigest(), e[:32].hex(), p[:32].hex()))
print("};")
