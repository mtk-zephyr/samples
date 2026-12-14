# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(cell_isolation)

target_sources(app PRIVATE
  src/main.c
  src/io.c
  src/units.c
  src/alias.c
  src/psci.c
  src/hvc.c
  src/smc.c
  src/gate.c
)
target_sources_ifdef(CONFIG_IVSHMEM app PRIVATE src/doorbell.c)

# The case and write-gate tables are iterable sections, so a source file
# adds its own cases and rows and the core never names them.
zephyr_linker_sources(ROM_SECTIONS sections-rom.ld)

# The START line names the image's source, so a log needs no banner.
execute_process(
  COMMAND git describe --always --dirty --abbrev=12
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  OUTPUT_VARIABLE CI_BUILD
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET
)
if(NOT CI_BUILD)
  set(CI_BUILD unknown)
endif()
target_compile_definitions(app PRIVATE CI_BUILD="${CI_BUILD}")
