Project Nayuki's QR Code generator library, its C version
(github.com/nayuki/QR-Code-generator, c/qrcodegen.c at commit 9a217d4,
SHA-256 6a2b9cc65176f2345dde260c74b6d352627e8a0a6385d086ae0e9c5d0913c70c),
MIT licence: LICENSE.txt, its notice as it stands at the top of that file.

None of its files is kept here: common/src/qr.c is a port of it, with the
notice at its top, cut to byte mode, error correction level M and versions
1 to 10, and made for the 68000 (no multiply or divide in a loop, no float,
no malloc; the field's products from log and antilog tables). Its codes are
Nayuki's own, module for module: common/tests/qr checks them against
Nayuki's python version (qrcodegen), python's qrcode and zbarimg.
Taken 12 Dec 2026 for EChat's QR sign-in.
