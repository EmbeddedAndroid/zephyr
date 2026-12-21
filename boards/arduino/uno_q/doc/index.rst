.. zephyr:board:: arduino_uno_q

Overview
********

The Arduino UNO Q is a development board featuring a Qualcomm QRB2210
processor (Quad core ARM Cortex-A53) and an STM32U585 microcontroller.
The board is designed around the Arduino form factor and is compatible
with traditional Arduino shields and accessories.
Use ``arduino_uno_q/stm32u585xx`` for the MCU or
``arduino_uno_q/qrb2210/adsp`` for the Hexagon v66 ADSP.

Hardware
********

- Qualcomm QRB2210 Processor (Quad core ARM Cortex-A53)
- Hexagon v66 audio DSP (ADSP)
- STM32U585 Microcontroller (ARM Cortex-M33 at 160 MHz)
- 2 Mbyte of Flash memory and 786 Kbytes of RAM
- 2 RGB user LEDs
- One 13x8 LED Matrix
- Internal UART and SPI buses connected to the QRB2210
- Built-in CMSIS-DAP debug adapter (through QRB2210)

Supported Features
==================

.. zephyr:board-supported-hw::

Programming and debugging
*************************

.. zephyr:board-supported-runners::

Debug adapter
=============

The QRB2210 microprocessor can act as an SWD debug adapter for the STM32U585.
This is supported by the ``openocd`` binary available in the board, and its
functionality can be made available to the computer via ``adb`` port forwarding
commands.

Flashing
========

The ``adb-openocd`` runner copies ``zephyr.elf`` to the QRB2210 with
``adb push`` and programs the STM32U585 with the ``openocd`` binary available in
the board. Only ``adb`` is needed on the computer and the ``adb`` server must be
running before you flash:

.. code-block:: console

   west build -b arduino_uno_q/stm32u585xx samples/basic/blinky
   west flash -r adb-openocd

If more than one board is connected, select one by its ADB serial number with
``west flash -r adb-openocd --dev-id <serial>``.

Debugging
=========

Debugging can be done with the usual ``west debug`` command. The board-specific
OpenOCD bridge starts the debug server on the board over ``adb`` before
connecting GDB:

.. code-block:: console

   west build -b arduino_uno_q/stm32u585xx samples/basic/blinky
   west debug -r openocd

Restoring the Arduino sketch loader
===================================

The Arduino UNO Q comes with a pre-installed application that acts as a loader
for user sketches, and is shipped as part of the Arduino Zephyr cores. If you
overwrite this application, you can restore it later by issuing the following
command from an USB-connected computer:

.. code-block:: console

   adb shell arduino-cli burn-bootloader -b arduino:zephyr:unoq -P jlink

The same ``arduino-cli`` command can also be directly used on the board, when
in standalone mode:

.. code-block:: console

   arduino-cli burn-bootloader -b arduino:zephyr:unoq -P jlink

Hexagon ADSP
************

Boot Arduino Debian 13 Stable 558 with the stock audio firmware running.
The Hexagon v66 guest uses 16 MiB of RAM and has no console UART.

.. warning::

   Loading Zephyr replaces the running audio firmware until reboot.
   Save work and close audio clients first. The board can reset during
   ADSP shutdown. Use a development board that accepts test images.

Build
=====

Set ``HEXAGON_TOOLCHAIN_PATH`` to the Hexagon LLVM installation.
From the west workspace, choose a fresh identifier for each build.

.. code-block:: bash

   export ZEPHYR_TOOLCHAIN_VARIANT=hexagon
   export BUILD_ID="unoq-$(date -u +%Y%m%d%H%M%S)"
   west build -b arduino_uno_q/qrb2210/adsp -d "out/$BUILD_ID" \
       zephyr/samples/hello_world -- "-DCONFIG_QRB2210_ADSP_BUILD_ID=\"$BUILD_ID\""

Follow the :ref:`uno_q_h2_recipe` with the same ``BUILD_ID``.
Keep ``H2_ELF`` set to the resulting ``loadlinux.elf``.

.. _uno_q_h2_recipe:

Build H2 for a preloaded guest
==============================

Use Bash on x86-64 Linux with GNU Make, GCC, Perl, Python 3, bc, file
and the ncurses 5 compatibility libraries. Extract
`Hexagon Tools 8.6.05 <https://softwarecenter.qualcomm.com/api/download/software/tools/Hexagon_open_access/Linux/Debian/8.6.05/Hexagon_open_access.Core.8.6.05.Linux-Any.tar.gz>`_
and set ``H2_TOOLS`` to the absolute path of its ``Tools`` directory.
Build `Qualcomm H2 update_20260805 <https://github.com/qualcomm/hexagon-hypervisor/tree/23d5bde4313c1e63ba64dd5d7f542b1055188ef8>`_
in a fresh directory. Use paths without spaces for the workspace and
toolchain because Make splits the linker flags on whitespace.
Use the reference scheduler routines for v65.
The guest is already in RAM at 0x52000000, so disable loading and
host console output. Link the identifier into read-only data because
the H2 linker script discards the GNU build ID note.

.. code-block:: bash

   export H2_ELF="$PWD/out/$BUILD_ID/loadlinux.elf"
   (
       set -eu
       cd "out/$BUILD_ID"
       git clone --branch update_20260805 --depth 1 https://github.com/qualcomm/hexagon-hypervisor.git h2
       rev=$(git -C h2 rev-parse HEAD)
       test "$rev" = 23d5bde4313c1e63ba64dd5d7f542b1055188ef8
       export HEXAGON_TOOLCHAIN_PATH="$H2_TOOLS" PATH="$H2_TOOLS/bin:$PATH"
       opts=(ARCHV=65 TARGET=opt USE_PKW=0 NULL_ANGEL_TRAP=1
             H2K_EXTRA_CFLAGS=-Wno-unused-but-set-variable
             "OMIT_OPT=dosched resched check_sanity" H2K_LOAD_ADDR=0x51a00000
             H2K_GIT_COMMIT="0x${rev:0:8}" H2K_GIT_COMMIT_LONG="0x$rev"
             ELFCOPY="$H2_TOOLS/bin/hexagon-llvm-objcopy")
       make -C h2 "${opts[@]}" JFLAG=-j3 all
       printf '.section .rodata,"a"\n.asciz "%s"\n' "$BUILD_ID" >id.S
       hexagon-clang -mv65 -c id.S -o id.o
       base="$PWD/h2/artifacts/v65/opt"
       INSTALLPATH="$base/install" KERNELPATH="$base/build/kernel" \
           make -C h2/linux "${opts[@]}" NO_LOAD=1 NO_PRINT=1 LINUX_LINK_ADDR=0x52000000 \
               LDFLAGS="-L$base/install/lib -moslib=h2 $PWD/id.o" loadlinux
       cp h2/linux/loadlinux "$H2_ELF"
   )

Flash over USB
==============

Install ADB and set ``QTESTSIGN`` to a checkout of
`qtestsign <https://github.com/msm8916-mainline/qtestsign/tree/0eef3b552b1ada848f22bad38ab2e40407307c5b>`_.
Authorize the USB connection and enter the board user's sudo password
at the prompt. Use ``--dev-id`` to select a device by serial number.

.. code-block:: bash

   adb devices
   west flash --no-rebuild -d "out/$BUILD_ID" -- \
       --h2 "$H2_ELF" --qtestsign "$QTESTSIGN/qtestsign.py"

After ``adb push``, the host compares the board's ``sha256sum`` output
with the local image digest. A missing or mismatched reply aborts the
load before ``sudo``. The loader checks the image again before stopping
the ADSP.

Check for ``Zephyr running`` followed by the exact build identifier.
If ADB disconnects or the identifier is missing, reboot before retrying.
Reboot Linux to restore stock audio. Leave the stock firmware file in place.

Shell console
=============

For an interactive console, build :zephyr:code-sample:`uno-q-adsp`
and follow the sample instructions to attach to ``/dev/ttyADSP0``.
