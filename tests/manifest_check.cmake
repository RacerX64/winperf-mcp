# manifest_check.cmake - Phase 9, item 4 (owner's decision A): winperf-mcp.exe carries its
# application manifest, with exactly the two approved entries, and Windows honours it.
# Run by ctest as:
#   cmake -DMT=<mt.exe> -DEXE=<winperf-mcp.exe> -DOUT=<scratch file> -P tests/manifest_check.cmake
#
# 1. mt.exe extracts the embedded manifest (resource #1). It must name the Windows 10/11
#    supportedOS id and requestedExecutionLevel asInvoker, have one supportedOS entry, and
#    none of longPathAware, activeCodePage, dpiAware, dpiAwareness, heapType, maxversiontested.
# 2. The exe reads kernel32.dll's version (--dump versions path=...): the numeric major version
#    must equal the version text's (10 on Windows 10 and 11). Without the manifest it reads 6.
if(NOT MT OR NOT EXE OR NOT OUT)
  message(FATAL_ERROR "pass -DMT=... -DEXE=... -DOUT=...")
endif()

execute_process(COMMAND "${MT}" -nologo "-inputresource:${EXE};#1" "-out:${OUT}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE mt_out ERROR_VARIABLE mt_err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "no embedded manifest in ${EXE} (mt.exe ${rc}):\n${mt_out}${mt_err}")
endif()
file(READ "${OUT}" m)
string(TOLOWER "${m}" ml)
# Comments do not count (the source file's comment names the entries); a manifest has at most
# a few, so one non-greedy pattern repeated is enough.
string(REGEX REPLACE "<!--([^-]|-[^-])*-->" "" ml "${ml}")
foreach(need "8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a" "level=\"asinvoker\"")
  string(FIND "${ml}" "${need}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "the manifest lacks ${need}:\n${m}")
  endif()
endforeach()
foreach(banned "longpathaware" "activecodepage" "dpiaware" "dpiawareness" "heaptype" "maxversiontested")
  string(FIND "${ml}" "${banned}" at)
  if(NOT at EQUAL -1)
    message(FATAL_ERROR "the manifest has ${banned}, which was not approved:\n${m}")
  endif()
endforeach()
string(REGEX MATCHALL "<supportedos" os "${ml}")
list(LENGTH os os_count)
string(REGEX MATCHALL "<requestedexecutionlevel" lvl "${ml}")
list(LENGTH lvl lvl_count)
if(NOT os_count EQUAL 1 OR NOT lvl_count EQUAL 1)
  message(FATAL_ERROR "expected one supportedOS and one requestedExecutionLevel, got ${os_count} and ${lvl_count}:\n${m}")
endif()

execute_process(COMMAND "${EXE}" --dump versions "path=%SystemRoot%\\System32\\kernel32.dll"
                RESULT_VARIABLE rc OUTPUT_VARIABLE json ERROR_VARIABLE log)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "--dump versions failed (${rc}):\n${log}")
endif()
string(JSON major GET "${json}" rows 0 file_parts 0)
string(JSON text GET "${json}" rows 0 file_version)
string(REGEX MATCH "^[ \t]*([0-9]+)" _ "${text}")
if(NOT CMAKE_MATCH_1 OR NOT major EQUAL CMAKE_MATCH_1 OR major LESS 10)
  message(FATAL_ERROR "kernel32.dll: numeric major ${major}, text \"${text}\": Windows is not honouring the manifest")
endif()
message(STATUS "manifest_check: supportedOS Windows 10/11 and asInvoker only; kernel32.dll ${major} (\"${text}\")")
