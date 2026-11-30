#!/usr/bin/env python3
"""Regenerate the committed seeds from seed.s's assembled output (seed.elf / seed.text.bin, built with
`clang --target=armv6k-none-eabi -c seed.s && ld.lld -N -z nognustack -Ttext=0x00100000 -e _start`).
Usage: gen_seeds.py <mayhem dir>"""
import struct, sys
from pathlib import Path

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
text = (here / "seed.text.bin").read_bytes()

def put(target, name, data):
    d = out / target / "testsuite"
    d.mkdir(parents=True, exist_ok=True)
    (d / name).write_bytes(data)

put("rom_elf", "seed.elf", (here / "seed.elf").read_bytes())

# 3DSX: header (0x20), 3 reloc headers, code segment, no rodata/data, then relocations.
# One absolute relocation patches the `absptr` word (offset of msg in text -> rebased address).
absptr = text.index(struct.pack("<I", 0x00100000 + text.index(b"panda seed")))
code = bytearray(text)
struct.pack_into("<I", code, absptr, text.index(b"panda seed"))  # segment-relative before rebasing
hdr = b"3DSX" + struct.pack("<HHII", 0x20, 8, 0, 0) + struct.pack("<IIII", len(code), 0, 0, 0)
relochdrs = struct.pack("<II", 1, 0) + struct.pack("<II", 0, 0) * 2
relocs = struct.pack("<HH", absptr // 4, 1)
put("rom_3dsx", "seed.3dsx", hdr + relochdrs + bytes(code) + relocs)

# PICA shader blobs (format documented in mayhem/harnesses/pica_shader.cpp).
def shader(code, descs, entry=0, floats=(), inputs=()):
    w = [len(code) | (len(descs) << 12), entry, 0, 0, 0, 0, 0]
    w += code + descs
    w += [0, len(floats)] + list(floats)
    w += list(inputs)
    return struct.pack("<%dI" % len(w), *w)

ONE = 0x3F0000  # f24 1.0
SWZ = 0x1B << 5 | 0xF  # identity swizzle xyzw for src1, full dest mask
# opcodes: ADD=0x00 MUL=0x08 MOV=0x13 END=0x22 ; dest o0 = 0x00, src v0 = 0x00, v1 = 0x01
def fmt1(op, dst, src1, src2, desc=0):
    return (op << 26) | (dst << 21) | (src1 << 12) | (src2 << 7) | desc
desc = 0xF | (0x1B << 5) | (0x1B << 14)
put("pica_shader", "add.bin", shader([fmt1(0x00, 0, 0, 1), 0x22 << 26], [desc], inputs=[ONE] * 8))
put("pica_shader", "mul.bin", shader([fmt1(0x08, 0, 0, 1), 0x22 << 26], [desc], inputs=[ONE] * 8))
put("pica_shader", "mov.bin", shader([fmt1(0x13, 0, 0x20, 0), 0x22 << 26], [desc],
                                     floats=[ONE, ONE, ONE]))

# NCCH (CXI) and NCSD seeds, following src/core/loader/ncch.cpp / ncsd.cpp. Layout (media unit 0x200):
#   0x000 NCCH header (magic at 0x100, NoCrypto flag) | 0x200 ExHeader (0x400) | 0x600 ExeFS header |
#   0x800 ExeFS ".code" = text page (seed.text.bin, linked at 0x00100000) + rodata page + data page.
# Variant 2 sets the ExHeader "compressed code" flag and stores .code reverse-LZ77 compressed, as
# CartLZ77::decompress (src/core/loader/lz77.cpp) expects.
MU = 0x200
PAGE = 0x1000
PROGRAM_ID = 0x000400000F800100
TEXT, RODATA, DATA = 0x00100000, 0x00101000, 0x00102000

def blz_compress(d):
    """Backward LZ77 as decoded by CartLZ77::decompress: literals plus distance-3 back-references
    (enough for the zero padding), whole buffer compressed (stopIndex = 0)."""
    rd, pos = bytearray(), len(d)  # rd = compressed bytes in decode (descending address) order
    while pos > 0:
        ctrl_at, ctrl = len(rd), 0
        rd.append(0)
        for bit in range(8):
            if pos == 0:
                break
            n = 0
            while n < 18 and pos - n > 0 and pos - n + 2 < len(d) and d[pos - 1 - n] == d[pos - 1 - n + 3]:
                n += 1
            if n >= 3:
                v = (n - 3) << 12  # offset field 0 -> distance 3
                rd += bytes([v >> 8, v & 0xFF])
                ctrl |= 0x80 >> bit
                pos -= n
            else:
                rd.append(d[pos - 1])
                pos -= 1
        rd[ctrl_at] = ctrl
    stream = bytes(reversed(rd))
    size = len(stream) + 8
    assert size <= len(d)
    return stream + struct.pack("<II", (8 << 24) | size, len(d) - size)

def blz_decompress(inp):  # Python port of CartLZ77::decompress, to check the encoder
    n = len(inp)
    top, diff = struct.unpack_from("<II", inp, n - 8)
    D = n + diff
    out = bytearray(D); out[:n] = inp
    o, i, stop = D, n - (top >> 24), n - (top & 0xFFFFFF)
    while i > stop:
        i -= 1; c = inp[i]
        for _ in range(8):
            if i <= stop or o <= 0: break
            if c & 0x80:
                i -= 2
                v = inp[i] | inp[i + 1] << 8
                ln, off = (v >> 12) + 3, (v & 0xFFF) + 2
                for _ in range(ln):
                    assert o + off < D
                    out[o - 1] = out[o + off]; o -= 1
            else:
                i -= 1; out[o - 1] = inp[i]; o -= 1
            c = (c << 1) & 0xFF
    return bytes(out)

def ncch(compressed):
    code = text.ljust(PAGE, b"\0") + b"\0" * PAGE * 2  # text, rodata, data: one page each
    exefs_code = blz_compress(code) if compressed else code
    if compressed:
        assert blz_decompress(exefs_code) == code
    ex = bytearray(0x400)
    ex[0:8] = b"p3dsseed"
    ex[0xD] = 1 if compressed else 0
    struct.pack_into("<III", ex, 0x10, TEXT, 1, len(text))
    struct.pack_into("<I", ex, 0x1C, 0x4000)  # stack size
    struct.pack_into("<III", ex, 0x20, RODATA, 1, 0)
    struct.pack_into("<III", ex, 0x30, DATA, 1, 0)
    struct.pack_into("<I", ex, 0x3C, 0)  # bss size
    struct.pack_into("<Q", ex, 0x1C8, PROGRAM_ID)  # jump ID
    exefs = bytearray(0x200)
    exefs[0:8] = b".code\0\0\0"
    struct.pack_into("<II", exefs, 8, 0, len(exefs_code))
    exefs += exefs_code
    exefs += b"\0" * (-len(exefs) % MU)
    body = bytes(ex) + bytes(exefs)
    total = 0x200 + len(body)
    h = bytearray(0x200)
    h[0x100:0x104] = b"NCCH"
    struct.pack_into("<I", h, 0x104, total // MU)
    struct.pack_into("<Q", h, 0x108, PROGRAM_ID)  # partition ID
    struct.pack_into("<Q", h, 0x118, PROGRAM_ID)
    struct.pack_into("<I", h, 0x180, 0x400)  # ExHeader size
    h[0x18F] = 0x4 | 0x2  # NoCrypto, no RomFS mount
    struct.pack_into("<II", h, 0x1A0, 0x600 // MU, len(exefs) // MU)  # ExeFS offset/size
    return bytes(h) + body

def ncsd(part):
    h = bytearray(0x200)  # partition 0 right after the header (media unit 1)
    h[0x100:0x104] = b"NCSD"
    struct.pack_into("<I", h, 0x104, (len(h) + len(part)) // MU)
    struct.pack_into("<Q", h, 0x108, PROGRAM_ID)
    struct.pack_into("<II", h, 0x120, len(h) // MU, len(part) // MU)
    return bytes(h) + part

for comp, name in ((False, "seed"), (True, "seed-lz77")):
    part = ncch(comp)
    put("rom_cxi", name + ".cxi", part)
    put("rom_3ds", name + ".3ds", ncsd(part))
