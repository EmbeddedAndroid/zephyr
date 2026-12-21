# SPDX-License-Identifier: Apache-2.0
# The QCM2290 (QRB2210) ADSP is a QDSP6 v66 running Zephyr as an H2 guest,
# like qemu_hexagon_virt: reuse that SoC's linker script and reboot hook.
# The Hexagon clang default (v68) emits instructions a v66 core lacks.
zephyr_library()
zephyr_include_directories(.)
zephyr_library_sources(${ZEPHYR_BASE}/soc/qemu/hexagon/soc.c)
zephyr_compile_options(-mv66)
zephyr_link_libraries(-mv66)
set(SOC_LINKER_SCRIPT "${ZEPHYR_BASE}/soc/qemu/hexagon/linker.ld" CACHE INTERNAL "")
zephyr_library_sources(ramlog.c smp2p.c)
zephyr_library_sources_ifdef(CONFIG_QRB2210_ADSP_SHELL ring.c shell.c)
