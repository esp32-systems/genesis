# *******************************************************************************************
# *******************************************************************************************
#
#       Name :      CMakeLists.txt
#       Purpose :   The library, as an ESP-IDF component. Its parts are in parts.cmake.
#       Date :      11th December 2026
#       Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
#
# *******************************************************************************************
# *******************************************************************************************
#
set(LIBDIR ${CMAKE_CURRENT_LIST_DIR})
if (NOT EXISTS ${LIBDIR}/../shared/environment/library.cmake)
    execute_process(COMMAND git submodule update --init source/shared WORKING_DIRECTORY ${LIBDIR}/../..)
endif()
include(${LIBDIR}/../shared/environment/library.cmake)
if (CMAKE_BUILD_EARLY_EXPANSION)
    return()                                                                        # (ESP-IDF was only asking what it needs.)
endif()
#
#       ESP-IDF turns jump tables off, as they are in flash. These files have the processors, whose tables are in internal RAM (linker.lf) :
#       without one, choosing an instruction is a chain of compares.
#
set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/genesis/src/gen_memory.c ${CMAKE_CURRENT_LIST_DIR}/genesis/src/gen_z80.c
    PROPERTIES COMPILE_OPTIONS "-fjump-tables;-ftree-switch-conversion")
