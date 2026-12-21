#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Pack a matching H2 guest and load it through Linux remoteproc."""

import argparse
import hashlib
import re
import shlex
import subprocess
import sys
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
                        print(f"H2 and Zephyr running {build_id}", flush=True)
                        return
                    time.sleep(0.1)
                raise RuntimeError("ADSP boot fingerprint mismatch")
            except Exception:
                print(f"Previous firmware {previous}. Reboot to restore it.", file=sys.stderr)
                raise


def main():
    import inspect

    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("build", type=Path)
    parser.add_argument("--user", default="arduino")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--host")
    group.add_argument("--local", action="store_true")
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--mkmbn", type=Path, required=True)
    parser.add_argument("--qtestsign", type=Path, required=True)
    args = parser.parse_args()
    out = args.build / "zephyr"
    cfg = (out / ".config").read_text()
    match = re.search(
        r'^CONFIG_QRB2210_ADSP_BUILD_ID="([A-Za-z0-9_][A-Za-z0-9_-]{0,62})"$', cfg, re.M
    )
    if not match or match[1] == "unversioned":
        parser.error("set a unique CONFIG_QRB2210_ADSP_BUILD_ID")
    fp = match[1]
    unsigned = out / "adsp.mbn"
    signed = out / "adsp-signed.mbn"
    commands = [
        [
            sys.executable,
            args.mkmbn,
            unsigned,
            fp,
            args.build / "loadlinux.elf",
            out / "zephyr.elf",
            args.build / "span.elf",
        ],
        [sys.executable, args.qtestsign, "-v6", "adsp", unsigned, "-o", signed],
    ]
    for command in commands:
        print(shlex.join(map(str, command)), flush=True)
    print(f"Replace stock ADSP until reboot on {args.host or 'localhost'} with {fp}", flush=True)
    if args.dry_run:
        return
    for command in commands:
        subprocess.run(command, check=True)
    image = signed.read_bytes()
    digest = hashlib.sha256(image).hexdigest()
    code = (
        "import hashlib, sys\nfrom pathlib import Path\n"
        + inspect.getsource(uno_q_smem)
        + "\n"
        + inspect.getsource(load)
        + "\nload(sys.stdin.buffer.read(), *sys.argv[1:])"
    )
    command = ["timeout", "-k", "5", "45", "python3", "-c", code, digest, fp]
    if not args.local:
        remote = shlex.join(["sudo", "-n", *command])
        command = ["ssh", "-T", "-l", args.user, "--", args.host, remote]
    subprocess.run(command, input=image, check=True, timeout=60)


if __name__ == "__main__":
    main()
