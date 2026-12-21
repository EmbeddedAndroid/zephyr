# SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
# SPDX-License-Identifier: Apache-2.0

import hashlib
import io
import os
import runpy
import shlex
import signal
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


def guest(address, size=4096, marker=b"test\0"):
    ident = b"\x7fELF\x01\x01\x01".ljust(16, b"\0")
    header = struct.pack("<16sHH5I6H", ident, 2, 164, 1, address, 52, 0, 0, 52, 32, 1, 0, 0, 0)
    segment = struct.pack("<8I", 1, 84, address, address, len(marker), size, 5, 4)
    return header + segment + marker


@pytest.fixture
def command(tmp_path, monkeypatch):
    out = tmp_path / "zephyr"
    (out / "pas").mkdir(parents=True)
    monkeypatch.chdir(tmp_path)
    monkeypatch.setattr(sys, "stdin", io.StringIO("board-input\r\n"))
    monkeypatch.setattr("shutil.which", lambda name: name)
    Path("merge.py").touch()
    Path("sign.py").touch()
    Path("loadlinux.elf").write_bytes(guest(0x51A00000))
    (out / "pas" / "span.elf").write_bytes(guest(0x53400000, 0x1FE000))
    (out / "zephyr.elf").write_bytes(guest(0x52000000, marker=b"QRB2210:test\0"))
    (out / ".config").write_text('CONFIG_QRB2210_ADSP_BUILD_ID="test"\n')
    monkeypatch.setattr(
        sys,
        "argv",
        [
            "load.py",
            str(tmp_path),
            "--adb",
            "custom-adb",
            "--dev-id",
            "device",
            "--h2",
            str(tmp_path / "loadlinux.elf"),
            "--qtestsign",
            "sign.py",
        ],
    )
    return out


@pytest.mark.parametrize(
    "data, hint",
    [
        (guest(4096).replace(b"\xa4\x00", b"\x28\x00"), "Hexagon ELF32"),
        (guest(4095), "outside firmware"),
        (guest(0x53400000), "incomplete PAS"),
        (guest(4096)[:-1], "invalid load"),
        (guest(4096).replace(b"test", b"old!") + b"test\0", "missing build ID"),
        (b"invalid", "span.elf"),
    ],
)
def test_bad_guest(command, capsys, data, hint):
    (command / "pas" / "span.elf").write_bytes(data)
    with pytest.raises(SystemExit), patch("subprocess.run") as run:
        loader["main"]()
    run.assert_not_called()
    assert hint in capsys.readouterr().err


@pytest.mark.parametrize(
    "image_data",
    [guest(0x51A00004), guest(0x51A00000, marker=b"oldtest\0")],
)
def test_bad_h2(command, image_data):
    (command.parent / "loadlinux.elf").write_bytes(image_data)
    with pytest.raises(SystemExit), patch("subprocess.run") as run:
        loader["main"]()
    run.assert_not_called()


def test_dry_run(command):
    sys.argv.append("--dry-run")
    with patch("subprocess.run") as run:
        loader["main"]()
        run.assert_not_called()


@pytest.mark.parametrize(
    "path, hint",
    [
        ("zephyr/.config", "west build"),
        ("zephyr/zephyr.elf", "west build"),
        ("loadlinux.elf", "--h2"),
        ("zephyr/pas/span.elf", "west build"),
        ("merge.py", "merge.py"),
        ("sign.py", "--qtestsign"),
    ],
)
def test_missing_input(command, capsys, path, hint):
    (command.parent / path).unlink()
    sys.argv.append("--dry-run")
    with pytest.raises(SystemExit), patch("subprocess.run") as run:
        loader["main"]()
    run.assert_not_called()
    assert hint in capsys.readouterr().err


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


def adb_reply(output, checksum=digest):
    def reply(cmd, **kwargs):
        if cmd[3:4] == ["shell"] and cmd[4].startswith("sha256sum "):
            remote = shlex.split(cmd[4])[1]
            reply = f"{checksum}  {remote}\n" if checksum else ""
            return subprocess.CompletedProcess(cmd, 0, reply)
        if cmd[3:4] == ["shell"] and cmd[4] == "-T" and isinstance(output, Exception):
            raise output
        return subprocess.CompletedProcess(cmd, 0, output)

    return reply


def test_upload(command):
    (command / "adsp-signed.mbn").write_bytes(image)
    with patch("subprocess.run") as run:
        run.side_effect = adb_reply("Zephyr running test\n")
        loader["main"]()
        pack, sign, push, verify, shell, cleanup = run.call_args_list
        assert pack.args[0][1] == Path("merge.py")
        assert pack.args[0][2:5] == [
            command.parent / "loadlinux.elf",
            command / "zephyr.elf",
            command / "pas" / "span.elf",
        ]
        assert pack.args[0][-1] == command / "pas" / "adsp.elf"
        assert sign.args[0][2:4] == ["-v6", "adsp"]
        prefix = ["custom-adb", "-s", "device"]
        assert push.args[0][:-1] == prefix + ["push", str(command / "adsp-signed.mbn")]
        remote = push.args[0][-1]
        assert verify.args[0] == prefix + ["shell", f"sha256sum {remote}"]
        assert verify.kwargs["stdin"] == subprocess.DEVNULL
        assert shell.args[0][:-1] == prefix + ["shell", "-T"]
        assert digest in shell.args[0][-1]
        assert remote in shell.args[0][-1]
        assert cleanup.args[0] == prefix + ["shell", "rm", "-f", remote]
        assert shell.kwargs["check"]
        args = shlex.split(shell.args[0][-1])
        assert args[:5] == ["sudo", "-k", "-S", "-p", ""]
        assert shell.kwargs["input"] == "board-input\n"
        assert "board-input" not in str(run.call_args_list[4].args)
        compile(args[args.index("-c") + 1], "<adb>", "exec")


def test_no_password(command):
    (command / "adsp-signed.mbn").write_bytes(image)
    with patch.object(sys, "stdin", io.StringIO()), patch("subprocess.run") as run:
        with pytest.raises(SystemExit):
            loader["main"]()
        assert run.call_count == 2


def test_prompt(command):
    (command / "adsp-signed.mbn").write_bytes(image)
    with (
        patch.object(sys.stdin, "isatty", return_value=True),
        patch("getpass.getpass", return_value="typed") as prompt,
        patch("subprocess.run") as run,
    ):
        run.side_effect = adb_reply("Zephyr running test")
        loader["main"]()
        prompt.assert_called_once()
        assert run.call_args_list[4].kwargs["input"] == "typed\n"


@pytest.mark.parametrize("reply", ["", "0" * 64, digest[:-1]])
def test_unconfirmed_push(command, reply):
    (command / "adsp-signed.mbn").write_bytes(image)
    with patch("subprocess.run") as run:
        run.side_effect = adb_reply("", checksum=reply)
        with pytest.raises(SystemExit, match="transfer"):
            loader["main"]()
    calls = run.call_args_list
    assert calls[2].args[0][3] == "push"
    assert calls[3].args[0][4].startswith("sha256sum ")
    assert calls[4].args[0][3:6] == ["shell", "rm", "-f"]
    assert len(calls) == 5
    assert all("input" not in call.kwargs for call in calls)


def test_missing_ack(command):
    (command / "adsp-signed.mbn").write_bytes(image)
    with patch("subprocess.run") as run, pytest.raises(SystemExit, match="fingerprint"):
        run.side_effect = adb_reply("Zephyr running test2")
        loader["main"]()


def test_loader_failure(command, capsys):
    (command / "adsp-signed.mbn").write_bytes(image)
    failure = subprocess.CalledProcessError(1, "adb shell", output="Stopping stock ADSP\n")
    with (
        patch("subprocess.run", side_effect=adb_reply(failure)) as run,
        pytest.raises(subprocess.CalledProcessError) as error,
    ):
        loader["main"]()
    assert error.value is failure
    assert "Stopping stock ADSP" in capsys.readouterr().out
    assert run.call_args.args[0][3:6] == ["shell", "rm", "-f"]


def test_missing_adb(command, capsys):
    with patch("shutil.which", return_value=None), pytest.raises(SystemExit):
        loader["main"]()
    assert "--adb" in capsys.readouterr().err


@pytest.mark.parametrize("step", [2, 3])
def test_transfer_failure(command, step):
    (command / "adsp-signed.mbn").write_bytes(image)
    failure = subprocess.CalledProcessError(1, "adb")
    with patch(
        "subprocess.run", side_effect=[None] * step + [failure, subprocess.TimeoutExpired("rm", 60)]
    ) as run:
        with pytest.raises(subprocess.CalledProcessError):
            loader["main"]()
        if step == 2:
            assert run.call_count == 3
        else:
            assert run.call_args.args[0][3:6] == ["shell", "rm", "-f"]


@pytest.mark.parametrize(
    "mode",
    ["success", "offline", "stop", "start", "stale", "wrong-board", "term", "link", "exists"],
)
def test_remoteproc(tmp_path, monkeypatch, mode, capsys):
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
        mem.write(struct.pack("<4sI64s", b"UQ02", 0, b"old" if mode == "stale" else b"test"))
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
            assert target.read_bytes() == image
            if mode == "term":
                assert signal.getsignal(signal.SIGTERM) is signal.default_int_handler
                signal.raise_signal(signal.SIGTERM)
            with rooted("/dev/mem").open("r+b") as mem:
                mem.seek(smem.BASE + 0x1000 + 12)
                mem.write(struct.pack("<I", 32 + 16 + 4096))
        if path.name == "state":
            value = "offline" if value == "stop" and mode != "stop" else "running"
        return write(path, value)

    monkeypatch.setattr(Path, "write_text", update)
    monkeypatch.setattr("os.pread", lambda *_: pytest.fail("pread fails for nomap memory"))
    monkeypatch.setattr("time.sleep", lambda _: None)
    target = rooted("/lib/firmware/uno-q-test.mbn")
    previous_handler = signal.getsignal(signal.SIGTERM)
    if mode == "exists":
        target.write_bytes(b"previous")
        with pytest.raises(FileExistsError):
            load(image, digest, "test")
        assert not writes
        assert target.read_bytes() == b"previous"
        target.unlink()
    elif mode in ("term", "link"):
        if mode == "link":
            link = os.link

            def interrupt_link(src, dst):
                link(src, dst)
                assert signal.getsignal(signal.SIGTERM) is signal.default_int_handler
                signal.raise_signal(signal.SIGTERM)

            monkeypatch.setattr(os, "link", interrupt_link)
        with pytest.raises(KeyboardInterrupt):
            load(image, digest, "test")
        assert "Reboot to restore" in capsys.readouterr().err
    elif mode == "success":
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
    assert signal.getsignal(signal.SIGTERM) == previous_handler
    if mode in ("offline", "wrong-board", "exists", "link"):
        assert not writes
    elif mode == "stop":
        assert writes == ["stop"]
    else:
        assert writes == ["stop", "uno-q-test.mbn", "start"]
    assert not list(rooted("/lib/firmware").iterdir())


def test_invalid_identifier(command):
    (command / ".config").write_text('CONFIG_QRB2210_ADSP_BUILD_ID="-test"\n')
    with pytest.raises(SystemExit), patch("subprocess.run") as run:
        loader["main"]()
    run.assert_not_called()


@pytest.mark.parametrize(
    "fault", ["version", "count", "owner", "size", "overlap", "space", "item", "reuse", "bounds"]
)
def test_smem_preflight(fault):
    smem = loader["uno_q_smem"]
    page = bytearray(smem.SIZE)
    pos = 0x1000
    struct.pack_into("<4sII20xIIIHH", page, smem.TOC, b"$TOC", 1, 1, pos, 0x8000, 0, 0, 2)
    struct.pack_into("<4sHHIII", page, pos, b"$PRT", 0, 2, 0x8000, 4144, 0x8000)
    struct.pack_into("<HHI8x", page, pos + 32, 0xA5A5, 510, 4096)
    struct.pack_into("<4sI64s", page, pos + 48, b"UQ02", 0, b"test")
    assert smem.channel(page, "test") == pos + 48
    assert smem.channel(page, "other") is None
    if fault == "version":
        page[smem.TOC + 4] = 2
    elif fault == "count":
        page[smem.TOC + 8] = 33
    elif fault == "owner":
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


def test_staging(tmp_path):
    read = loader["read_staged"]
    source = tmp_path / "firmware"
    source.write_bytes(image)
    assert read(source, len(image)) == image
    with pytest.raises(ValueError, match="unexpected"):
        read(source, len(image) - 1)
    link = tmp_path / "link"
    link.symlink_to(source)
    with pytest.raises(OSError):
        read(link, len(image))
    fifo = tmp_path / "fifo"
    os.mkfifo(fifo)
    with pytest.raises(ValueError, match="unexpected"):
        read(fifo, 0)
    with pytest.raises(ValueError, match="identifier"):
        loader["load"](image, digest, "../bad")


def test_empty_segments(command, capsys):
    (command / "pas" / "span.elf").write_bytes(guest(0x53400000, 0, b""))
    with pytest.raises(SystemExit):
        loader["main"]()
    assert "no non-empty load segments" in capsys.readouterr().err


def test_nested_segments(command, capsys):
    data = bytearray(guest(0x53400000, 0x200000))
    struct.pack_into("<H", data, 44, 2)
    struct.pack_into("<I", data, 56, 116)
    data[84:84] = struct.pack("<8I", 1, 116, 0x53401000, 0x53401000, 0, 4096, 5, 4)
    (command / "pas" / "span.elf").write_bytes(data)
    with pytest.raises(SystemExit):
        loader["main"]()
    assert "outside firmware window" in capsys.readouterr().err
