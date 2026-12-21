.. SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
.. SPDX-License-Identifier: Apache-2.0

.. zephyr:code-sample:: uno-q-adsp
   :name: Arduino UNO Q ADSP shell

   Run the Zephyr shell on the Hexagon ADSP through a Linux pseudo-terminal.

Building and running
********************

Follow the Hexagon ADSP instructions for :zephyr:board:`arduino_uno_q`.
Use this sample in place of ``samples/hello_world``. Set a fresh build
identifier each time. Loading the sample interrupts onboard audio.
Reboot Linux to return to the stock firmware.

Attach a shell
==============

Leave the relay running in one terminal.

.. code-block:: bash

   relay=$(adb shell mktemp -d | tr -d '\r')
   test -n "$relay" || exit 1
   adb push zephyr/boards/arduino/uno_q/support/uno_q_smem.py zephyr/samples/boards/arduino/uno_q/adsp-shell "$relay/"
   adb shell -t sudo python3 -B "$relay/adsp-shell" "$BUILD_ID"

From another terminal on the computer, attach with a serial terminal
such as picocom. Press Enter and try ``kernel version`` and ``help``.

.. code-block:: console

   adb shell -t sudo picocom /dev/ttyADSP0

The root-only pseudo-terminal uses no physical UART. It leaves
``ttyHS1`` available to Arduino Bridge. The relay checks the log and ring
identifiers and the ring type, copies payloads byte by byte to avoid unaligned
Device memory accesses and uses aligned 32-bit indices. The guest
polls for input every 20 ms. It drops output when the 1024-byte ring
fills, so a disconnected terminal cannot stall the guest.

Exit the terminal, then press Ctrl+C in the relay to remove its link.
Remove the relay files in the first terminal.

.. code-block:: bash

   adb shell rm -f "$relay/adsp-shell" "$relay/uno_q_smem.py"
   adb shell rmdir "$relay"

After an unclean exit inspect any existing link before restarting.
Only use the relay on a trusted development board. It needs writable
access to ``/dev/mem`` and provides a privileged Zephyr shell.
