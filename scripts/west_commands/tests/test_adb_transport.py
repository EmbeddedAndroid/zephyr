# SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
# SPDX-License-Identifier: Apache-2.0

import subprocess
from pathlib import Path
from unittest.mock import Mock, call

import pytest

from adb_transport import adb_command, run_with_file, staged_file


def test_selection():
    assert adb_command('adb', None, 'devices') == ['adb', 'devices']
    assert adb_command('tool', 'device', 'shell') == ['tool', '-s', 'device', 'shell']


def test_cleanup():
    failure = subprocess.CalledProcessError(1, 'rm')
    run = Mock(side_effect=[None, failure])
    with pytest.raises(ValueError, match='transfer'), staged_file(run, 'adb', None, Path('a'), 'b'):
        raise ValueError('transfer')
    assert run.call_args_list == [
        call(['adb', 'push', 'a', 'b']),
        call(['adb', 'shell', 'rm', '-f', 'b']),
    ]


def test_quoting():
    run = Mock()
    run_with_file(run, 'adb', None, 'file', 'a b', ['read', 'a b'], timeout=5)
    assert run.call_args_list[1] == call(['adb', 'shell', "read 'a b'"], timeout=5)
    assert run.call_args_list[2] == call(['adb', 'shell', 'rm', '-f', "'a b'"])
