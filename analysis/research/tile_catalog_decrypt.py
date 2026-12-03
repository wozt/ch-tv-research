#!/usr/bin/env python3
"""Decrypt/encrypt the CHiQ U43H7L Netflix tile-catalog (APPCACHE partition).

Fully reverse engineered from WebUIService-0.3, TileManagerClient::GetNFXTiles.

File format:
  [0:4]    u32 version = 3
  [4:8]    u32 header1 size = 36
  [8:12]   magic = 00 00 00 01
  [12:44]  HMAC-SHA256 tag, key = SecretKey[16:48], msg = file[48:]
  [44:48]  u32 section2 size = 4 + 16 + len(ciphertext)
  [48:52]  magic = 00 00 00 01
  [52:68]  16-byte AES-CBC IV
  [68:]    AES-128-CBC ciphertext (PKCS7)

Keys (model-derived, NOT per-device):
  SecretKey = getSecretKey(modelName) = modelName padded to 48 chars
              repeating 'mstar'. For U43H7L:
              "U43H7Lmstarmstarmstarmstarmstarmstarmstarmstarmstarms"
  AES key   = SecretKey[0:16]  (AES-128-CBC)
  HMAC key  = SecretKey[16:48] (HMAC-SHA256)

Plaintext layout:
  [0:4]  u32 little-endian JSON length
  [4:]   JSON {"groups":[{"groupIndex":0,"groupType":"trifecta","tiles":[...]}]}

Usage:
  python3 tile_catalog_decrypt.py catalog.bin [-o tiles.json]   # decrypt
  python3 tile_catalog_decrypt.py tiles.json -e out.bin         # encrypt/forge
"""
import sys, json, hmac, hashlib, struct, os
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

MODEL = "U43H7L"
SECRET = (MODEL + "mstar" * 10)[:48].encode()
AES_KEY = SECRET[:16]
HMAC_KEY = SECRET[16:48]
MAGIC = b"\x00\x00\x00\x01"


def _pad(b: bytes) -> bytes:
    n = 16 - len(b) % 16
    return b + bytes([n]) * n


def _unpad(b: bytes) -> bytes:
    n = b[-1]
    return b[:-n] if 0 < n <= 16 else b


def decrypt(path: str) -> bytes:
    data = open(path, "rb").read()
    tag = data[12:44]
    assert hmac.new(HMAC_KEY, data[48:], hashlib.sha256).digest() == tag, "bad HMAC tag"
    iv, ct = data[52:68], data[68:]
    d = Cipher(algorithms.AES(AES_KEY), modes.CBC(iv)).decryptor()
    pt = _unpad(d.update(ct) + d.finalize())
    jlen = struct.unpack("<I", pt[:4])[0]
    return pt[4:4 + jlen]


def encrypt(json_bytes: bytes, iv: bytes | None = None) -> bytes:
    iv = iv or os.urandom(16)
    pt = struct.pack("<I", len(json_bytes)) + json_bytes
    ct = Cipher(algorithms.AES(AES_KEY), modes.CBC(iv)).encryptor()
    ct_bytes = ct.update(_pad(pt)) + ct.finalize()
    sec2 = MAGIC + iv + ct_bytes
    hdr1 = MAGIC + b"\x00" * 32          # tag placeholder
    out = struct.pack("<II", 3, 36) + hdr1 + struct.pack("<I", len(sec2)) + sec2
    tag = hmac.new(HMAC_KEY, out[48:], hashlib.sha256).digest()
    return out[:12] + tag + out[44:]


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "-e"]
    if "-e" in sys.argv:
        js = open(args[0], "rb").read()
        json.loads(js)
        blob = encrypt(js)
        open(args[1], "wb").write(blob)
        print(f"wrote {len(blob)} bytes -> {args[1]}")
    else:
        js = decrypt(args[0])
        json.loads(js)
        if "-o" in sys.argv:
            out = sys.argv[sys.argv.index("-o") + 1]
            open(out, "wb").write(js)
            print(f"{len(js)} bytes -> {out}")
        else:
            sys.stdout.buffer.write(js)
