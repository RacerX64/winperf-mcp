# lint.cmake - source rules a compiler does not enforce (DESIGN.md sections 7 and 9).
# Run by ctest as:  cmake -DSRC_DIR=<repo>/src -P tests/lint.cmake
#
#  1. Nothing may write to stdout except platform_write_stdout() in platform_win.c,
#     so the identifier `stdout` may appear only there.
#  2. No printf-family output functions, and no unbounded string functions.
#  3. No WMI or PowerShell at runtime (D6).
#  4. Files stay under 400 lines (section 9: "roughly"; 420 is the hard stop, lowered
#     from 450 in Phase 4 after system_snapshot.c reached 449).
#  5. No strcmp/strncmp/_stricmp in src/mcp, src/tools and src/svc: names there come from
#     JSON, which may contain zero bytes, so compare with a length (server.c method_is).
#  6. src/svc includes nothing from src/mcp but mcp/json.h (the yyjson helper the tools use):
#     the service never parses MCP (DESIGN.md section 5).
#  7. malloc, calloc, realloc and free appear only in core/arena.c and core/mem.c, so every
#     byte our code takes from the heap is counted (core/mem.h; Phase 7).
#  8. Phase 11 (DESIGN D21): the ICMP calls appear only in core/ping_win.c, and nothing calls a
#     name lookup (DNS), opens a socket or sends with one, or uses an HTTP library.
# Phase 13, step 0 (build\p13-batch0.md S7): the "never" claims of PRIVACY.md that rest on the
# code alone. tests/imports_check.cmake checks the same four against the built program.
#  9. Never another program's memory: no call that reads or writes one, none of the rights
#     that allow it (PROCESS_VM_READ and its relatives), no SeDebugPrivilege (DESIGN.md D11, D14).
# 10. The screen and window titles are not read: no window-text, window-listing or screen-copy
#     call. The two calls that give the foreground program's pid live in core/desktop_win.c.
# 11. Stored passwords are not read: no credential, vault or data-protection call.
# 12. Never runs a command: no call that starts a process or a shell (DESIGN.md section 7).
# 13. Phase 13 (decision 5): src/setup holds the code that edits other programs' configuration
#     files. No tool, protocol or service code includes it, so no tool an assistant calls
#     through this program can reach it; and src/setup includes nothing from src/mcp but
#     mcp/json.h.
# Comments and string literals are stripped before checking, so they may mention any
# of these words. (Rule 9 looks for the text SeDebugPrivilege before literals are stripped: a
# privilege is asked for by its name in a string.)

if(NOT SRC_DIR)
  message(FATAL_ERROR "pass -DSRC_DIR=<path to src>")
endif()

file(GLOB_RECURSE files "${SRC_DIR}/*.c" "${SRC_DIR}/*.h")
set(problems 0)

set(B "(^|[^A-Za-z0-9_])")   # left word boundary
set(banned_calls printf fprintf wprintf fwprintf puts putchar sprintf vsprintf swprintf
                 strcpy wcscpy strcat wcscat gets strncpy strtok)

# Rules 9 to 12. Each entry is a regular expression for a whole identifier.
set(never_memory
  ReadProcessMemory WriteProcessMemory NtReadVirtualMemory NtWriteVirtualMemory
  ZwReadVirtualMemory ZwWriteVirtualMemory Toolhelp32ReadProcessMemory MiniDumpWriteDump
  VirtualAllocEx VirtualProtectEx CreateRemoteThread CreateRemoteThreadEx DebugActiveProcess
  PROCESS_VM_READ PROCESS_VM_WRITE PROCESS_VM_OPERATION PROCESS_ALL_ACCESS
  PROCESS_CREATE_THREAD SE_DEBUG_NAME)
set(never_screen
  GetWindowText[AW]? GetWindowTextLength[AW]? InternalGetWindowText WM_GETTEXT
  EnumWindows EnumChildWindows EnumDesktopWindows FindWindow[AW]? FindWindowEx[AW]?
  GetClassName[AW]? BitBlt StretchBlt PrintWindow GetDC GetDCEx GetWindowDC CreateDC[AW]?
  GetDIBits DuplicateOutput)
set(never_passwords
  CredRead[AW]? CredReadDomainCredentials[AW]? CredEnumerate[AW]? CryptUnprotectData
  LsaRetrievePrivateData Vault[A-Z][A-Za-z0-9]* NCryptUnprotectSecret)
set(never_commands
  CreateProcess[AW]? CreateProcessAsUser[AW]? CreateProcessWithLogonW CreateProcessWithTokenW
  ShellExecute[AW]? ShellExecuteEx[AW]? WinExec _wsystem _popen _wpopen
  _w?spawn[a-z]+ _w?exec[a-z]+)

foreach(f IN LISTS files)
  file(READ "${f}" text)
  file(RELATIVE_PATH rel "${SRC_DIR}" "${f}")

  # line count (before stripping comments)
  string(REGEX MATCHALL "\n" newlines "${text}")
  list(LENGTH newlines line_count)
  if(line_count GREATER 420)
    message(SEND_ERROR "${rel}: ${line_count} lines (limit 420; split the file)")
    math(EXPR problems "${problems} + 1")
  endif()

  # strip /* ... */ and // ... comments
  string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" " " code "${text}")
  string(REGEX REPLACE "//[^\n]*" " " code "${code}")
  # Rule 9, before literals go: the privilege is named in a string where it is asked for.
  if(code MATCHES "SeDebugPrivilege")
    message(SEND_ERROR "${rel}: names SeDebugPrivilege; the program never asks for it (DESIGN.md D14)")
    math(EXPR problems "${problems} + 1")
  endif()
  # and string literals, so help text may mention stdout too
  string(REGEX REPLACE "\"([^\"\\\n]|\\\\.)*\"" "\"\"" code "${code}")

  if(NOT rel STREQUAL "core/platform_win.c")
    if(code MATCHES "${B}stdout([^A-Za-z0-9_]|$)")
      message(SEND_ERROR "${rel}: uses stdout; only platform_write_stdout() may write it")
      math(EXPR problems "${problems} + 1")
    endif()
  endif()

  foreach(fn IN LISTS banned_calls)
    if(code MATCHES "${B}${fn}[ \t]*\\(")
      message(SEND_ERROR "${rel}: calls ${fn}() which is not allowed (DESIGN.md section 9)")
      math(EXPR problems "${problems} + 1")
    endif()
  endforeach()

  # Rules 9 to 12: a name counts where it stands as a whole identifier, called or not.
  foreach(rule IN ITEMS memory screen passwords commands)
    foreach(id IN LISTS never_${rule})
      if(code MATCHES "${B}(${id})([^A-Za-z0-9_]|$)")
        message(SEND_ERROR "${rel}: uses ${CMAKE_MATCH_2}, which PRIVACY.md says the program never does (never_${rule}; tests/lint.cmake rules 9-12)")
        math(EXPR problems "${problems} + 1")
      endif()
    endforeach()
  endforeach()
  # Rule 12, system(): `system` is also a struct member's name here (ctx->system), so it
  # counts only as a call that is not a member's.
  if(code MATCHES "(^|[^A-Za-z0-9_.>])system[ \t]*\\(")
    message(SEND_ERROR "${rel}: calls system(), which PRIVACY.md says the program never does (never_commands; rule 12)")
    math(EXPR problems "${problems} + 1")
  endif()
  # Rule 10: the foreground program's pid, and nothing else about windows, in one file.
  if(NOT rel STREQUAL "core/desktop_win.c")
    if(code MATCHES "${B}(GetForegroundWindow|GetWindowThreadProcessId)([^A-Za-z0-9_]|$)")
      message(SEND_ERROR "${rel}: window calls belong in core/desktop_win.c only (rule 10)")
      math(EXPR problems "${problems} + 1")
    endif()
  endif()

  if(NOT rel MATCHES "^core/(arena|mem)\\.c$")
    if(code MATCHES "${B}(malloc|calloc|realloc|free)[ \t]*\\(")
      message(SEND_ERROR "${rel}: calls the C heap directly; use an arena or wp_mem_calloc (core/mem.h)")
      math(EXPR problems "${problems} + 1")
    endif()
  endif()

  if(NOT rel STREQUAL "core/ping_win.c")
    if(code MATCHES "${B}(IcmpSendEcho|IcmpSendEcho2|IcmpSendEcho2Ex|Icmp6SendEcho2|IcmpCreateFile|Icmp6CreateFile)[ \t]*\\(")
      message(SEND_ERROR "${rel}: ICMP calls belong in core/ping_win.c only (DESIGN.md D21)")
      math(EXPR problems "${problems} + 1")
    endif()
  endif()
  if(code MATCHES "${B}(getaddrinfo|GetAddrInfoW|GetAddrInfoExA|GetAddrInfoExW|gethostbyname|gethostbyaddr|getnameinfo|GetNameInfoW|DnsQuery_A|DnsQuery_W|DnsQuery_UTF8|DnsQueryEx|socket|WSASocketA|WSASocketW|connect|WSAConnect|send|sendto|WSASend|WSASendTo|InternetOpenA|InternetOpenW|WinHttpOpen|URLDownloadToFileW)[ \t]*\\(")
    message(SEND_ERROR "${rel}: no name lookups and no sockets; only core/ping_win.c sends, ICMP echo (DESIGN.md D21)")
    math(EXPR problems "${problems} + 1")
  endif()

  # Rule 13: the setup code is out of reach of the tools, the protocol and the service.
  if(rel MATCHES "^(tools|mcp|svc|core)/")
    if(text MATCHES "#[ \t]*include[ \t]*\"setup/")
      message(SEND_ERROR "${rel}: includes src/setup; only the command line (cli/, main.c) and setup itself may (rule 13)")
      math(EXPR problems "${problems} + 1")
    endif()
  endif()
  if(rel MATCHES "^setup/")
    string(REGEX MATCHALL "#[ \t]*include[ \t]*\"mcp/[A-Za-z0-9_]+\\.h\"" setup_incs "${text}")
    foreach(inc IN LISTS setup_incs)
      if(NOT inc MATCHES "mcp/json\\.h")
        message(SEND_ERROR "${rel}: ${inc}: src/setup may include only mcp/json.h from src/mcp (rule 13)")
        math(EXPR problems "${problems} + 1")
      endif()
    endforeach()
  endif()

  if(rel MATCHES "^svc/")
    string(REGEX MATCHALL "#[ \t]*include[ \t]*\"mcp/[A-Za-z0-9_]+\\.h\"" svc_incs "${text}")
    foreach(inc IN LISTS svc_incs)
      if(NOT inc MATCHES "mcp/json\\.h")
        message(SEND_ERROR "${rel}: ${inc}: src/svc may include only mcp/json.h from src/mcp")
        math(EXPR problems "${problems} + 1")
      endif()
    endforeach()
  endif()

  if(rel MATCHES "^(mcp|tools|svc)/")
    if(code MATCHES "${B}(strcmp|strncmp|_stricmp|wcscmp)[ \t]*\\(")
      message(SEND_ERROR "${rel}: strcmp-style compare of JSON text; compare lengths first")
      math(EXPR problems "${problems} + 1")
    endif()
  endif()

  # Phase 9 item 2 (owner's L1): WLAN queries go through core/wifi_win.c, which refuses
  # current_connection; nothing reads a network name or an access point address.
  if(NOT rel MATCHES "^core/wifi(_win)?\\.[ch]$")
    if(code MATCHES "WlanQueryInterface|WIFI_OPCODE_CURRENT_CONNECTION|wlan_intf_opcode_")
      message(SEND_ERROR "${rel}: WLAN queries belong in core/wifi_win.c (owner's L1)")
      math(EXPR problems "${problems} + 1")
    endif()
  endif()
  if(code MATCHES "${B}(B?SSID|[Bb]?[Ss]sid|dot11B?[Ss]sid|DOT11_SSID|WLAN_CONNECTION_ATTRIBUTES|WLAN_ASSOCIATION_ATTRIBUTES)([^A-Za-z0-9_]|$)")
    message(SEND_ERROR "${rel}: network names and access point addresses are never read (owner, 2026-12-04)")
    math(EXPR problems "${problems} + 1")
  endif()

  string(TOLOWER "${code}" lower)
  if(lower MATCHES "wbemidl|iwbem|powershell")
    message(SEND_ERROR "${rel}: WMI/PowerShell is not allowed at runtime (DESIGN.md D6)")
    math(EXPR problems "${problems} + 1")
  endif()
endforeach()

list(LENGTH files n)
if(problems GREATER 0)
  message(FATAL_ERROR "lint: ${problems} problem(s) in ${n} files")
endif()
message(STATUS "lint: ${n} files clean")
