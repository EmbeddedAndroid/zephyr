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

   west build -b arduino_uno_q samples/basic/blinky
   west flash -r adb-openocd

If more than one board is connected, select one by its ADB serial number with
``west flash -r adb-openocd --dev-id <serial>``.

Debugging
=========

Debugging can be done with the usual ``west debug`` command. The board-specific
OpenOCD bridge starts the debug server on the board over ``adb`` before
connecting GDB:

.. code-block:: console

   west build -b arduino_uno_q samples/basic/blinky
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

The QRB2210 target runs Zephyr as an external H2 hypervisor guest.
It uses HVM interrupts, timers and cache operations. The guest uses
16 MiB at 0x52000000 and makes no clock or voltage requests. It has no
HVX or console UART. Boot the stock ADSP first to populate the SMP2P
entries Linux uses to detect readiness.

.. warning::

   Linux can run one firmware image at a time on this ADSP. Loading
   Zephyr interrupts onboard audio. Close audio clients and save work.
   Use a development board with a recovery path. The qtestsign tool
   supplies a dummy certificate chain without a cryptographic
   signature. Only use this workflow on hardware that accepts test
   images. Keep the original firmware file, boot partitions and MCU
   sketch intact.

Build the guest
===============

Start at the top of an initialized west workspace with Zephyr in
``zephyr/``. Install Docker, Git and Android Debug Bridge (ADB). H2 uses x86-64 tools, so an
Arm host needs amd64 emulation for the H2 container. Check tool
licenses before redistribution.
The guest installs its own identity map with HVM vmnewmap. RAM is
cacheable and shared memory and peripheral windows use device attributes.

.. code-block:: bash

   export H2_SRC="$PWD/h2"
   export H2_TOOLS="$PWD/tools-8.6.05/Tools"
   export QTESTSIGN="$PWD/qtestsign"
   git clone https://github.com/qualcomm/hexagon-hypervisor.git "$H2_SRC"
   git -C "$H2_SRC" checkout 23d5bde4313c1e63ba64dd5d7f542b1055188ef8
   git clone https://github.com/msm8916-mainline/qtestsign.git "$QTESTSIGN"
   git -C "$QTESTSIGN" checkout 0eef3b552b1ada848f22bad38ab2e40407307c5b
   mkdir -p "$(dirname "$H2_TOOLS")"
   curl -fL -o tools.tar.gz https://softwarecenter.qualcomm.com/api/download/software/tools/Hexagon_open_access/Linux/Debian/8.6.05/Hexagon_open_access.Core.8.6.05.Linux-Any.tar.gz
   echo 'f11ec009ebe184aa11be1a16424037567d69756d316bb67e2672ba79367124d4  tools.tar.gz' | sha256sum -c
   tar -C "$(dirname "$H2_TOOLS")" -xf tools.tar.gz

Generate a new identifier for each build. The CI image supplies west
1.5.0 and Hexagon LLVM 22.1.8. The span ELF extends the firmware
memory range to include the shared page.

.. code-block:: bash

   export BUILD_ID="unoq-$(date -u +%Y%m%d%H%M%S%N)"
   export OUT="out/$BUILD_ID"
   export HEXAGON_TOOLCHAIN_PATH=/opt/toolchains/hexagon/host
   export SUPPORT=zephyr/boards/arduino/uno_q/support
   uno_q_ci() {
       docker run --rm -i -v "$PWD:/w" -w /w \
           -e ZEPHYR_BASE=/w/zephyr -e PYTHONPATH=/w/.pylib \
           -e HEXAGON_TOOLCHAIN_PATH \
           -e ZEPHYR_TOOLCHAIN_VARIANT=hexagon \
           ghcr.io/zephyrproject-rtos/ci:v0.29.4 "$@"
   }
   uno_q_ci pip install --target=/w/.pylib pyelftools==0.32
   uno_q_ci west build -b arduino_uno_q/qrb2210/adsp -d "$OUT" \
       zephyr/samples/hello_world -- \
       "-DCONFIG_QRB2210_ADSP_BUILD_ID=\"$BUILD_ID\""
   uno_q_ci bash "$SUPPORT/span.sh" "$OUT"
   bash "$SUPPORT/build-h2.sh" "$OUT"

Set ``H2_SRC`` and ``H2_TOOLS`` to host paths. The wrapper mounts
both read-only and runs ``prepare.sh`` in the amd64 container.
The script builds Qualcomm's unmodified ``update_20260805`` release
for v65 at 0x51a00000. It disables the unused-but-set-variable warning
in the H2 kernel and selects H2's reference check_sanity function
with ``OMIT_OPT`` because Hexagon Tools 8.6.05 rejects the optimized
branch instruction. Set ``H2_JOBS`` to change
the default of three parallel compiler jobs. Use a fresh output directory.

Load over ADB
=============

Connect a UNO Q running Arduino Debian 13 Stable 20260528-558
(kernel 7.0.0-g122c2c22d838) by USB. Allow the computer access to
the device and check that ``adb devices`` reports one authorized device.
Stable 558 runs the ADB shell as ``arduino``. Set the board password
during Arduino's first-time setup. The account belongs to the sudo
group, but the passwordless commands do not include the loader.
Check the password with ``adb shell -t sudo -k id`` and enter it
again at the west prompt. Use a trusted USB connection. For automation
the runner reads one line from standard input without a terminal.
Keep passwords out of command arguments and logs.

The loader needs root to install firmware, control remoteproc and read
Qualcomm shared memory (SMEM). Stable 558 has no sysfs or debugfs
access to SMEM item 510 and no RPMsg service for it. The loader maps
only the reserved SMEM window read-only via ``/dev/mem``.
Never access the running firmware region from Linux. Doing so can
reset the board.

Use the host's running ADB server from the build container on Linux.
The client must be installed in the container. On a native west
installation use ``west flash`` directly with the same paths as the
build and pass ``--qtestsign "$QTESTSIGN/qtestsign.py"``.
Use ``--adb`` to choose a different ADB client and ``--dev-id``
to select a serial number when several devices are connected.
Append ``--dry-run`` to check the inputs without loading them.

.. code-block:: bash

   docker build -t uno-q-west -f "$SUPPORT/../doc/Dockerfile.west" "$SUPPORT/../doc"
   adb devices
   adb shell id
   docker run --rm -it --network host -v "$PWD:/w" -w /w \
       -e ZEPHYR_BASE=/w/zephyr -e PYTHONPATH=/w/.pylib \
       -v "$QTESTSIGN:/sign:ro" uno-q-west \
       west flash --no-rebuild -d "$OUT" -- \
       --qtestsign /sign/qtestsign.py

The runner uses qtestsign's ``merge.py`` to combine
``loadlinux.elf``, ``zephyr/zephyr.elf`` and ``span.elf``
and invokes the following command before staging the result with
``adb push`` and running the loader with ``adb shell``.

.. code-block:: bash

   python3 "$QTESTSIGN/qtestsign.py" -v6 adsp "$OUT/zephyr/adsp.elf" \
       -o "$OUT/zephyr/adsp-signed.mbn"

The DT ``firmware-name`` selects ``qcom/qcm2290/adsp.mbn``. The loader
finds ``adsp`` by name in ``/sys/class/remoteproc/remoteproc*``,
installs ``/lib/firmware/uno-q-<id>.mbn``, writes ``stop`` to ``state``,
writes the new basename to ``firmware`` while offline and writes
``start`` to ``state``. The guest publishes the Zephyr build identifier in private
SMEM item 510 in the APPS to ADSP partition. The host requires an
exact match before reporting success. Reserve this item for the
development channel. An incompatible owner prevents startup.
The board runs the load under GNU timeout (45 seconds plus a five
second grace period). A timeout or disconnect leaves the state unknown.
A blocked kernel driver may outlive the timeout. If the identifier
differs, stop testing. Reboot before the next load, using a power cycle
if the kernel has stopped responding. Verify the stock firmware name,
running state and audio before removing old test files.

Return to stock audio
=====================

Close any ADSP clients and save work. On the UNO Q,
run the following command.

.. code-block:: console

   sudo systemctl reboot

At boot Linux selects the original DT firmware name. The separately
installed guest file can stay on disk. After reconnecting, check the
ADSP and the onboard card on Stable 558.

.. code-block:: console

   cat /sys/class/remoteproc/remoteproc1/{name,firmware,state}
   alsaucm listcards
   aplay -l

Expect ``adsp``, ``qcom/qcm2290/adsp.mbn``, ``running`` and the
``Arduino-Imola-HPH-LOUT`` card. A running remote processor alone
does not establish audio recovery. Do not stop the guest to attempt
a live switch on this kernel. The board can reset during stop,
before Linux can start the stock image.

Attach a shell
==============

To run :zephyr:code-sample:`uno-q-adsp`, start from stock firmware.
Repeat the build and load steps with a new identifier, replacing
``zephyr/samples/hello_world`` with ``zephyr/samples/boards/arduino/uno_q``.
Copy the relay and the SMEM helper and leave the relay running.

.. code-block:: bash

   relay=$(adb shell mktemp -d)
   adb push "$SUPPORT/uno_q_smem.py" zephyr/samples/boards/arduino/uno_q/adsp-shell "$relay/"
   adb shell -t sudo python3 "$relay/adsp-shell" "$BUILD_ID"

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
After an unclean exit inspect any existing link before restarting.
Only use the relay on a trusted development board. It needs writable
access to ``/dev/mem`` and provides a privileged Zephyr shell.

Full system recovery
====================

A normal load requires no QDL flash. For recovery only, back up all
user data. The full rawprogram writes eMMC including the home partition.
Verify the board image and SHA-256 against the
`Arduino release manifest <https://downloads.arduino.cc/debian-im/Stable/info.json>`_,
then extract the archive. With the board unplugged, jumper JCTL
``USB_BOOT`` to ``GND`` and connect USB-C as shown in
`Arduino's EDL instructions <https://docs.arduino.cc/software/app-lab/configure/flash/>`_.
Use the matching programmer with `qdl <https://github.com/linux-msm/qdl>`_ from the
extracted ``flash/`` directory.

.. code-block:: console

   qdl --storage emmc prog_firehose_ddr.elf rawprogram0.xml patch0.xml

After flashing, remove power and the jumper before starting normally.
