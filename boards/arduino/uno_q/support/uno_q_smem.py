# SPDX-License-Identifier: Apache-2.0
"""Locate the UNO Q development channel in APPS to ADSP SMEM."""

import mmap
import struct

BASE = 0x46000000
SIZE = 0x200000
TOC = SIZE - 4096


def read_bytes(page, offset, size):
    # Unaligned accesses from libc memcpy can fault on Device mappings.
    return bytes(page[i] for i in range(offset, offset + size))


def partition(page):
    if read_bytes(page, TOC, 4) != b"$TOC":
        raise ValueError("missing SMEM table")
    count = int.from_bytes(read_bytes(page, TOC + 8, 4), "little")
    for i in range(min(count, 32)):
        off, size, _, a, b = struct.unpack("<IIIHH", read_bytes(page, TOC + 32 + i * 48, 16))
        if {a, b} != {0, 2}:
            continue
        if size < 32 or off % 4 or off + size > TOC:
            raise ValueError("bad SMEM extent")
        magic, first, second, actual, used, cached = struct.unpack(
            "<4sHHIII", read_bytes(page, off, 20)
        )
        if (magic, first, second, actual) != (b"$PRT", a, b, size):
            raise ValueError("bad SMEM partition")
        if used % 4 or not 32 <= used <= cached <= size:
            raise ValueError("invalid SMEM allocation limit")
        return off, used, cached
    raise ValueError("no ADSP partition")


def channel(page, build, preflight=False):
    base, used, cached = partition(page)
    pos = base + 32
    end = base + used
    while pos < end:
        if end - pos < 16:
            raise ValueError("truncated SMEM item")
        marker, item, length, pad, hdr = struct.unpack("<HHIHH", read_bytes(page, pos, 12))
        pos += 16 + hdr
        if marker != 0xA5A5 or pos % 4 or pos + length > end or pad > length:
            raise ValueError("bad SMEM item")
        if item == 510:
            if length - pad != 4096 or read_bytes(page, pos, 4) != b"UQ01":
                if preflight:
                    raise ValueError("SMEM item 510 already in use")
                return None
            expected = build.encode() + b"\0"
            if all(read_bytes(page, pos + n, len(expected)) == expected for n in (8, 72)):
                if preflight:
                    raise ValueError("build identifier already present in SMEM")
                return pos
            return None
        pos += length
    if preflight and cached - used < 4112:
        raise ValueError("no space for SMEM item 510")
    return None


def console(page, pos):
    length = int.from_bytes(read_bytes(page, pos + 4, 4), "little")
    return read_bytes(page, pos + 136, min(length, 888)).decode(errors="replace")


def mapping(memory, writable=False):
    return mmap.mmap(
        memory.fileno(),
        SIZE,
        access=mmap.ACCESS_WRITE if writable else mmap.ACCESS_READ,
        offset=BASE,
    )
