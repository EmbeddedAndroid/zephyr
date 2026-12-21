# SPDX-FileCopyrightText: Copyright (c) 2026 Canonical Limited
# SPDX-License-Identifier: Apache-2.0

"""Stage a file on an Android Debug Bridge device for one command."""

import logging
import shlex
import subprocess


def adb_command(adb, dev_id, *args):
    cmd = [adb]
    if dev_id:
        cmd += ['-s', dev_id]
    return cmd + list(args)


def run_with_file(check_call, adb, dev_id, local, remote, command, **shell_kwargs):
    prefix = adb_command(adb, dev_id)
    check_call([*prefix, 'push', local, str(remote)])
    try:
        return check_call([*prefix, 'shell', shlex.join(command)], **shell_kwargs)
    finally:
        try:
            check_call([*prefix, 'shell', 'rm', '-f', shlex.quote(str(remote))])
        except (OSError, subprocess.SubprocessError) as e:
            logging.getLogger(__name__).warning(f'failed to remove {remote} on device: {e}')
