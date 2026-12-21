# SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
# SPDX-FileCopyrightText: Copyright (c) 2026 Canonical Limited
# SPDX-License-Identifier: Apache-2.0

"""Stage a file on an Android Debug Bridge device for one command."""

import logging
import shlex
import subprocess
from contextlib import contextmanager


def adb_command(adb, dev_id, *args):
    cmd = [adb]
    if dev_id:
        cmd += ['-s', dev_id]
    return cmd + list(args)


@contextmanager
def staged_file(check_call, adb, dev_id, local, remote):
    prefix = adb_command(adb, dev_id)
    check_call([*prefix, 'push', str(local), str(remote)])
    try:
        yield [*prefix, 'shell']
    finally:
        try:
            check_call([*prefix, 'shell', 'rm', '-f', shlex.quote(str(remote))])
        except (OSError, subprocess.SubprocessError) as e:
            logging.getLogger(__name__).warning(f'failed to remove {remote} on device: {e}')


def run_with_file(check_call, adb, dev_id, local, remote, command, **shell_kwargs):
    with staged_file(check_call, adb, dev_id, local, remote) as shell:
        # Quote for the remote shell as well as the host.
        # https://developer.android.com/tools/adb#shellcommands
        return check_call([*shell, shlex.join(command)], **shell_kwargs)
