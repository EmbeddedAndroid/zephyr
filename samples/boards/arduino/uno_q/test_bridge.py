# SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
# SPDX-License-Identifier: Apache-2.0

import runpy
import socket
import struct
from pathlib import Path

import pytest

bridge = runpy.run_path(str(Path(__file__).with_name("adsp-shell")))
rx, tx, size = (bridge[k] for k in ("RX", "TX", "SIZE"))


@pytest.mark.parametrize("index", [rx, tx])
def test_corrupt_index(index):
    page = bytearray(3 * size)
    struct.pack_into("<I", page, index, size + 1)
    with socket.socket() as conn, pytest.raises(ValueError, match="indices"):
        bridge["transfer"](page, conn)


def test_full_disconnect():
    page = bytearray(3 * size)
    struct.pack_into("<I", page, rx, size)
    conn, peer = socket.socketpair()
    with conn, peer:
        peer.shutdown(socket.SHUT_WR)
        bridge["transfer"](page, conn)


class DevicePage(bytearray):
    def __getitem__(self, index):
        assert isinstance(index, int)
        return super().__getitem__(index)

    def __setitem__(self, index, value):
        assert isinstance(index, int)
        super().__setitem__(index, value)


def test_wrap():
    page = DevicePage(3 * size)
    struct.pack_into("<I124xI", page, rx, 0xFFFFFFFF, 0xFFFFFFFF)
    struct.pack_into("<I124xI", page, tx, 1, 0xFFFFFFFF)
    page[tx + 256 + size - 1] = ord("a")
    page[tx + 256] = ord("b")
    conn, peer = socket.socketpair()
    with conn, peer:
        peer.sendall(b"xy")
        peer.shutdown(socket.SHUT_WR)
        bridge["transfer"](page, conn)
        assert peer.recv(2) == b"ab"
        assert page[rx + 256 + size - 1] == ord("x")
        assert page[rx + 256] == ord("y")
        assert struct.unpack_from("<I", page, rx)[0] == 1
        assert struct.unpack_from("<I", page, tx + 128)[0] == 1


@pytest.mark.parametrize("wrap", [True, False])
def test_drain_tx(monkeypatch, wrap):
    import os

    page = DevicePage(3 * size)
    tail = size - 1 if wrap else 0
    struct.pack_into("<I124xI", page, tx, tail + 2, tail)
    page[tx + 256 + tail] = ord("a")
    page[tx + 256 + (tail + 1) % size] = ord("b")
    write = os.write
    waits = []

    def idle(readers, writers, errors, timeout):
        waits.append(timeout)
        if len(waits) == 1:
            assert timeout == 0
            return [], [], []
        raise InterruptedError

    monkeypatch.setattr("select.select", idle)
    if not wrap:
        monkeypatch.setattr(os, "write", lambda fd, data: write(fd, data[:1]))
    conn, peer = socket.socketpair()
    with conn, peer:
        with pytest.raises(InterruptedError):
            bridge["transfer"](page, conn)
        assert waits[1] > 0
        assert struct.unpack_from("<I", page, tx + 128)[0] == tail + 2
        assert peer.recv(2) == b"ab"


def test_cache_line_ownership():
    for offset in range(0, 128, 4):
        last_rx = offset + rx + bridge["DATA"] + size - 1
        assert last_rx // 128 < (offset + tx) // 128
    assert tx + bridge["DATA"] + size <= 3072


def shell_page():
    page = DevicePage(3 * size)
    struct.pack_into("4s64s", page, 0, b"PTH1", b"shell-1")
    return page


@pytest.mark.parametrize("magic,build", [(b"BAD0", b"shell-1"), (b"PTH1", b"stale")])
def test_wrong_relay(magic, build):
    with pytest.raises(SystemExit, match="fingerprint"):
        bridge["check_ring"](shell_page(), build, magic)


def test_existing_link(tmp_path):
    link = tmp_path / "ttyADSP0"
    link.write_text("existing")
    with pytest.raises(FileExistsError):
        bridge["relay"](shell_page(), b"shell-1", link)
    assert link.read_text() == "existing"


def test_terminal(tmp_path, monkeypatch):
    import os
    import select

    page = shell_page()
    link = tmp_path / "ttyADSP0"
    page[tx + 256] = ord("Z")
    struct.pack_into("<I", page, tx, 1)
    transfer = bridge["transfer"]

    def connected(page, master):
        assert link.stat().st_mode & 0o777 == 0o600
        with open(link.resolve(), "r+b", buffering=0) as slave:
            slave.write(b"\r")

            def done(*args):
                if struct.unpack_from("<I", page, rx)[0]:
                    raise InterruptedError
                assert select_ready(*args)[0]
                return [master], [], []

            select_ready = select.select
            monkeypatch.setattr(select, "select", done)
            with pytest.raises(InterruptedError):
                transfer(page, master)
            assert select_ready([slave], [], [], 1)[0]
            assert os.read(slave.fileno(), 1) == b"Z"
            assert page[rx + 256] == 13
            raise KeyboardInterrupt

    monkeypatch.setitem(bridge["relay"].__globals__, "transfer", connected)
    with pytest.raises(KeyboardInterrupt):
        bridge["relay"](page, b"shell-1", link)
    assert not link.is_symlink()


def test_unknown_option(monkeypatch, capsys):
    monkeypatch.setattr("sys.argv", ["adsp-shell", "test", "--pt"])
    with pytest.raises(SystemExit) as exc:
        bridge["main"]()
    assert exc.value.code == 2
    assert "unrecognized arguments" in capsys.readouterr().err


def test_wrong_board(monkeypatch):
    monkeypatch.setattr("sys.argv", ["adsp-shell", "test"])
    monkeypatch.setattr(Path, "read_bytes", lambda self: b"arduino,imola-extra")
    monkeypatch.setattr("builtins.open", lambda *a: pytest.fail("unexpected device access"))
    with pytest.raises(SystemExit, match="expected Arduino"):
        bridge["main"]()


def test_full_terminal(monkeypatch):
    def full(*args):
        raise BlockingIOError

    page = shell_page()
    struct.pack_into("<I", page, tx, 1)
    monkeypatch.setattr("os.write", full)
    conn, peer = socket.socketpair()
    with conn, peer:
        peer.sendall(b"x")
        peer.shutdown(socket.SHUT_WR)
        bridge["transfer"](page, conn)
    assert page[rx + 256] == ord("x")
    assert struct.unpack_from("<I", page, tx + 128)[0] == 0
