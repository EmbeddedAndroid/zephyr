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

This interface is not yet integrated with the ``west flash`` command, but
debugging is supported.

Debugging
=========

Debugging can be done with the usual ``west debug`` command after starting the
debug server on the board. The following commands, run from an USB-connected
computer, allow to debug the :zephyr:code-sample:`blinky` application on the
Uno Q board:

.. code-block:: console

   adb forward tcp:3333 tcp:3333 && adb shell arduino-debug
   # in a different shell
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
``zephyr/``. Install Docker, Git and SSH. H2 uses x86-64 tools, so an
Arm host needs amd64 emulation for the H2 container. Check tool
licenses before redistribution. The demo provides the public H2
linear mapping patch and ELF packer. Its Yocto image and OP-TEE
signing workflow are unnecessary.

.. code-block:: bash

   git clone https://github.com/androm3da/hexagon-hypervisor.git h2
   git -C h2 checkout dd2179cf55f92063e3a808377870b64d66c8d58c
   git clone https://github.com/EmbeddedAndroid/unoq-adsp-demo.git demo
   git -C demo checkout c1265c73345ac4bcbfd1cf007149119b47c0b21d
   git clone https://github.com/msm8916-mainline/qtestsign.git
   git -C qtestsign checkout 0eef3b552b1ada848f22bad38ab2e40407307c5b
   mkdir tools-8.6.05
   curl -fL -o tools.tar.gz https://softwarecenter.qualcomm.com/api/download/software/tools/Hexagon_open_access/Linux/Debian/8.6.05/Hexagon_open_access.Core.8.6.05.Linux-Any.tar.gz
   echo 'f11ec009ebe184aa11be1a16424037567d69756d316bb67e2672ba79367124d4  tools.tar.gz' | sha256sum -c
   tar -C tools-8.6.05 -xf tools.tar.gz

Generate a new identifier for each build. The CI image supplies west
1.5.0 and Hexagon LLVM 22.1.8. The span ELF extends the firmware
memory range to include the H2 boot record.

.. code-block:: bash

   export BUILD_ID="unoq-$(date -u +%Y%m%d%H%M%S%N)"
   export OUT="out/$BUILD_ID"
   export SUPPORT=zephyr/boards/arduino/uno_q/support
   ci() {
       docker run --rm -i -v "$PWD:/w" -w /w \
           -e ZEPHYR_BASE=/w/zephyr -e PYTHONPATH=/w/.pylib \
           -e HEXAGON_TOOLCHAIN_PATH=/opt/toolchains/hexagon/host \
           -e ZEPHYR_TOOLCHAIN_VARIANT=hexagon \
           ghcr.io/zephyrproject-rtos/ci:v0.29.4 "$@"
   }
   ci pip install --target=/w/.pylib pyelftools==0.32
   ci west build -b arduino_uno_q/qrb2210/adsp -d "$OUT" \
       zephyr/samples/hello_world -- \
       "-DCONFIG_QRB2210_ADSP_BUILD_ID=\"$BUILD_ID\""
   ci bash "$SUPPORT/span.sh" "$OUT"
   docker build --platform linux/amd64 -t uno-q-h2 -f "$SUPPORT/Dockerfile" "$SUPPORT"
   docker run --rm --platform linux/amd64 -v "$PWD:/w" -w /w \
       -e GIT_CONFIG_COUNT=1 -e GIT_CONFIG_KEY_0=safe.directory \
       -e GIT_CONFIG_VALUE_0=/w/h2 uno-q-h2 bash "$SUPPORT/prepare.sh" "$OUT"

The boot VM uses H2's v65 build on v66 hardware at 0x51a00000.

Load over SSH
=============

Use a booted UNO Q with Arduino Debian 13 Stable 20260528-558 and
kernel 7.0.0-g122c2c22d838. The loader needs Python 3, read access to
Qualcomm shared memory (SMEM) via ``/dev/mem`` and control of remoteproc.
Never access the ADSP firmware region from Linux while it is running.
Doing so can reset the entire board.
Use a trusted development account with noninteractive sudo for the
target-side Python operation. Keep these privileges out of App Lab.

Verify the host key first. With a running SSH agent and an entry in
``known_hosts``, run west with the same workspace mount as the build.
The first invocation only prints the plan.

.. code-block:: bash

   load_adsp() {
       docker run --rm -i -v "$PWD:/w" -w /w \
           -v "$SSH_AUTH_SOCK:/agent" -e SSH_AUTH_SOCK=/agent \
           -v "$HOME/.ssh/known_hosts:/root/.ssh/known_hosts:ro" \
           -e ZEPHYR_BASE=/w/zephyr -e PYTHONPATH=/w/.pylib \
           ghcr.io/zephyrproject-rtos/ci:v0.29.4 \
           west flash --no-rebuild -d "$OUT" -- --host uno-q.local --user arduino \
           --mkmbn demo/tools/mkmbn.py --qtestsign qtestsign/qtestsign.py "$@"
   }
   load_adsp --dry-run
   load_adsp

Use ``--local`` instead of ``--host`` and ``--user`` to run west directly
as root on the board with the same prepared workspace and dependencies.
The runner packs ``loadlinux.elf``, ``zephyr/zephyr.elf`` and ``span.elf``
and invokes the following command inside the container.

.. code-block:: bash

   python3 qtestsign/qtestsign.py -v6 adsp "$OUT/zephyr/adsp.mbn" \
       -o "$OUT/zephyr/adsp-signed.mbn"

The DT ``firmware-name`` selects ``qcom/qcm2290/adsp.mbn``. The loader
finds ``adsp`` by name in ``/sys/class/remoteproc/remoteproc*``,
installs ``/lib/firmware/uno-q-<id>.mbn``, writes ``stop`` to ``state``,
writes the new basename to ``firmware`` while offline and writes
``start`` to ``state``. The guest copies the H2 boot identifier
to private SMEM item 510 in the APPS to ADSP partition. The loader
checks it and the Zephyr identifier there. Reserve this item for the
development channel. An incompatible owner prevents startup.
The board runs the load under GNU timeout (45 seconds plus a five
second grace period). A timeout or disconnect leaves the state unknown.
A blocked kernel driver may outlive the timeout. If either identifier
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

   scp "$SUPPORT/uno_q_smem.py" zephyr/samples/boards/arduino/uno_q/adsp-shell arduino@uno-q.local:
   ssh -t arduino@uno-q.local "sudo python3 adsp-shell '$BUILD_ID'"

From another terminal on the board, attach with a serial terminal
such as picocom. Press Enter and try ``kernel version`` and ``help``.

.. code-block:: console

   sudo picocom /dev/ttyADSP0

The root-only pseudo-terminal uses no physical UART. It leaves
``ttyHS1`` available to Arduino Bridge. The relay checks both build
IDs and the ring type, copies payloads byte by byte to avoid unaligned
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
