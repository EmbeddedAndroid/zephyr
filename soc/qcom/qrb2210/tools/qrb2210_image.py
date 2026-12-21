# SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
# SPDX-License-Identifier: Apache-2.0
"""Validate QRB2210 H2, guest and PAS load ranges before merging."""

from itertools import pairwise

WINDOWS = ((0x51A00000, 0x52000000), (0x52000000, 0x53000000), (0x53400000, 0x535FE000))


def check_inputs(paths, build_id):
    from elftools.common.exceptions import ELFError
    from elftools.elf.elffile import ELFFile

    regions = []
    for idx, (path, (low, high)) in enumerate(zip(paths, WINDOWS, strict=True)):
        spans = []
        with path.open("rb") as stream:
            try:
                elf = ELFFile(stream)
                if elf.elfclass != 32 or not elf.little_endian or elf["e_machine"] != "EM_QDSP6":
                    raise ValueError(f"{path}: expected a Hexagon ELF32 image")
                if idx == 0 and elf["e_entry"] != low:
                    raise ValueError(f"{path}: invalid H2 entry")
                found = False
                for segment in elf.iter_segments(type="PT_LOAD"):
                    data = segment.data()
                    size = segment["p_memsz"]
                    if len(data) != segment["p_filesz"] or len(data) > size:
                        raise ValueError(f"{path}: invalid load segment")
                    marker = build_id.encode() + b"\0"
                    if idx == 1:
                        found |= b"QRB2210:" + marker in data
                    else:
                        found |= data.startswith(marker)
                    start = segment["p_paddr"]
                    if size:
                        spans.append((start, start + size))
            except ELFError as error:
                raise ValueError(f"{path}: {error}") from error
            if not spans:
                raise ValueError(f"{path}: no non-empty load segments")
            if not found:
                raise ValueError(f"{path}: missing build ID {build_id}")
            span_low = min(start for start, _ in spans)
            span_high = max(end for _, end in spans)
            if span_low < low or span_high > high:
                raise ValueError(f"{path}: outside firmware window")
            if idx == len(WINDOWS) - 1 and (span_low != low or span_high != high):
                raise ValueError(f"{path}: incomplete PAS coverage")
            regions.extend(spans)
    regions.sort()
    for (_, end), (start, _) in pairwise(regions):
        if end > start:
            raise ValueError(f"overlapping load segments at {start:#x}")
