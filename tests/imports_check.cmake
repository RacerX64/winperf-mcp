# imports_check.cmake - DESIGN.md D21 (Phase 11): the program cannot look up a name or open a
# socket. Its import table names no DNS, HTTP or URL library, and no socket, name-lookup or
# sending function from ws2_32.dll. The ICMP calls (iphlpapi.dll) are the one way it sends, and
# the lint rule keeps them in core/ping_win.c.
# Phase 13: also no function that reads another program's memory, a window's text or the
# screen, stored passwords, or starts a process (PRIVACY.md; lint rules 9 to 12).
# Run by ctest as:  cmake -DDUMPBIN=<dumpbin.exe> -DEXE=<winperf-mcp.exe> -P tests/imports_check.cmake

execute_process(COMMAND "${DUMPBIN}" /nologo /imports "${EXE}" OUTPUT_VARIABLE out RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "dumpbin /imports failed (${rc})")
endif()
string(TOLOWER "${out}" lower)
set(problems "")
foreach(dll dnsapi.dll winhttp.dll wininet.dll urlmon.dll websocket.dll)
  string(FIND "${lower}" "${dll}" at)
  if(NOT at EQUAL -1)
    list(APPEND problems "imports ${dll}")
  endif()
endforeach()
# dumpbin lists each imported function on its own line after its hint number.
foreach(fn getaddrinfo GetAddrInfoW GetAddrInfoExA GetAddrInfoExW gethostbyname gethostbyaddr getnameinfo
           GetNameInfoW socket WSASocketA WSASocketW connect WSAConnect send sendto WSASend WSASendTo
           WSAStartup)
  if(out MATCHES "[ \t]${fn}[\r\n]")
    list(APPEND problems "imports ${fn}")
  endif()
endforeach()
if(problems)
  message(FATAL_ERROR "the program can reach the network other than by ICMP echo: ${problems}")
endif()

# Phase 13, step 0 (build\p13-batch0.md S7): four "never" claims of PRIVACY.md, checked in the
# built program as tests/lint.cmake rules 9 to 12 check them in the source. The import table
# names every Windows function the exe can call by name, so a call behind a macro or a renamed
# wrapper still shows here. Each entry is a regular expression for a whole function name.
set(never "")
set(never_memory ReadProcessMemory WriteProcessMemory NtReadVirtualMemory NtWriteVirtualMemory
    ZwReadVirtualMemory ZwWriteVirtualMemory Toolhelp32ReadProcessMemory MiniDumpWriteDump
    VirtualAllocEx VirtualProtectEx CreateRemoteThread CreateRemoteThreadEx DebugActiveProcess)
set(never_screen GetWindowText[AW] GetWindowTextLength[AW] InternalGetWindowText EnumWindows
    EnumChildWindows EnumDesktopWindows FindWindow[AW] FindWindowEx[AW] GetClassName[AW]
    BitBlt StretchBlt PrintWindow GetDC GetDCEx GetWindowDC CreateDC[AW] GetDIBits)
set(never_passwords CredRead[A-Za-z]* CredEnumerate[AW] CryptUnprotectData
    LsaRetrievePrivateData Vault[A-Z][A-Za-z0-9]* NCryptUnprotectSecret)
set(never_commands CreateProcess[A-Za-z]* ShellExecute[A-Za-z]* WinExec)
foreach(rule IN ITEMS memory screen passwords commands)
  foreach(fn IN LISTS never_${rule})
    if(out MATCHES "[ \t](${fn})[\r\n]")
      list(APPEND never "imports ${CMAKE_MATCH_1} (never_${rule})")
    endif()
  endforeach()
endforeach()
# Whole libraries: crash-dump writing, the credential vault and its prompt.
foreach(dll dbghelp.dll dbgcore.dll vaultcli.dll credui.dll)
  string(FIND "${lower}" "${dll}" at)
  if(NOT at EQUAL -1)
    list(APPEND never "imports ${dll}")
  endif()
endforeach()

# Two libraries that also hold what the program must never call are imported for one narrow
# purpose each, so every function taken from them is on a list (owner, 2026-12-07; the lists
# were fixed against dumpbin's output for the release, debug and asan builds):
#  - user32.dll (windows): only what gives the foreground program's pid (core/desktop_win.c,
#    lint rule 10).
#  - gdi32.dll (drawing and screen copying): only the three D3DKMT calls that ask the graphics
#    kernel which adapter is which (core/gpu_location_win.c). They open an adapter by its id
#    and query facts about it; none draws, copies the screen or takes a device context.
# dumpbin prints a library's name on its own line, then its functions, each after a hint number.
set(allowed_user32 GetForegroundWindow GetWindowThreadProcessId)
set(allowed_gdi32 D3DKMTOpenAdapterFromLuid D3DKMTQueryAdapterInfo D3DKMTCloseAdapter)
foreach(lib IN ITEMS user32 gdi32)
  string(FIND "${lower}" "${lib}.dll" at)
  if(at EQUAL -1)
    continue()
  endif()
  string(LENGTH "${lib}.dll" skip)
  math(EXPR from "${at} + ${skip}")
  string(SUBSTRING "${out}" ${from} -1 block)
  string(TOLOWER "${block}" block_lower)
  string(FIND "${block_lower}" ".dll" next)
  if(NOT next EQUAL -1)
    string(SUBSTRING "${block}" 0 ${next} block)
  endif()
  string(REPLACE "\n" "\n\n" block "${block}")   # so neighbouring lines do not share a newline
  string(REGEX MATCHALL "\n[ \t]+[0-9A-Fa-f]+[ \t]+[A-Za-z_][A-Za-z0-9_]*\r?\n" lines "${block}")
  set(seen 0)
  foreach(line IN LISTS lines)
    string(REGEX REPLACE "^\n[ \t]+[0-9A-Fa-f]+[ \t]+([A-Za-z_][A-Za-z0-9_]*)\r?\n$" "\\1" fn "${line}")
    math(EXPR seen "${seen} + 1")
    if(NOT fn IN_LIST allowed_${lib})
      list(APPEND never "imports ${fn} from ${lib}.dll")
    endif()
  endforeach()
  if(seen EQUAL 0)
    message(FATAL_ERROR "${lib}.dll is imported but none of its functions could be read: this check is not reading the import table it expects:\n${out}")
  endif()
endforeach()
if(never)
  message(FATAL_ERROR "the import table breaks a \"never\" of PRIVACY.md (tests/lint.cmake rules 9-12): ${never}")
endif()
if(NOT out MATCHES "[ \t]IcmpSendEcho2Ex[\r\n]")
  message(FATAL_ERROR "IcmpSendEcho2Ex not imported: this check is not reading the import table it expects:\n${out}")
endif()
message(STATUS "imports_check: no DNS, HTTP or socket imports; ICMP echo through iphlpapi.dll only; no memory, screen, password or command imports")
