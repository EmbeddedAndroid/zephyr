#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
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
from pathlib import Path

import uno_q_smem
from uno_q_smem import channel, mapping


def read_staged(path, expected_size):
    import os
    import stat

    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_NOCTTY)
    try:
        st = os.fstat(fd)
        if not stat.S_ISREG(st.st_mode) or st.st_size != expected_size:
            raise ValueError("unexpected staged firmware file")
        with os.fdopen(fd, "rb") as stream:
            fd = -1
            image = stream.read(expected_size + 1)
            if len(image) != expected_size:
                raise ValueError("staged firmware size changed")
            return image
    finally:
        if fd >= 0:
            os.close(fd)


def load(image, digest, build_id):
    import fcntl
    import os
    import signal
    import tempfile
    import time

    if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_-]{0,62}", build_id):
        raise ValueError("invalid build identifier")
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
            staged = None
            previous_handler = signal.signal(signal.SIGTERM, signal.default_int_handler)
            try:
                with tempfile.NamedTemporaryFile(dir=target.parent) as tmp:
                    tmp.write(image)
                    tmp.flush()
                    os.fsync(tmp.fileno())
                    staged = os.fstat(tmp.fileno())
                    os.link(tmp.name, target)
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
            except (Exception, KeyboardInterrupt):
                if staged and target.exists() and os.path.samestat(staged, target.stat()):
                    print(f"Previous firmware {previous}. Reboot to restore it.", file=sys.stderr)
                raise
            finally:
                signal.signal(signal.SIGTERM, previous_handler)
                # A timeout can interrupt link() before it returns to Python.
                if staged and target.exists() and os.path.samestat(staged, target.stat()):
                    target.unlink()


def main():
    import inspect

    root = Path(__file__).resolve().parents[4]
    sys.path.insert(0, str(root / "soc/qcom/qrb2210/tools"))
    from qrb2210_image import check_inputs

    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("build", type=Path)
    parser.add_argument("--adb", default="adb", help="path to Android Debug Bridge")
    parser.add_argument("--dev-id", help="ADB serial number")
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--h2", type=Path, required=True)
    parser.add_argument("--qtestsign", type=Path, required=True)
    args = parser.parse_args()
    out = args.build / "zephyr"
    merge = args.qtestsign.with_name("merge.py")
    inputs = [args.h2, out / "zephyr.elf", out / "pas" / "span.elf"]
    for path, hint in (
        (out / ".config", "run west build"),
        (out / "zephyr.elf", "run west build"),
        (args.h2, "check --h2"),
        (out / "pas" / "span.elf", "run west build"),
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
    unsigned = out / "pas" / "adsp.elf"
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
    sys.path.insert(0, str(root / "scripts/west_commands"))
    from adb_transport import staged_file

    for command in commands:
        subprocess.run(command, check=True)
    image = signed.read_bytes()
    digest = hashlib.sha256(image).hexdigest()
    remote = f"/tmp/zephyr-{secrets.token_hex(12)}.mbn"
    code = (
        "import hashlib, re, sys\nfrom pathlib import Path\n"
        + inspect.getsource(uno_q_smem)
        + "\n"
        + inspect.getsource(read_staged)
        + "\n"
        + inspect.getsource(load)
        + "\nload(read_staged(sys.argv[1], int(sys.argv[4])), *sys.argv[2:4])"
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
        str(len(image)),
    ]

    def checked(cmd, **kwargs):
        return subprocess.run(cmd, check=True, timeout=60, **kwargs)

    if sys.stdin.isatty():
        password = getpass.getpass("UNO Q sudo password: ")
    else:
        password = sys.stdin.readline().rstrip("\r\n")
    if not password:
        parser.error("provide the board user's sudo password")

    with staged_file(checked, args.adb, args.dev_id, signed, remote) as shell:
        # Older adbd versions can return success on a disconnected shell.
        reply = checked(
            [*shell, shlex.join(["sha256sum", remote])],
            stdin=subprocess.DEVNULL,
            text=True,
            stdout=subprocess.PIPE,
        )
        if reply.stdout.split() != [digest, remote]:
            raise SystemExit("ADB firmware transfer unconfirmed. Stock ADSP left running.")
        print(f"Verified ADB transfer of {fp}", flush=True)
        try:
            result = checked(
                [*shell, "-T", shlex.join(command)],
                input=password + "\n",
                text=True,
                stdout=subprocess.PIPE,
            )
        except subprocess.CalledProcessError as error:
            if error.stdout:
                print(error.stdout, end="", flush=True)
            raise
        print(result.stdout, end="", flush=True)
    if f"Zephyr running {fp}" not in result.stdout.splitlines():
        raise SystemExit("No matching boot fingerprint from ADB. Reboot to restore stock firmware.")


if __name__ == "__main__":
    main()
