# winperf-mcp build. MSVC, x64, C17 only (DESIGN.md D1, section 9).
# Use the presets: cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake_minimum_required(VERSION 3.25)
project(winperf_mcp VERSION 0.14.1 LANGUAGES C)

if(NOT MSVC)
  message(FATAL_ERROR "winperf-mcp builds with MSVC (cl.exe) only. Open an "
                      "'x64 Native Tools Command Prompt for VS' and use the presets.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "winperf-mcp is x64 only; use the x64 Native Tools prompt.")
endif()

option(WP_ASAN "Build with AddressSanitizer" OFF)
option(WP_ANALYZE "Run the MSVC static analyser (/analyze)" OFF)
option(WP_LIBFUZZER "Build tests/fuzz with libFuzzer (/fsanitize=fuzzer); needs WP_ASAN" OFF)

# Ninja links at most WP_LINK_JOBS programs at a time (compiles still run in parallel).
# With about twenty test programs linked at once, links failed at random with LNK1104
# "cannot open file test_*.exe" (2026-11-27); rerunning always cleared it. A job pool is
# Ninja's way to cap one kind of step; CMake gives every target this pool for its link.
# Must be set before the first target is created.
set(WP_LINK_JOBS 4 CACHE STRING "How many programs Ninja may link at the same time")
set_property(GLOBAL APPEND PROPERTY JOB_POOLS wp_link=${WP_LINK_JOBS})
set(CMAKE_JOB_POOL_LINK wp_link)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Static C runtime: one self-contained .exe with no VC++ redistributable needed.
# ASan builds use the DLL runtime, which is the configuration Microsoft documents best.
if(WP_ASAN)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
else()
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# ---- third party: yyjson (warning level 3, not treated as errors) -----------------------
add_library(yyjson STATIC third_party/yyjson/yyjson.c)
# SYSTEM: our own code sees yyjson.h as an external header, so its inline functions are
# not held to our /W4 /WX.
target_include_directories(yyjson SYSTEM PUBLIC third_party/yyjson)
target_compile_options(yyjson PRIVATE /W3 /utf-8)

# ---- flags for our own code --------------------------------------------------------------
add_library(wp_flags INTERFACE)
target_compile_options(wp_flags INTERFACE
  /W4 /WX /sdl /utf-8
  /external:anglebrackets /external:W0
)
target_compile_definitions(wp_flags INTERFACE
  WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _WIN32_WINNT=0x0A00
)
# No incremental linking in any preset. With it, a program relinked after wp_base.lib
# changed sometimes failed with LNK1235, and the next attempt (a full link) passed; with
# the 55 .ilk files deleted first, the same build linked cleanly (Phase 7,
# docs/BUILDING.md). The programs are small, so a full link costs little.
target_link_options(wp_flags INTERFACE /INCREMENTAL:NO)
if(WP_ASAN)
  target_compile_options(wp_flags INTERFACE /fsanitize=address /Zi)
  target_link_options(wp_flags INTERFACE /DEBUG)
endif()
if(NOT WP_ASAN)
  # Control Flow Guard: hardening for the shipped exe. Not combined with ASan.
  target_compile_options(wp_flags INTERFACE /guard:cf)
  target_link_options(wp_flags INTERFACE /guard:cf)
endif()
if(WP_ANALYZE)
  target_compile_options(wp_flags INTERFACE /analyze /analyze:external-)
endif()
if(WP_ASAN)
  target_compile_options(yyjson PRIVATE /fsanitize=address /Zi)
endif()

# ---- libraries ---------------------------------------------------------------------------
# wp_base: allocator, logging, text helpers, pure collector arithmetic. No platform code,
# no MCP. Everything here is unit-tested without Windows.
add_library(wp_base STATIC
  src/core/arena.c
  src/core/cost_stats.c
  src/core/hist_budget.c
  src/core/hist_etw.c
  src/core/hist_etw_index.c
  src/core/hist_name.c
  src/core/proc_find.c
  src/core/hist_query.c
  src/core/hist_query_events.c
  src/core/hist_query_pev.c
  src/core/hist_time.c
  src/core/lsq.c
  src/core/mem.c
  src/core/mem_check.c
  src/core/hist_ring.c
  src/core/hist_sampler.c
  src/core/log.c
  src/core/cpu_cores.c
  src/core/cpu_topology.c
  src/core/disk_counters.c
  src/core/endpoints.c
  src/core/netif.c
  src/core/netroute.c
  src/core/ping.c
  src/core/pdh_status.c
  src/core/drive_health.c
  src/core/wmi_activity.c
  src/core/startup.c
  src/core/services_cfg.c
  src/core/eventlog_group.c
  src/core/eventlog_ids.c
  src/core/eventlog_accounts.c   # Phase 12 item 3: account names masked (A1-A4)
  src/core/eventlog_addresses.c  # Phase 12 item 3: addresses masked (B1-B3)
  src/core/eventlog_marks.c      # Phase 12 item 4: direction marks dropped at word edges
  src/core/eventlog_pcname.c     # Phase 12a item 1: this PC's name masked in name positions (A5)
  src/core/privacy_text.c        # Phase 12a item 2: paths and command lines shown masked (P1)
  src/core/eventlog_page.c
  src/core/powerlog.c
  src/core/gpu_counters.c
  src/core/proc_delta.c
  src/core/proc_info.c
  src/core/proc_cmdline.c
  src/core/file_version.c
  src/core/wifi.c
  src/core/procev_ctl.c
  src/core/procev_delay.c
  src/core/procev_live.c
  src/core/procev_parse.c
  src/core/procev_queue.c
  src/core/procev_sleep.c
  src/core/sched.c
  src/core/services.c
  src/core/speed_duplex.c
  src/core/devdriver.c
  src/core/status.c
  src/core/sys_counters.c
  src/core/sys_delta.c
  src/core/text.c
  src/core/timefmt.c
)
target_include_directories(wp_base PUBLIC src)
target_link_libraries(wp_base PUBLIC wp_flags)

# Tool schemas: docs/schemas/*.json embedded as C strings at build time, so tools/list
# serves exactly the files in the repository (cmake/embed_schemas.cmake).
set(WP_SCHEMA_TOOLS server_info system_snapshot top_processes find_processes process_detail cpu_core_activity gpu_activity disk_net_activity recent_events
  startup_items services_overview drive_health wmi_activity history
  network_latency) # Phase 11: gated by --enable-ping (DESIGN D21)
set(WP_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(WP_SCHEMA_FILES "")
foreach(t IN LISTS WP_SCHEMA_TOOLS)
  list(APPEND WP_SCHEMA_FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/schemas/${t}.input.json"
                              "${CMAKE_CURRENT_SOURCE_DIR}/docs/schemas/${t}.output.json")
endforeach()
string(REPLACE ";" "," WP_SCHEMA_NAMES "${WP_SCHEMA_TOOLS}")
add_custom_command(
  OUTPUT "${WP_GEN_DIR}/tools/schemas.c" "${WP_GEN_DIR}/tools/schemas.h"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${WP_GEN_DIR}/tools"
  COMMAND "${CMAKE_COMMAND}" "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/docs/schemas"
          "-DOUT=${WP_GEN_DIR}/tools" "-DNAMES=${WP_SCHEMA_NAMES}"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_schemas.cmake"
  DEPENDS ${WP_SCHEMA_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_schemas.cmake"
  COMMENT "Embedding tool schemas"
  VERBATIM)

# The build identity (DESIGN.md D17, cmake/build_id.cmake): a hash of every file that
# shapes the exe. The list is taken again at every build (CONFIGURE_DEPENDS), so a new
# source file is counted without a manual reconfigure; the hash is taken again whenever a
# listed file changes. tests/ and docs other than the schemas are not in it.
file(GLOB_RECURSE WP_ID_FILES CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.manifest"
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/yyjson/*.c" "${CMAKE_CURRENT_SOURCE_DIR}/third_party/yyjson/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/docs/schemas/*.json"
  "${CMAKE_CURRENT_SOURCE_DIR}/cmake/*.cmake")
list(APPEND WP_ID_FILES CMakeLists.txt)
list(SORT WP_ID_FILES)
string(REPLACE ";" "\n" WP_ID_LIST "${WP_ID_FILES}")
# Rewritten only when the list changes, so it does not force a new hash on every configure.
file(CONFIGURE OUTPUT "${WP_GEN_DIR}/build_id_files.txt" CONTENT "${WP_ID_LIST}\n")
list(TRANSFORM WP_ID_FILES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/" OUTPUT_VARIABLE WP_ID_PATHS)
add_custom_command(
  OUTPUT "${WP_GEN_DIR}/tools/build_id.c"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${WP_GEN_DIR}/tools"
  COMMAND "${CMAKE_COMMAND}" "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
          "-DLIST=${WP_GEN_DIR}/build_id_files.txt" "-DOUT=${WP_GEN_DIR}/tools"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_id.cmake"
  DEPENDS ${WP_ID_PATHS} "${WP_GEN_DIR}/build_id_files.txt"
  COMMENT "Hashing the sources for the build identity"
  VERBATIM)

# wp_mcp: protocol layer and tool handlers. Needs a platform implementation at link time
# (platform_win.c for the real exe, tests/support/platform_fake.c for unit tests).
add_library(wp_mcp STATIC
  src/mcp/framing.c
  src/mcp/handlers.c
  src/mcp/json.c
  src/mcp/jsonrpc.c
  src/mcp/prompts.c
  src/mcp/server.c
  src/mcp/versions.c
  src/tools/all_tools.c
  src/tools/playbook.c
  src/tools/args.c
  src/tools/args_full.c
  src/tools/envelope.c
  src/tools/proc_rows.c
  src/tools/recent_events.c
  src/tools/recent_events_msgs.c
  src/tools/power_cache.c
  src/tools/server_info.c
  src/tools/tool_ctx.c
  src/tools/top_processes.c
  src/tools/find_processes.c
  src/tools/network_latency.c # Phase 11 item 1: the ping tool (DESIGN D21)
  src/tools/latency_run.c
  src/tools/latency_out.c
  src/tools/snapshot_sections.c
  src/tools/snapshot_devices.c
  src/tools/snapshot_top.c
  src/tools/system_snapshot.c
  src/tools/process_detail.c
  src/tools/pd_cmdline.c
  src/tools/pv_versions.c
  src/tools/pd_threads.c
  src/tools/pd_gpu_net.c
  src/tools/proc_facts.c
  src/tools/gpu_summary.c
  src/tools/gpu_window.c
  src/tools/gpu_vendor_row.c
  src/tools/gpu_activity.c
  src/tools/cpu_core_activity.c
  src/tools/cores_compact.c
  src/tools/proc_window.c
  src/tools/startup_items.c
  src/tools/services_overview.c
  src/tools/drive_health.c
  src/tools/wmi_activity.c
  src/tools/history.c
  src/tools/history_events.c
  src/tools/history_name.c
  src/tools/disk_net_activity.c
  src/tools/disknet_endpoints.c
  src/tools/disknet_links.c
  src/tools/disknet_route.c
  "${WP_GEN_DIR}/tools/schemas.c"
  "${WP_GEN_DIR}/tools/build_id.c"
)
target_include_directories(wp_mcp PUBLIC "${WP_GEN_DIR}")
target_link_libraries(wp_mcp PUBLIC wp_base yyjson)

# wp_platform_win: everything that calls Win32 - platform.h and the collector snapshots.
add_library(wp_platform_win STATIC
  src/core/platform_win.c
  src/core/logfile_win.c         # Phase 13: the front-end's own capped log file, shared by several front-ends
  src/core/proc_snapshot_win.c
  src/core/sys_snapshot_win.c
  src/core/sampler_sys_win.c
  src/core/procev_win.c
  src/core/pdh_set_win.c
  src/core/eventlog_win.c
  src/core/powerlog_win.c
  src/core/services_win.c
  src/core/desktop_win.c
  src/core/proc_info_win.c
  src/core/proc_cmdline_win.c
  src/core/volumes_win.c
  src/core/power_plan_win.c
  src/core/gpu_adapters_win.c
  src/core/gpu_location_win.c
  src/core/gpu_vendor_win.c
  src/core/cpu_topology_win.c
  src/core/netif_win.c
  src/core/netroute_win.c
  src/core/ping_win.c
  src/core/speed_duplex_win.c
  src/core/devdriver_win.c
  src/core/endpoints_win.c
  src/core/nvml_win.c
  src/core/drive_health_win.c
  src/core/wmi_activity_win.c
  src/core/startup_win.c
  src/core/file_version_win.c
  src/core/wifi_win.c
  src/core/self_usage_win.c
  src/core/tasks_win.c
  src/core/services_cfg_win.c
  src/tools/collector_ops_win.c
)
target_link_libraries(wp_platform_win PUBLIC wp_base advapi32 psapi pdh wevtapi user32 powrprof dxgi dxguid gdi32 iphlpapi cfgmgr32
  shell32 ole32 oleaut32 uuid version taskschd # Phase 5: startup items, scheduled tasks
  ntdll) # Phase 11 item 1a: RtlIpv4/6StringToAddressExA, the address-literal parsers

add_library(wp_platform_fake STATIC tests/support/platform_fake.c)
target_link_libraries(wp_platform_fake PUBLIC wp_base)

# wp_cli_args: --dump argument parsing and readers. No Windows calls, so unit-testable.
# wp_svc (Phase 6): the service's pure parts, the pipe protocol and the policy decisions.
# It uses the tools' JSON helper (mcp/json.h) and nothing else of src/mcp (lint checks it).
add_library(wp_svc STATIC
  src/svc/pipe_pev.c
  src/svc/pipe_proto.c
  src/svc/svc_policy.c
  src/svc/svc_names.c
  src/svc/svc_dispatch.c
  src/svc/svc_loop.c
  src/svc/svc_install.c
  src/svc/svc_pevcmd.c
  src/svc/svc_proxy.c
)
target_link_libraries(wp_svc PUBLIC wp_mcp)

# wp_setup (Phase 13): what the installer needs beyond the service: the pure editor of an AI
# client's configuration file, the order of the registration steps, and this program's record
# of them. It uses mcp/json.h (yyjson with the arena allocator) and nothing else of src/mcp,
# and no tool, protocol or service code may include it (lint checks both).
add_library(wp_setup STATIC
  src/setup/cfg_json.c
  src/setup/cfg_edit.c
  src/setup/cfg_path.c    # D22: do two spellings of a path name the same file?
  src/setup/cfg_setcmd.c  # D22: moving an entry replaces the command's text only
  src/setup/reg.c
  src/setup/reg_record.c
  src/setup/diag.c           # the diagnostics file's text: every line through the masks, the cap
  src/setup/diag_log.c       # ... its log section: lines shown by allow-list (diag_logkinds.h)
  src/setup/verify.c         # --verify-install: the facts turned into one line per check
)
target_link_libraries(wp_setup PUBLIC wp_mcp)

# wp_setup_win (Phase 13): the Windows half of client registration: the steps on the client's
# file, finding the files, the record on disk, the commands. Built into the exe only; its
# logic is in wp_setup, which the tests cover. --client-file exists only where the test hooks do.
add_library(wp_setup_win STATIC
  src/setup/reg_file_win.c
  src/setup/reg_cmd_win.c
  src/setup/reg_target_win.c # which copy a registration names: the installed one, never the one running
  src/setup/setup_cmds_win.c # --verify-install (reads only) and --uninstall-user
  src/setup/diag_win.c       # --diagnostics FILE: collects the facts and writes the file
)
target_compile_definitions(wp_setup_win PRIVATE $<$<CONFIG:Debug>:WP_TEST_HOOKS>)
target_link_libraries(wp_setup_win PUBLIC wp_setup wp_svc_win wp_platform_win advapi32 shell32 ole32) # wp_svc_win: --diagnostics calls the tools through the service

# wp_svc_win (Phase 6): the Windows half of the service: the SCM, the pipe, folder and token
# checks. Built into the exe only; its logic is in wp_svc, which the tests cover.
add_library(wp_svc_win STATIC
  src/svc/svc_main_win.c
  src/svc/pipe_win.c
  src/svc/svc_files_win.c
  src/svc/svc_install_win.c
  src/svc/svc_allowed_win.c   # Phase 13: who --install-service allows (the signed-in person)
  src/svc/svc_pevcmd_win.c
  src/svc/svc_scm_win.c
  src/svc/svc_client_win.c
  src/svc/svc_proxy_win.c
  src/svc/svc_scm_query_win.c # 0.14.1: is the service registered, and its state (one read)
  src/svc/svc_history_win.c
  src/svc/svc_etw_probe_win.c
  src/svc/svc_etw_access_win.c
  src/svc/svc_procev_win.c
  src/svc/svc_procev_drain_win.c
  src/svc/svc_heaps_win.c
)
target_link_libraries(wp_svc_win PUBLIC wp_svc wp_platform_win advapi32 shell32 ole32 wtsapi32) # wtsapi32: Phase 12a item 5

add_library(wp_cli_args STATIC src/cli/dump_args.c
  src/cli/dump_ping_run.c) # Phase 11 item 1a: --dump ping's body, run against fakes in tests
target_link_libraries(wp_cli_args PUBLIC wp_mcp)

# ---- the server ----------------------------------------------------------------------------
# main.c defines wmain(), so the linker uses the wide (UTF-16) command line entry point.
add_executable(winperf-mcp
  src/main.c
  src/cli/usage.c            # the text of --help
  src/cli/dump.c
  src/cli/dump_processes.c
  src/cli/dump_system.c
  src/cli/dump_cores.c
  src/cli/dump_events.c
  src/cli/dump_eventpage.c
  src/cli/dump_boot.c
  src/cli/dump_masks.c
  src/cli/dump_masks_pc.c        # Phase 12a item 1: the A5 counts
  src/cli/dump_pathmasks.c       # Phase 12a item 2: P1's oracle
  src/cli/dump_access.c
  src/cli/dump_gpu.c
  src/cli/dump_gpu_vendor.c
  src/cli/dump_disknet.c
  src/cli/dump_drive.c
  src/cli/dump_wmi.c
  src/cli/dump_startup.c
  src/cli/dump_services.c
  src/cli/dump_sampler.c
  src/cli/dump_procevents.c
  src/cli/dump_procevents_agg.c
  src/cli/dump_procevents_out.c
  src/cli/dump_versions.c
  src/cli/dump_link.c
  src/cli/dump_gpuunload.c
  src/cli/dump_route.c
  src/cli/dump_nextproc.c
  src/cli/dump_driver.c
  src/cli/dump_ping.c
  $<$<CONFIG:Debug>:src/cli/probe_pipe.c> # --probe-pipe exists only where the test hooks do
  src/winperf-mcp.manifest # Phase 9 (owner, decision A): embedded by the linker (/MANIFESTINPUT)
)
# The manifest carries its own asInvoker entry; the linker's default one is turned off so the
# embedded manifest holds exactly the two approved entries (tests/manifest_check.cmake).
target_link_options(winperf-mcp PRIVATE /MANIFESTUAC:NO)
target_link_libraries(winperf-mcp PRIVATE wp_cli_args wp_svc_win wp_setup_win wp_mcp wp_platform_win
  tdh) # Phase 7 Step 0: --dump procevents reads event layouts through TDH
# D19: the exe's own imports resolve from System32 only. Not in the asan preset, whose
# runtime DLL lives in Visual Studio's folder (COLLECTOR_NOTES 17, DLL loading).
if(NOT WP_ASAN)
  target_link_options(winperf-mcp PRIVATE /DEPENDENTLOADFLAG:0x800)
endif()
# Test hooks (--test-slow-ms) exist only in Debug builds (debug and asan presets);
# release builds do not even contain the code. docs/CLIENTS.md.
target_compile_definitions(winperf-mcp PRIVATE $<$<CONFIG:Debug>:WP_TEST_HOOKS>)

# Install: copy the exe out of the build tree, so a running client does not lock the
# file the next build must replace (LNK1168). docs/CLIENTS.md, "Install".
#   cmake --install build/release --prefix "$env:LOCALAPPDATA\winperf-mcp"
install(TARGETS winperf-mcp RUNTIME DESTINATION .)

# ---- tests ---------------------------------------------------------------------------------
enable_testing()

foreach(t core text args args_full framing protocol prompts cost_stats hist_budget hist_sampler hist_query lsq proc_delta sys_delta cpu_cores gpu_counters disknet eventlog services drive_health wmi_activity startup services_cfg
          procev_parse  # Phase 7: tests/fixtures/procev_fixtures.h, masked real payloads
          procev_queue  # Phase 7, D18: two real threads, millions of items
          procev_ctl    # Phase 7: the process-events switch, reloads and markers
          mem           # Phase 7: the count of our own allocations, two threads
          mem_check     # Phase 7: the memory alarms and the growth slope over quiet windows
          hist_etw      # Phase 7: process events in the history ring
          procev_delay  # Phase 7: late process events (complete_through_utc's margin)
          sched         # Phase 7: periodic due times from the previous due time, one helper
          procev_live   # Phase 7: when complete_through_utc may be given (three conditions)
          procev_sleep  # Phase 7: a delay that spans a sleep or hibernate is counted apart
          hist_name     # Phase 7: history's name input (D12: checked, never clamped)
          proc_cmdline  # Phase 9: the command-line answer's bounds check and hash (Issue #4)
          file_version  # Phase 9 item 4: local fixed drives only, outcomes and reasons
          wifi          # Phase 9 item 2: never current_connection; realtime bounds; not connected = nulls
          netroute      # Phase 10 item 1 (#42): the preferred default route, ties, families
          speed_duplex  # Phase 10 item 1: *SpeedDuplex decoded by Learn's table only
          devdriver     # Phase 10 item 6a: a driver version's text as four numbers
          ping          # Phase 11 item 1a: status names, the literal pre-check, statistics
          eventlog_page # Phase 12 item 1: folding, page ends, progress, the strict cursor
          eventlog_privacy # Phase 12 item 3: account names and addresses masked (A1-A4, B1-B3)
          eventlog_pcname # Phase 12a item 1: this PC's name (A5), A1's path guard, the lookalikes
          privacy_text  # Phase 12a item 2: P1, paths and command lines masked before cleaning and the cut
          powerlog)     # Phase 12 item 2: the power-on rule, its checks, the owner's sequence
  add_executable(test_${t} tests/test_${t}.c)
  target_include_directories(test_${t} PRIVATE tests)
  target_link_libraries(test_${t} PRIVATE wp_mcp wp_platform_fake)
  add_test(NAME ${t} COMMAND test_${t})
endforeach()

# Phase 6: the pipe's wire format, and the routing and trust decisions (pure, no Windows).
foreach(t pipe_proto svc_policy svc_loop svc_install svc_pending svc_pevcmd svc_names) # svc_pevcmd: Phase 7, --process-events; svc_names: Phase 12a
  add_executable(test_${t} tests/test_${t}.c)
  target_include_directories(test_${t} PRIVATE tests)
  target_link_libraries(test_${t} PRIVATE wp_svc wp_platform_fake)
  add_test(NAME ${t} COMMAND test_${t})
endforeach()

# Phase 13, decision 5: one entry added to and removed from a client's JSON configuration, every
# other byte kept; each refusal (invalid JSON, comments, duplicate keys, an mcpServers that is
# not an object).
add_executable(test_cfg_edit tests/test_cfg_edit.c)
target_include_directories(test_cfg_edit PRIVATE tests)
target_link_libraries(test_cfg_edit PRIVATE wp_setup wp_platform_fake)
add_test(NAME cfg_edit COMMAND test_cfg_edit)

# Registering with a client and undoing it on a fake file system: the order of the steps, a
# failure injected at each, every refusal, the record, and that nothing read from the client's
# file reaches a message or the record.
add_executable(test_reg tests/test_reg.c)
target_include_directories(test_reg PRIVATE tests)
target_link_libraries(test_reg PRIVATE wp_setup wp_platform_fake)
add_test(NAME reg COMMAND test_reg)

# --verify-install (decision 5; DESIGN D24): every check passing in each install, then each
# check failing in turn with its own line and exit code 1; a service registered elsewhere;
# every report says nothing was changed.
add_executable(test_verify tests/test_verify.c)
target_include_directories(test_verify PRIVATE tests)
target_link_libraries(test_verify PRIVATE wp_setup wp_platform_fake)
add_test(NAME verify COMMAND test_verify)

# The diagnostics file (--diagnostics; decision 9): one of each kind of personal detail planted
# in everything the writer reads, and the whole file searched for each; the first line; a log
# line from before 0.12.1 with a full SID; the 256 KiB cap, which always ends on a whole line.
add_executable(test_diag tests/test_diag.c)
target_include_directories(test_diag PRIVATE tests)
target_link_libraries(test_diag PRIVATE wp_setup wp_platform_fake)
add_test(NAME diag COMMAND test_diag)

# Names a user chose (a drive label, a connection's alias, a scheduled task's name) placed
# where the real tools read them, through the fake collectors: in the tool's answer, and in no
# line of the diagnostics file (D23; the rule on degraded[] reasons in tools/envelope.h).
add_executable(test_diag_tools tests/test_diag_tools.c tests/support/collector_ops_fake.c)
target_include_directories(test_diag_tools PRIVATE tests)
target_link_libraries(test_diag_tools PRIVATE wp_setup wp_platform_fake)
add_test(NAME diag_tools COMMAND test_diag_tools)

# The front-end's proxy: routing and fallback on a fake pipe, the real handlers on fake collectors.
add_executable(test_svc_proxy tests/test_svc_proxy.c tests/support/collector_ops_fake.c)
target_include_directories(test_svc_proxy PRIVATE tests)
target_link_libraries(test_svc_proxy PRIVATE wp_svc wp_platform_fake)
add_test(NAME svc_proxy COMMAND test_svc_proxy)

# A call run inside the service through the real tool handlers, on the fake collectors.
add_executable(test_svc_dispatch tests/test_svc_dispatch.c tests/support/collector_ops_fake.c)
target_include_directories(test_svc_dispatch PRIVATE tests)
target_link_libraries(test_svc_dispatch PRIVATE wp_svc wp_platform_fake)
add_test(NAME svc_dispatch COMMAND test_svc_dispatch)

# PDH slot lifecycle against a fake collector table (lazy open, retry wait, 5000 reopens).
add_executable(test_tool_ctx tests/test_tool_ctx.c tests/support/collector_ops_fake.c)
target_include_directories(test_tool_ctx PRIVATE tests)
target_link_libraries(test_tool_ctx PRIVATE wp_mcp wp_platform_fake)
add_test(NAME tool_ctx COMMAND test_tool_ctx)

# recent_events against hand-made events: inputs, clamping, cut, log failures, hostile text.
add_executable(test_recent_events tests/test_recent_events.c tests/support/collector_ops_fake.c)
target_include_directories(test_recent_events PRIVATE tests)
target_link_libraries(test_recent_events PRIVATE wp_mcp wp_platform_fake)
add_test(NAME recent_events COMMAND test_recent_events)
# Phase 12a item 4: 30 days at error or critical, both sides of the line, and the read limit.
add_executable(test_recent_events_rare tests/test_recent_events_rare.c tests/support/collector_ops_fake.c)
target_include_directories(test_recent_events_rare PRIVATE tests)
target_link_libraries(test_recent_events_rare PRIVATE wp_mcp wp_platform_fake)
add_test(NAME recent_events_rare COMMAND test_recent_events_rare)
# 0.14.1: a client that sends every input's default with every call. Every tool, from its own
# input schema; recent_events' messages_of beside logs; the schema's default of logs is the code's.
add_executable(test_all_defaults tests/test_all_defaults.c tests/support/collector_ops_fake.c)
target_include_directories(test_all_defaults PRIVATE tests)
target_link_libraries(test_all_defaults PRIVATE wp_mcp wp_platform_fake)
add_test(NAME all_defaults COMMAND test_all_defaults)

# Phase 12 item 2: system_snapshot's power-on fields, kept between calls (tools/power_cache.c).
add_executable(test_power_cache tests/test_power_cache.c tests/support/collector_ops_fake.c)
target_include_directories(test_power_cache PRIVATE tests)
target_link_libraries(test_power_cache PRIVATE wp_mcp wp_platform_fake)
add_test(NAME power_cache COMMAND test_power_cache)

# top_processes against hand-made snapshots: sorting, grouping, flags, cut, clamping, failures.
add_executable(test_top_processes tests/test_top_processes.c tests/support/collector_ops_fake.c)
target_include_directories(test_top_processes PRIVATE tests)
target_link_libraries(test_top_processes PRIVATE wp_mcp wp_platform_fake)
add_test(NAME top_processes COMMAND test_top_processes)

# Phase 11 item 1: network_latency against fake ICMP calls and a fake clock: the gate, the caps,
# round-robin, the deadline, statuses, no interface, an unknown alias, and no address in any answer.
add_executable(test_network_latency tests/test_network_latency.c tests/support/collector_ops_fake.c)
target_include_directories(test_network_latency PRIVATE tests)
target_link_libraries(test_network_latency PRIVATE wp_mcp wp_platform_fake)
add_test(NAME network_latency COMMAND test_network_latency)

# Phase 10 item 2: find_processes against hand-made snapshots: the name rules, newest first, the
# 40-row cap, the parent rule, services, the note, the worst-case size and the description's size.
add_executable(test_find_processes tests/test_find_processes.c tests/support/collector_ops_fake.c)
target_include_directories(test_find_processes PRIVATE tests)
target_link_libraries(test_find_processes PRIVATE wp_mcp wp_platform_fake)
add_test(NAME find_processes COMMAND test_find_processes)

# process_detail against hand-made snapshots and a fake proc_info: degraded[] reasons, parent
# chain ends, thread order and states, the opt-in module right, exits, clamping.
add_executable(test_process_detail tests/test_process_detail.c tests/support/collector_ops_fake.c)
target_include_directories(test_process_detail PRIVATE tests)
target_link_libraries(test_process_detail PRIVATE wp_mcp wp_platform_fake)
add_test(NAME process_detail COMMAND test_process_detail)

# system_snapshot against a fake PDH set, system snapshots, volumes and power plan: the
# busiest core, degraded[] per counter, the CPU self-check, top lists, failures, clamping.
add_executable(test_system_snapshot tests/test_system_snapshot.c tests/support/collector_ops_fake.c)
target_include_directories(test_system_snapshot PRIVATE tests)
target_link_libraries(test_system_snapshot PRIVATE wp_mcp wp_platform_fake)
add_test(NAME system_snapshot COMMAND test_system_snapshot)

# The embedded schemas parse and follow the contract rules (docs/TOOLS.md).
# gpu_activity against fake GPU counters, adapters and a fake vendor library.
add_executable(test_gpu_activity tests/test_gpu_activity.c tests/support/collector_ops_fake.c)
target_include_directories(test_gpu_activity PRIVATE tests)
target_link_libraries(test_gpu_activity PRIVATE wp_mcp wp_platform_fake)
add_test(NAME gpu_activity COMMAND test_gpu_activity)

# cpu_core_activity against fake processor counters, system snapshots and topology.
add_executable(test_cpu_core_activity tests/test_cpu_core_activity.c tests/support/collector_ops_fake.c)
target_include_directories(test_cpu_core_activity PRIVATE tests)
target_link_libraries(test_cpu_core_activity PRIVATE wp_mcp wp_platform_fake)
add_test(NAME cpu_core_activity COMMAND test_cpu_core_activity)

add_executable(test_slowpc_tools tests/test_slowpc_tools.c tests/support/collector_ops_fake.c)
target_include_directories(test_slowpc_tools PRIVATE tests)
target_link_libraries(test_slowpc_tools PRIVATE wp_mcp wp_platform_fake)
add_test(NAME slowpc_tools COMMAND test_slowpc_tools)

# history (Phase 6) on a hand-filled ring: the acceptance question, gaps as nulls, the size.
add_executable(test_history_tool tests/test_history_tool.c tests/support/collector_ops_fake.c)
target_include_directories(test_history_tool PRIVATE tests)
target_link_libraries(test_history_tool PRIVATE wp_mcp wp_platform_fake)
add_test(NAME history_tool COMMAND test_history_tool)
# The same test built to write each result to a file, for history_schema below (2026-12-03).
add_executable(test_history_tool_dump tests/test_history_tool.c tests/support/collector_ops_fake.c)
target_include_directories(test_history_tool_dump PRIVATE tests)
target_link_libraries(test_history_tool_dump PRIVATE wp_mcp wp_platform_fake)
target_compile_definitions(test_history_tool_dump PRIVATE WP_HISTORY_DUMP)

# disk_net_activity against fake disk counters, snapshots, interfaces and endpoint tables.
add_executable(test_disk_net_activity tests/test_disk_net_activity.c tests/support/collector_ops_fake.c)
target_include_directories(test_disk_net_activity PRIVATE tests)
target_link_libraries(test_disk_net_activity PRIVATE wp_mcp wp_platform_fake)
add_test(NAME disk_net_activity COMMAND test_disk_net_activity)
# Phase 9 item 2: the interfaces' link speeds, utilization per direction and Wi-Fi details.
add_executable(test_disknet_links tests/test_disknet_links.c tests/support/collector_ops_fake.c)
target_include_directories(test_disknet_links PRIVATE tests)
target_link_libraries(test_disknet_links PRIVATE wp_mcp wp_platform_fake)
add_test(NAME disknet_links COMMAND test_disknet_links)
# Phase 10 item 1: default_route, default_route_elsewhere and speed_duplex on the interface rows.
add_executable(test_disknet_route tests/test_disknet_route.c tests/support/collector_ops_fake.c)
target_include_directories(test_disknet_route PRIVATE tests)
target_link_libraries(test_disknet_route PRIVATE wp_mcp wp_platform_fake)
add_test(NAME disknet_route COMMAND test_disknet_route)

# top_processes' GPU columns against fake GPU counters and snapshots.
add_executable(test_top_processes_gpu tests/test_top_processes_gpu.c tests/support/collector_ops_fake.c)
target_include_directories(test_top_processes_gpu PRIVATE tests)
target_link_libraries(test_top_processes_gpu PRIVATE wp_mcp wp_platform_fake)
add_test(NAME top_processes_gpu COMMAND test_top_processes_gpu)

# system_snapshot's disks, net and gpu sections, each counter set with its own fake data.
add_executable(test_system_snapshot_devices tests/test_system_snapshot_devices.c tests/support/collector_ops_fake.c)
target_include_directories(test_system_snapshot_devices PRIVATE tests)
target_link_libraries(test_system_snapshot_devices PRIVATE wp_mcp wp_platform_fake)
add_test(NAME system_snapshot_devices COMMAND test_system_snapshot_devices)

# process_detail's GPU engines and endpoints against fake counters and endpoint tables.
add_executable(test_process_detail_gpu_net tests/test_process_detail_gpu_net.c tests/support/collector_ops_fake.c)
target_include_directories(test_process_detail_gpu_net PRIVATE tests)
target_link_libraries(test_process_detail_gpu_net PRIVATE wp_mcp wp_platform_fake)
add_test(NAME process_detail_gpu_net COMMAND test_process_detail_gpu_net)

# Phase 9: process_detail's include_command_line, the NUL rule end to end (Issue #4).
add_executable(test_process_detail_cmdline tests/test_process_detail_cmdline.c tests/support/collector_ops_fake.c)
target_include_directories(test_process_detail_cmdline PRIVATE tests)
target_link_libraries(test_process_detail_cmdline PRIVATE wp_mcp wp_platform_fake)
add_test(NAME process_detail_cmdline COMMAND test_process_detail_cmdline)

# Phase 9, item 4: the five version fields in process_detail, services_overview, startup_items.
add_executable(test_versions_tools tests/test_versions_tools.c tests/support/collector_ops_fake.c)
target_include_directories(test_versions_tools PRIVATE tests)
target_link_libraries(test_versions_tools PRIVATE wp_mcp wp_platform_fake)
add_test(NAME versions_tools COMMAND test_versions_tools)

# Phase 12a item 2: P1 in the tools, both routes (front-end and service), on fake collectors.
add_executable(test_privacy_tools tests/test_privacy_tools.c tests/support/collector_ops_fake.c)
target_include_directories(test_privacy_tools PRIVATE tests)
target_link_libraries(test_privacy_tools PRIVATE wp_mcp wp_platform_fake)
add_test(NAME privacy_tools COMMAND test_privacy_tools)

# gpu_summary: the summing rules.
add_executable(test_gpu_summary tests/test_gpu_summary.c)
target_include_directories(test_gpu_summary PRIVATE tests)
target_link_libraries(test_gpu_summary PRIVATE wp_mcp wp_platform_fake)
add_test(NAME gpu_summary COMMAND test_gpu_summary)

add_executable(test_schemas tests/test_schemas.c)
target_include_directories(test_schemas PRIVATE tests)
target_link_libraries(test_schemas PRIVATE wp_mcp wp_platform_fake)
add_test(NAME schemas COMMAND test_schemas)

# key=value and JSON --dump arguments must give identical results.
add_executable(test_dump_args tests/test_dump_args.c)
target_include_directories(test_dump_args PRIVATE tests)
target_link_libraries(test_dump_args PRIVATE wp_cli_args wp_platform_fake)
add_test(NAME dump_args COMMAND test_dump_args)

# Phase 11 item 1a: --dump ping against fake ops: limits, the 60 s cap, and no address printed.
add_executable(test_dump_ping tests/test_dump_ping.c)
target_include_directories(test_dump_ping PRIVATE tests)
target_link_libraries(test_dump_ping PRIVATE wp_cli_args wp_platform_fake)
add_test(NAME dump_ping COMMAND test_dump_ping)

# The real Win32 platform layer (UTF-16 -> UTF-8 command line), on the real OS.
add_executable(test_platform_win tests/test_platform_win.c)
target_include_directories(test_platform_win PRIVATE tests)
target_link_libraries(test_platform_win PRIVATE wp_platform_win)
add_test(NAME platform_win COMMAND test_platform_win)

# The front-end's own log file on the real file system (core/logfile.h; Phase 13): four
# writers at once never mix or lose a line; the cap holds with at most two files; a new file
# is for the user's account only; a folder in the file's place is refused; when the older file
# cannot be replaced the log is emptied and writing goes on.
# 0.14.1: the real read of the service manager, as the person running the tests; prints each
# answer and what it cost.
add_executable(test_svc_scm_win tests/test_svc_scm_win.c src/svc/svc_scm_query_win.c)
target_include_directories(test_svc_scm_win PRIVATE tests)
target_link_libraries(test_svc_scm_win PRIVATE wp_svc wp_platform_win advapi32)
add_test(NAME svc_scm_win COMMAND test_svc_scm_win)

add_executable(test_logfile_win tests/test_logfile_win.c)
target_include_directories(test_logfile_win PRIVATE tests)
target_link_libraries(test_logfile_win PRIVATE wp_platform_win)
add_test(NAME logfile_win COMMAND test_logfile_win)

# Phase 9, item 4: reading a version resource never runs the file's code. The marker DLL's
# DllMain leaves a file when it is loaded as code; the test reads its version (no marker
# allowed), then loads it (the marker must appear). Its path is the test's argument.
add_library(versionprobe_marker MODULE tests/versionprobe/marker_dll.c)
target_link_libraries(versionprobe_marker PRIVATE wp_flags)
add_executable(test_file_version_win tests/test_file_version_win.c src/winperf-mcp.manifest)
target_link_options(test_file_version_win PRIVATE /MANIFESTUAC:NO)
target_include_directories(test_file_version_win PRIVATE tests)
target_link_libraries(test_file_version_win PRIVATE wp_platform_win)
add_dependencies(test_file_version_win versionprobe_marker)
add_test(NAME file_version_win COMMAND test_file_version_win "$<TARGET_FILE:versionprobe_marker>")

# Fuzzing (tests/fuzz/README.md). By default the built-in driver runs a short, repeatable
# pass as a normal test; WP_LIBFUZZER builds a libFuzzer binary for long runs instead.
if(WP_LIBFUZZER)
  if(NOT WP_ASAN)
    message(FATAL_ERROR "WP_LIBFUZZER needs WP_ASAN=ON (use the asan preset)")
  endif()
  add_executable(fuzz_server tests/fuzz/fuzz_server.c tests/support/collector_ops_fake.c)
  target_compile_options(fuzz_server PRIVATE /fsanitize=fuzzer)
  target_link_options(fuzz_server PRIVATE /fsanitize=fuzzer)
else()
  add_executable(fuzz_server tests/fuzz/fuzz_server.c tests/fuzz/fuzz_main.c tests/support/collector_ops_fake.c)
  add_test(NAME fuzz_smoke COMMAND fuzz_server -runs=20000 -seed=1)
endif()
target_include_directories(fuzz_server PRIVATE tests)
target_link_libraries(fuzz_server PRIVATE wp_mcp wp_platform_fake)

# The pipe protocol, the parser that runs as SYSTEM (Phase 6; tests/fuzz/fuzz_pipe.c).
if(WP_LIBFUZZER)
  add_executable(fuzz_pipe tests/fuzz/fuzz_pipe.c tests/support/collector_ops_fake.c)
  target_compile_options(fuzz_pipe PRIVATE /fsanitize=fuzzer)
  target_link_options(fuzz_pipe PRIVATE /fsanitize=fuzzer)
else()
  add_executable(fuzz_pipe tests/fuzz/fuzz_pipe.c tests/fuzz/fuzz_main.c tests/support/collector_ops_fake.c)
  add_test(NAME fuzz_pipe_smoke COMMAND fuzz_pipe -runs=20000 -seed=1)
endif()
target_include_directories(fuzz_pipe PRIVATE tests)
target_link_libraries(fuzz_pipe PRIVATE wp_svc wp_platform_fake)

# The Kernel-Process event parser, which reads kernel bytes in the SYSTEM service (Phase 7, D20;
# tests/fuzz/fuzz_procev.c). Seeds: the masked real payloads.
if(WP_LIBFUZZER)
  add_executable(fuzz_procev tests/fuzz/fuzz_procev.c)
  target_compile_options(fuzz_procev PRIVATE /fsanitize=fuzzer)
  target_link_options(fuzz_procev PRIVATE /fsanitize=fuzzer)
else()
  add_executable(fuzz_procev tests/fuzz/fuzz_procev.c tests/fuzz/fuzz_main.c)
  add_test(NAME fuzz_procev_smoke COMMAND fuzz_procev -runs=20000 -seed=1)
endif()
target_include_directories(fuzz_procev PRIVATE tests)
target_link_libraries(fuzz_procev PRIVATE wp_base)

# Device instance IDs masked in event messages (Phase 10, owner's decision 2026-12-04;
# tests/fuzz/fuzz_instance_ids.c). Seeds: the shapes of the survey and the tests.
if(WP_LIBFUZZER)
  add_executable(fuzz_instance_ids tests/fuzz/fuzz_instance_ids.c)
  target_compile_options(fuzz_instance_ids PRIVATE /fsanitize=fuzzer)
  target_link_options(fuzz_instance_ids PRIVATE /fsanitize=fuzzer)
else()
  add_executable(fuzz_instance_ids tests/fuzz/fuzz_instance_ids.c tests/fuzz/fuzz_main.c)
  add_test(NAME fuzz_instance_ids_smoke COMMAND fuzz_instance_ids -runs=20000 -seed=1)
endif()
target_include_directories(fuzz_instance_ids PRIVATE tests)
target_link_libraries(fuzz_instance_ids PRIVATE wp_base)

# Account names and addresses masked in event messages (Phase 12 item 3, A1-A4 and B1-B3;
# tests/fuzz/fuzz_privacy.c): never longer, and masking twice changes nothing.
if(WP_LIBFUZZER)
  add_executable(fuzz_privacy tests/fuzz/fuzz_privacy.c)
  target_compile_options(fuzz_privacy PRIVATE /fsanitize=fuzzer)
  target_link_options(fuzz_privacy PRIVATE /fsanitize=fuzzer)
else()
  add_executable(fuzz_privacy tests/fuzz/fuzz_privacy.c tests/fuzz/fuzz_main.c)
  add_test(NAME fuzz_privacy_smoke COMMAND fuzz_privacy -runs=20000 -seed=1)
endif()
target_include_directories(fuzz_privacy PRIVATE tests)
target_link_libraries(fuzz_privacy PRIVATE wp_svc wp_platform_fake) # Phase 12a item 5: args_echo, svc_mask_line

# The client-configuration editor (Phase 13, decision 5; tests/fuzz/fuzz_cfg.c): a refusal
# returns nothing, an add is one run of bytes inserted, and removing it gives back the original
# byte for byte. Each input is tried as the file itself and as choices that build a valid file.
if(WP_LIBFUZZER)
  add_executable(fuzz_cfg tests/fuzz/fuzz_cfg.c)
  target_compile_options(fuzz_cfg PRIVATE /fsanitize=fuzzer)
  target_link_options(fuzz_cfg PRIVATE /fsanitize=fuzzer)
else()
  add_executable(fuzz_cfg tests/fuzz/fuzz_cfg.c tests/fuzz/fuzz_main.c)
  add_test(NAME fuzz_cfg_smoke COMMAND fuzz_cfg -runs=20000 -seed=1)
endif()
target_include_directories(fuzz_cfg PRIVATE tests)
target_link_libraries(fuzz_cfg PRIVATE wp_setup wp_platform_fake)

# The diagnostics file's text (Phase 13, decision 9, DESIGN D23; tests/fuzz/fuzz_diag.c): each
# input as the end of a log and as a line of text, at many sizes of the cap: never longer than
# its room, a whole last line, none of this PC's words, no IPv4 address, no process-event line.
if(WP_LIBFUZZER)
  add_executable(fuzz_diag tests/fuzz/fuzz_diag.c)
  target_compile_options(fuzz_diag PRIVATE /fsanitize=fuzzer)
  target_link_options(fuzz_diag PRIVATE /fsanitize=fuzzer)
else()
  add_executable(fuzz_diag tests/fuzz/fuzz_diag.c tests/fuzz/fuzz_main.c)
  add_test(NAME fuzz_diag_smoke COMMAND fuzz_diag -runs=20000 -seed=1)
endif()
target_include_directories(fuzz_diag PRIVATE tests)
target_link_libraries(fuzz_diag PRIVATE wp_setup wp_platform_fake)

# A one-thread CPU load for the Phase 2 acceptance test.
add_executable(spinner tests/spinner/spinner.c)
target_link_libraries(spinner PRIVATE wp_flags)

# A light, fixed-rate disk load that times its own I/Os: the third source for the disk
# latency oracle (ORACLE.md, Phase 5). Not run by ctest: it writes a 256 MiB file.
add_executable(diskload tests/diskload/diskload.c)
target_link_libraries(diskload PRIVATE wp_flags)

# D19: the link flag is really in the exe (dumpbin /loadconfig; the developer shell has it).
find_program(DUMPBIN_EXE dumpbin)
if(DUMPBIN_EXE AND NOT WP_ASAN)
  add_test(NAME dll_search
    COMMAND ${CMAKE_COMMAND} -DDUMPBIN=${DUMPBIN_EXE} -DEXE=$<TARGET_FILE:winperf-mcp>
            -P ${CMAKE_SOURCE_DIR}/tests/dll_search.cmake)
endif()

# Phase 11 (DESIGN D21): no DNS, HTTP or socket function in the import table; ICMP echo only.
if(DUMPBIN_EXE)
  add_test(NAME imports_check
    COMMAND ${CMAKE_COMMAND} -DDUMPBIN=${DUMPBIN_EXE} -DEXE=$<TARGET_FILE:winperf-mcp>
            -P ${CMAKE_SOURCE_DIR}/tests/imports_check.cmake)
endif()

# Phase 9 (owner, decision A): the manifest is embedded with exactly its two entries, and
# Windows honours it (kernel32.dll's numeric major version equals its version text's).
add_test(NAME manifest_check
  COMMAND ${CMAKE_COMMAND} -DMT=${CMAKE_MT} -DEXE=$<TARGET_FILE:winperf-mcp>
          -DOUT=${CMAKE_CURRENT_BINARY_DIR}/manifest_check.xml -P ${CMAKE_SOURCE_DIR}/tests/manifest_check.cmake)

# Source rules that a compiler cannot check (no printf, nothing writes stdout directly...).
add_test(NAME lint
  COMMAND ${CMAKE_COMMAND} -DSRC_DIR=${CMAKE_SOURCE_DIR}/src -P ${CMAKE_SOURCE_DIR}/tests/lint.cmake)

# Phase 13, step 0: CI skips pull requests that change only documents. The path rule in
# .github/workflows/ci.yml and the files a build or test reads must stay in step: no file of
# the build identity is skipped, and no build script, test or CI step names a skipped path.
add_test(NAME ci_paths
  COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -DLIST=${WP_GEN_DIR}/build_id_files.txt
          -P ${CMAKE_SOURCE_DIR}/tests/ci_paths.cmake)

# A tool's message quotes the installer's label for the service: the two must not drift
# (src/tools/service_words.h and installer/code_setup.pas; Phase 14).
add_test(NAME installer_words
  COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/tests/installer_words.cmake)

# Every first line the installer can write has a decided exit code for a silent run
# (installer/code_setup.pas, GetCustomSetupExitCode. Phase 14).
add_test(NAME installer_results
  COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/tests/installer_results.cmake)

# Every first line the uninstaller can write is on a written list, and the uninstaller knows
# the program's lines it gives advice for (installer/code_uninstall.pas. Phase 14).
add_test(NAME uninstaller_results
  COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/tests/uninstaller_results.cmake)

# The skill as a release carries it: winperf-diagnostics-skill.zip is packed entry by entry and
# checked, and the check is shown refusing wrong zips (scripts/package-skill.ps1. Phase 14).
if(WIN32)
  add_test(NAME skill_zip
    COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/scripts/package-skill.ps1
            -SelfTest ${CMAKE_BINARY_DIR}/skill_zip)
  set_tests_properties(skill_zip PROPERTIES PASS_REGULAR_EXPRESSION "skill zip self-test: ok")
  # 0.14.1: the bundle (.mcpb) and the registry's server.json as a release carries them. The
  # manifest's version and tool list are asked of the program just built, started as a bundle
  # starts it; the checks are shown refusing wrong bundles and wrong server.json files
  # (scripts/package-bundle.ps1).
  add_test(NAME bundle_zip
    COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/scripts/package-bundle.ps1
            -SelfTest ${CMAKE_BINARY_DIR}/bundle_zip -Program $<TARGET_FILE:winperf-mcp>)
  set_tests_properties(bundle_zip PROPERTIES PASS_REGULAR_EXPRESSION "bundle self-test: ok")
  # What a release holds besides the setup, and the command that creates its draft
  # (installer/ci/draft-release.ps1. Phase 14): SHA256SUMS.txt, the notes from a sample
  # changelog, an -rc tag, and every refusal. Nothing is created: the test never calls gh.
  add_test(NAME release_files
    COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/installer/ci/draft-release.ps1
            -SelfTest ${CMAKE_BINARY_DIR}/release_files)
  set_tests_properties(release_files PROPERTIES PASS_REGULAR_EXPRESSION "release files self-test: ok")
endif()

# Real exe over real pipes. Needs Node.js (also needed for MCP Inspector).
find_program(NODE_EXE node)
if(NODE_EXE)
  add_test(NAME stdio_e2e
    COMMAND ${NODE_EXE} ${CMAKE_SOURCE_DIR}/tests/e2e/stdio_e2e.mjs $<TARGET_FILE:winperf-mcp>)
  # Through spinner_run.mjs: it keeps the reading for CI's log and, on CI only, may run the
  # test once more after a starved first run (docs/ORACLE.md). On the owner's PC it runs once.
  add_test(NAME spinner_e2e
    COMMAND ${NODE_EXE} ${CMAKE_SOURCE_DIR}/tests/e2e/spinner_run.mjs
            $<TARGET_FILE:winperf-mcp> $<TARGET_FILE:spinner>)
  # The retry rule itself, with no process started: off without GITHUB_ACTIONS=true, and only
  # for a first-window idle reading under the line.
  add_test(NAME spinner_retry_rule
    COMMAND ${NODE_EXE} ${CMAKE_SOURCE_DIR}/tests/e2e/spinner_retry_test.mjs)
  # Every log message in src/ has a decided kind for the diagnostics file (DESIGN D23): a
  # log_msg format that src/setup/diag_logkinds.h does not list, word for word, fails here.
  add_test(NAME log_kinds
    COMMAND ${NODE_EXE} ${CMAKE_SOURCE_DIR}/tests/log_kinds.mjs ${CMAKE_SOURCE_DIR})
  # Timing-sensitive: never run it next to other tests that load the CPU.
  set_tests_properties(spinner_e2e PROPERTIES RUN_SERIAL TRUE)
  # Every `history` result the unit test builds against the published outputSchema: the
  # check that would have caught seen_samples 0 (Claude desktop refused it, 2026-12-03).
  add_test(NAME history_schema
    COMMAND ${NODE_EXE} ${CMAKE_SOURCE_DIR}/tests/e2e/history_schema.mjs
            $<TARGET_FILE:test_history_tool_dump> ${CMAKE_SOURCE_DIR}/docs/schemas/history.output.json)
else()
  message(WARNING "node not found: the stdio_e2e test will not run")
endif()
