# SPDX-License-Identifier: Apache-2.0
function(uno_q_wrapper name file)
  set(script "${CMAKE_CURRENT_LIST_DIR}/support/${file}")
  if(CMAKE_HOST_WIN32)
    set(wrapper "${PROJECT_BINARY_DIR}/${name}.cmd")
    file(WRITE "${wrapper}"
      "@echo off\r\n\"${PYTHON_EXECUTABLE}\" \"${script}\" %*\r\n"
      )
  else()
    set(wrapper "${PROJECT_BINARY_DIR}/${name}")
    file(WRITE "${wrapper}"
      "#!/bin/sh\nexec \"${PYTHON_EXECUTABLE}\" \"${script}\" \"$@\"\n"
      )
    file(CHMOD "${wrapper}"
      PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
      )
  endif()
  set(${name} "${wrapper}" PARENT_SCOPE)
endfunction()

if(CONFIG_SOC_QRB2210_ADSP)
  uno_q_wrapper(uno_q_adsp_load load.py)
  board_set_flasher_ifnset(misc-flasher)
  board_finalize_runner_args(misc-flasher "${uno_q_adsp_load}")
  return()
endif()

board_runner_args(adb-openocd
  "--cmd-pre-init=reset_config srst_only srst_nogate srst_push_pull connect_assert_srst"
  # Clear DHCSR.C_DEBUGEN left set by OpenOCD so the DWT can raise DebugMonitor.
  "--cmd-post-reset=mww 0xE000EDF0 0xA05F0000"
)
board_runner_args(stm32cubeprogrammer "--erase" "--port=swd" "--reset-mode=hw")

uno_q_wrapper(uno_q_openocd uno_q_openocd.py)
set(OPENOCD "${uno_q_openocd}" CACHE FILEPATH "" FORCE)

board_runner_args(openocd "--tcl-port=6666")
board_runner_args(openocd --cmd-pre-init "gdb_report_data_abort enable")
board_runner_args(openocd "--no-halt")
board_runner_args(openocd "--file-type=elf")

board_runner_args(jlink "--device=STM32U585AI" "--reset-after-load")

# keep first
include(${ZEPHYR_BASE}/boards/common/stm32cubeprogrammer.board.cmake)
include(${ZEPHYR_BASE}/boards/common/adb-openocd.board.cmake)
# FIXME: openocd runner requires use of STMicro openocd fork.
# Check board documentation for more details.
include(${ZEPHYR_BASE}/boards/common/openocd-stm32.board.cmake)
include(${ZEPHYR_BASE}/boards/common/jlink.board.cmake)
