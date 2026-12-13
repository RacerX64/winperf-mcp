# dll_search.cmake - DESIGN.md D19: winperf-mcp.exe was linked with /DEPENDENTLOADFLAG:0x800
# (LOAD_LIBRARY_SEARCH_SYSTEM32), so its imports resolve from System32 only.
# Run by ctest as:  cmake -DDUMPBIN=<dumpbin.exe> -DEXE=<winperf-mcp.exe> -P tests/dll_search.cmake
#
# Microsoft Learn (/DEPENDENTLOADFLAG): "To see the value set by the /DEPENDENTLOADFLAG option
# in any DLL, use the DUMPBIN command with the /LOADCONFIG option." The exact line format is
# not documented, so the whole output is printed when the line is not found.

execute_process(COMMAND "${DUMPBIN}" /nologo /loadconfig "${EXE}" OUTPUT_VARIABLE out RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "dumpbin failed (${rc})")
endif()
string(REGEX MATCH "([0-9A-Fa-f]+)[ \t]+Dependent Load Flag" line "${out}")
if(NOT line)
  message(FATAL_ERROR "no 'Dependent Load Flag' line in dumpbin /loadconfig output:\n${out}")
endif()
string(REGEX REPLACE "^0+" "" value "${CMAKE_MATCH_1}")
if(NOT value STREQUAL "800")
  message(FATAL_ERROR "Dependent Load Flag is ${CMAKE_MATCH_1}, expected 800 (LOAD_LIBRARY_SEARCH_SYSTEM32)")
endif()
message(STATUS "dll_search: Dependent Load Flag 800 (System32 only)")
