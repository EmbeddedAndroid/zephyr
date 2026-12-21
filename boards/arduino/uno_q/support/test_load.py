# SPDX-License-Identifier: Apache-2.0

import hashlib
import runpy
import struct
import subprocess
import sys
from pathlib import Path
from unittest.mock import patch

import pytest

with patch.object(sys, "path", [str(Path(__file__).parent), *sys.path]):
    loader = runpy.run_path(str(Path(__file__).with_name("load.py")))
image = b"sample"
digest = hashlib.sha256(image).hexdigest()


def test_short_transfer():
    with pytest.raises(ValueError, match="incomplete"):
        loader["load"](image[:-1], digest, "test")


@pytest.fixture
def command(tmp_path, monkeypatch):
    out = tmp_path / "zephyr"
    out.mkdir()
    (out / ".config").write_text('CONFIG_QRB2210_ADSP_BUILD_ID="test"\n')
    monkeypatch.setattr(
        sys,
        "argv",
        [
            "load.py",
            str(tmp_path),
            "--host",
            "uno-q.local",
            "--user",
            "demo",
            "--mkmbn",
            "pack.py",
            "--qtestsign",
            "sign.py",
        ],
    )
    return out


def test_dry_run(command):
    sys.argv.append("--dry-run")
    with patch("subprocess.run") as run:
        loader["main"]()
        run.assert_not_called()


def test_missing_build_id(command):
    (command / ".config").write_text("")
    with pytest.raises(SystemExit), patch("subprocess.run") as run:
        loader["main"]()
    run.assert_not_called()


def test_sign_failure(command):
    failure = subprocess.CalledProcessError(1, "sign")
    with patch("subprocess.run", side_effect=[None, failure]) as run:
        with pytest.raises(subprocess.CalledProcessError):
            loader["main"]()
        assert run.call_count == 2


def test_upload(command):
    (command / "adsp-signed.mbn").write_bytes(image)
    with patch("subprocess.run") as run:
        loader["main"]()
        pack, sign, ssh = run.call_args_list
        assert pack.args[0][3] == "test"
        assert sign.args[0][2:4] == ["-v6", "adsp"]
        assert ssh.args[0][0:6] == ["ssh", "-T", "-l", "demo", "--", "uno-q.local"]
        assert digest in ssh.args[0][-1]
        assert ssh.kwargs["input"] == image
        assert ssh.kwargs["check"]


@pytest.mark.parametrize("mode", ["success", "offline", "stop", "start", "stale", "wrong-board"])
def test_remoteproc(tmp_path, monkeypatch, mode):
    def rooted(name):
        return tmp_path / name.lstrip("/")

    load = loader["load"]
    monkeypatch.setitem(load.__globals__, "Path", rooted)
    monkeypatch.setitem(
        load.__globals__, "open", lambda name, *a, **kw: rooted(name).open(*a, **kw)
    )
    for name in (
        "run",
        "dev",
        "lib/firmware",
        "proc/device-tree",
        "sys/class/remoteproc/remoteproc1",
    ):
        rooted(name).mkdir(parents=True)
    with rooted("/dev/mem").open("wb") as mem:
        smem = loader["uno_q_smem"]
        mem.seek(smem.BASE + smem.TOC)
        mem.write(struct.pack("<4sII20xIIIHH", b"$TOC", 1, 1, 0x1000, 0x8000, 0, 0, 2))
        mem.seek(smem.BASE + 0x1000)
        mem.write(struct.pack("<4sHHIII12x", b"$PRT", 0, 2, 0x8000, 32, 0x8000))
        mem.write(struct.pack("<HHI8x", 0xA5A5, 510, 4096))
        mem.write(
            struct.pack("<4sI64s64s", b"UQ01", 0, b"old" if mode == "stale" else b"test", b"test")
        )
        mem.truncate(smem.BASE + smem.SIZE)
    rooted("/proc/device-tree/compatible").write_bytes(
        b"arduino,imola-extra" if mode == "wrong-board" else b"arduino,imola\0qcom,qcm2290"
    )
    dsp = rooted("/sys/class/remoteproc/remoteproc1")
    (dsp / "name").write_text("adsp")
    (dsp / "firmware").write_text("qcom/qcm2290/adsp.mbn")
    (dsp / "state").write_text("offline" if mode == "offline" else "running")
    writes = []
    write = Path.write_text

    def update(path, value):
        writes.append(value)
        if value == "start" and mode == "start":
            raise OSError("start failed")
        if value == "start":
            with rooted("/dev/mem").open("r+b") as mem:
                mem.seek(smem.BASE + 0x1000 + 12)
                mem.write(struct.pack("<I", 32 + 16 + 4096))
        if path.name == "state":
            value = "offline" if value == "stop" and mode != "stop" else "running"
        return write(path, value)

    monkeypatch.setattr(Path, "write_text", update)
    monkeypatch.setattr("os.pread", lambda *_: pytest.fail("pread fails for nomap memory"))
    monkeypatch.setattr("time.sleep", lambda _: None)
    if mode == "success":
        load(image, digest, "test")
    else:
        reason = {
            "offline": "stock ADSP",
            "stop": "did not stop",
            "start": "start failed",
            "stale": "fingerprint",
            "wrong-board": "expected Arduino",
        }
        with pytest.raises((ValueError, RuntimeError, OSError), match=reason[mode]):
            load(image, digest, "test")
    if mode in ("offline", "wrong-board"):
        assert not writes
    elif mode == "stop":
        assert writes == ["stop"]
    else:
        assert writes == ["stop", "uno-q-test.mbn", "start"]
        assert rooted("/lib/firmware/uno-q-test.mbn").read_bytes() == image


def test_invalid_identifier(command):
    (command / ".config").write_text('CONFIG_QRB2210_ADSP_BUILD_ID="-test"\n')
    with pytest.raises(SystemExit), patch("subprocess.run") as run:
        loader["main"]()
    run.assert_not_called()


@pytest.mark.parametrize("fault", ["owner", "size", "overlap", "space", "item", "reuse", "bounds"])
def test_smem_preflight(fault):
    smem = loader["uno_q_smem"]
    page = bytearray(smem.SIZE)
    pos = 0x1000
    struct.pack_into("<4sII20xIIIHH", page, smem.TOC, b"$TOC", 1, 1, pos, 0x8000, 0, 0, 2)
    struct.pack_into("<4sHHIII", page, pos, b"$PRT", 0, 2, 0x8000, 4144, 0x8000)
    struct.pack_into("<HHI8x", page, pos + 32, 0xA5A5, 510, 4096)
    struct.pack_into("<4sI64s64s", page, pos + 48, b"UQ01", 0, b"test", b"test")
    assert smem.channel(page, "test") == pos + 48
    assert smem.channel(page, "other") is None
    if fault == "owner":
        page[pos + 6] = 1
    elif fault == "size":
        struct.pack_into("<I", page, pos + 8, 1024)
    elif fault == "overlap":
        struct.pack_into("<I", page, pos + 16, 128)
    elif fault == "space":
        struct.pack_into("<II", page, pos + 12, 32, 4096)
    elif fault == "item":
        page[pos + 48] = 0
    elif fault == "bounds":
        struct.pack_into("<I", page, pos + 36, 8192)
    with pytest.raises(ValueError):
        smem.channel(page, "test" if fault == "reuse" else "new", preflight=True)


def test_abbreviated_option(command):
    sys.argv.append("--dry")
    with patch("subprocess.run") as run, pytest.raises(SystemExit) as exc:
        loader["main"]()
    assert exc.value.code == 2
    run.assert_not_called()
