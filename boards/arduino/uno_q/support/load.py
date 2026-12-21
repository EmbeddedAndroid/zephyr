#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Pack a matching H2 guest and load it through Linux remoteproc."""

import argparse
import getpass
import hashlib
import re
import secrets
import shlex
import shutil
import subprocess
import sys
from itertools import pairwise
from pathlib import Path

import uno_q_smem
from uno_q_smem import channel, mapping


def load(image, digest, build_id):
    import fcntl
    import os
    import tempfile
    import time

    if hashlib.sha256(image).hexdigest() != digest:
        raise ValueError("incomplete firmware transfer")
    board = Path("/proc/device-tree/compatible").read_bytes().split(b"\0")
    if b"arduino,imola" not in board:
        raise ValueError("expected Arduino UNO Q")
    with open("/run/uno-q-adsp.lock", "a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        (adsp,) = (
            p
            for p in Path("/sys/class/remoteproc").glob("remoteproc*")
            if (p / "name").read_text().strip() == "adsp"
        )
        state = adsp / "state"
        firmware = adsp / "firmware"
        previous = firmware.read_text().strip()
        status = state.read_text().strip()
        if status != "running" or previous != "qcom/qcm2290/adsp.mbn":
            raise RuntimeError("start from a normal boot with the stock ADSP running")
        target = Path("/lib/firmware") / f"uno-q-{build_id}.mbn"
        with open("/dev/mem", "rb", buffering=0) as memory, mapping(memory) as page:
            channel(page, build_id, preflight=True)
            with tempfile.NamedTemporaryFile(dir=target.parent) as tmp:
                tmp.write(image)
                tmp.flush()
                os.link(tmp.name, target)
            try:
                print("Stopping stock ADSP", flush=True)
                state.write_text("stop")
                if state.read_text().strip() != "offline":
                    raise RuntimeError("ADSP did not stop")
                firmware.write_text(target.name)
                print(f"Starting {target.name}", flush=True)
                state.write_text("start")
                for _ in range(50):
                    if (
                        state.read_text().strip() == "running"
                        and channel(page, build_id) is not None
                    ):
                        print(f"Zephyr running {build_id}", flush=True)
                        return
                    time.sleep(0.1)
                raise RuntimeError("ADSP boot fingerprint mismatch")
            except Exception:
                print(f"Previous firmware {previous}. Reboot to restore it.", file=sys.stderr)
                raise


def check_inputs(paths, build_id):
    from elftools.common.exceptions import ELFError
    from elftools.elf.elffile import ELFFile

    regions = []
    for path in paths:
        with path.open("rb") as stream:
            try:
                elf = ELFFile(stream)
                if elf.elfclass != 32 or not elf.little_endian or elf["e_machine"] != "EM_QDSP6":
                    raise ValueError(f"{path}: expected a Hexagon ELF32 image")
                found = False
                for segment in elf.iter_segments(type="PT_LOAD"):
                    data = segment.data()
                    size = segment["p_memsz"]
                    if len(data) != segment["p_filesz"] or len(data) > size:
                        raise ValueError(f"{path}: invalid load segment")
                    found |= build_id.encode() + b"\0" in data
                    start = segment["p_paddr"]
                    regions.append((start, start + size))
            except ELFError as error:
                raise ValueError(f"{path}: {error}") from error
            if not found:
                raise ValueError(f"{path}: missing build ID {build_id}")
    regions.sort()
    for (_, end), (start, _) in pairwise(regions):
        if end > start:
            raise ValueError(f"overlapping load segments at {start:#x}")


def main():
    import inspect

    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("build", type=Path)
    parser.add_argument("--adb", default="adb", help="path to Android Debug Bridge")
    parser.add_argument("--dev-id", help="ADB serial number")
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--qtestsign", type=Path, required=True)
    args = parser.parse_args()
    out = args.build / "zephyr"
    merge = args.qtestsign.with_name("merge.py")
    inputs = [args.build / "loadlinux.elf", out / "zephyr.elf", args.build / "span.elf"]
    for path, hint in (
        (out / ".config", "run west build"),
        (out / "zephyr.elf", "run west build"),
        (args.build / "loadlinux.elf", "run prepare.sh with H2_SRC and H2_TOOLS"),
        (args.build / "span.elf", "run span.sh"),
        (merge, "use the qtestsign checkout with merge.py"),
        (args.qtestsign, "check --qtestsign"),
    ):
        if not path.is_file():
            parser.error(f"missing {path}, {hint}")
    cfg = (out / ".config").read_text()
    match = re.search(
        r'^CONFIG_QRB2210_ADSP_BUILD_ID="([A-Za-z0-9_][A-Za-z0-9_-]{0,62})"$', cfg, re.M
    )
    if not match or match[1] == "unversioned":
        parser.error("set a unique CONFIG_QRB2210_ADSP_BUILD_ID")
    fp = match[1]
    try:
        check_inputs(inputs, fp)
    except ValueError as error:
        parser.error(str(error))
    unsigned = out / "adsp.elf"
    signed = out / "adsp-signed.mbn"
    commands = [
        [sys.executable, merge, *inputs, "-o", unsigned],
        [sys.executable, args.qtestsign, "-v6", "adsp", unsigned, "-o", signed],
    ]
    for command in commands:
        print(shlex.join(map(str, command)), flush=True)
    print(
        f"Replace stock ADSP until reboot on {args.dev_id or 'the selected ADB device'} with {fp}",
        flush=True,
    )
    if args.dry_run:
        return
    if not shutil.which(args.adb):
        parser.error(f"cannot find {args.adb}, install Android platform tools or set --adb")
    sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "scripts/west_commands"))
    from adb_transport import run_with_file

    for command in commands:
        subprocess.run(command, check=True)
    image = signed.read_bytes()
    digest = hashlib.sha256(image).hexdigest()
    remote = f"/tmp/zephyr-{secrets.token_hex(12)}.mbn"
    code = (
        "import hashlib, sys\nfrom pathlib import Path\n"
        + inspect.getsource(uno_q_smem)
        + "\n"
        + inspect.getsource(load)
        + "\nload(Path(sys.argv[1]).read_bytes(), *sys.argv[2:])"
    )
    command = [
        "sudo",
        "-k",
        "-S",
        "-p",
        "",
        "timeout",
        "-k",
        "5",
        "45",
        "python3",
        "-I",
        "-c",
        code,
        remote,
        digest,
        fp,
    ]

    def checked(cmd, **kwargs):
        return subprocess.run(cmd, check=True, timeout=60, **kwargs)

    if sys.stdin.isatty():
        password = getpass.getpass("UNO Q sudo password: ")
    else:
        password = sys.stdin.readline().rstrip("\n")
    if not password:
        parser.error("provide the board user's sudo password")

    result = run_with_file(
        checked,
        args.adb,
        args.dev_id,
        signed,
        remote,
        command,
        input=password + "\n",
        text=True,
        stdout=subprocess.PIPE,
    )
    print(result.stdout, end="")
    if f"Zephyr running {fp}" not in result.stdout.splitlines():
        raise SystemExit("No matching boot fingerprint from ADB. Reboot to restore stock firmware.")


if __name__ == "__main__":
    main()
