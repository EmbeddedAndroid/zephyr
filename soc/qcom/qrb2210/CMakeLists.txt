# SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
# SPDX-License-Identifier: Apache-2.0
add_subdirectory(../common common)
zephyr_library()
zephyr_include_directories(.)
# The Hexagon clang default (v68) emits instructions a v66 core lacks.
zephyr_compile_options(-mv66)
zephyr_link_libraries(-mv66)
set(SOC_LINKER_SCRIPT "${ZEPHYR_BASE}/include/zephyr/arch/hexagon/linker.ld" CACHE INTERNAL "")
zephyr_library_sources(ramlog.c smp2p.c)
zephyr_library_sources_ifdef(CONFIG_QRB2210_ADSP_SHELL ring.c shell.c)

dt_nodelabel(shared NODELABEL "adsp_shared")
dt_reg_addr(shared_addr PATH "${shared}")
configure_file(span.ld.in span.ld @ONLY)
configure_file(span.S.in span.S @ONLY)
# Twister searches zephyr/*.elf for the guest's test symbols.
set(pas_dir ${PROJECT_BINARY_DIR}/pas)
file(MAKE_DIRECTORY ${pas_dir})
add_custom_command(
  OUTPUT ${pas_dir}/span.elf
  COMMAND ${CMAKE_C_COMPILER} --target=hexagon --no-default-config -mv66 -c span.S -o span.o
  COMMAND ${CMAKE_LINKER} -e 0 -T span.ld span.o
          -o ${pas_dir}/span.elf
  DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/span.S ${CMAKE_CURRENT_BINARY_DIR}/span.ld
  VERBATIM
)
add_custom_target(qrb2210_pas ALL DEPENDS ${pas_dir}/span.elf)
