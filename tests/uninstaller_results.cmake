# uninstaller_results.cmake - every first line the uninstaller can write is on a written list,
# and the uninstaller knows the program's lines it gives advice for (Phase 14; the design
# reviewer, 2026-12-13).
#
# The uninstaller's result begins with one of five first lines, and what a person does next
# depends on which. Setup reads that first line too ("Remove what was just installed"). A
# first line added later would be read by nobody. This test makes it a decision.
# It reads installer/code_uninstall.pas and fails when:
#   1. a first line the uninstaller can write is not on the list below (decide what a person
#      and Setup should make of it, then add it, with the build notes and the guide);
#   2. a line on the list is no longer written (take it off);
#   3. the number of places that save a result, or the titles of its windows, changed;
#   4. the uninstaller gives advice for a line of the program, by its beginning, that the
#      program (src/setup/setup_cmds_win.c) no longer writes with that beginning, or the
#      program writes LEFT: or KEPT: in a new place (read it: does the uninstaller's advice
#      under it still fit?);
#   5. Setup no longer reads the uninstaller's first line the way this list assumes.
# (No semicolon in a problem's text: CMake reads one as the end of a list item.)
#
# Run by ctest as:  cmake -DROOT=<repo> -P tests/uninstaller_results.cmake

if(NOT ROOT)
  message(FATAL_ERROR "pass -DROOT=<repo>")
endif()

# The beginning of each first line, as the script writes it (a number follows where the line
# ends with a space or a dash and a space).
set(FIRST_LINES
  "The uninstaller was started with administrator rights."
  "NOT FINISHED"
  "NOT ALL REMOVED - "
  "REMOVED, WITH "
  "REMOVED")
# Places that save a result: the refusal as administrator, NOT FINISHED twice (the prompt
# answered No. the step failing with the service still there), and the end.
set(SAVE_PLACES 4)
# The titles of its windows: the question, and the three results.
set(TITLES
  "Remove winperf-mcp from this PC"
  "winperf-mcp: not all removed"
  "winperf-mcp: not finished"
  "winperf-mcp: removed")
# How many times the program's source writes each prefix in a line it prints.
set(PROGRAM_LEFT 5)
set(PROGRAM_KEPT 2)

set(problems "")
file(READ "${ROOT}/installer/code_uninstall.pas" pas)
string(REPLACE "\r" "" pas "${pas}")

# ---- 1 and 2. the first lines: each is given to Head, and to nothing else
string(REGEX MATCHALL "Head := '(''|[^'\n])*'" found "${pas}")
set(written "")
foreach(item IN LISTS found)
  string(REGEX REPLACE "^Head := '" "" item "${item}")
  string(REGEX REPLACE "'$" "" item "${item}")
  string(REPLACE "''" "'" item "${item}")
  list(APPEND written "${item}")
endforeach()
list(REMOVE_DUPLICATES written)
foreach(line IN LISTS written)
  list(FIND FIRST_LINES "${line}" at)
  if(at EQUAL -1)
    list(APPEND problems "the uninstaller can write the first line [${line}], which is not on this test's list: decide what a person and Setup should make of it, then add it here and to the build notes and the guide")
  endif()
endforeach()
foreach(line IN LISTS FIRST_LINES)
  list(FIND written "${line}" at)
  if(at EQUAL -1)
    list(APPEND problems "[${line}] is on this test's list, but the uninstaller no longer writes it as a first line")
  endif()
endforeach()
# a result that does not begin with Head would be a first line this test cannot see
string(REGEX MATCHALL "UResult := [^\n;]*" results "${pas}")
foreach(item IN LISTS results)
  if(NOT item MATCHES "^UResult := Head \\+ ")
    list(APPEND problems "a result is built without Head in installer/code_uninstall.pas, so its first line is not checked: ${item}")
  endif()
endforeach()

# ---- 3. the places that save a result, and the windows' titles
string(REGEX MATCHALL "SaveResult\\(" saves "${pas}")
list(LENGTH saves save_count)
if(NOT save_count EQUAL SAVE_PLACES)
  list(APPEND problems "installer/code_uninstall.pas saves a result in ${save_count} places, this test expects ${SAVE_PLACES}: read the new place, then change the number")
endif()
string(REGEX MATCHALL "'(Remove winperf-mcp from this PC|winperf-mcp: [a-z ]+)'" found "${pas}")
set(titles "")
foreach(item IN LISTS found)
  string(REPLACE "'" "" item "${item}")
  list(APPEND titles "${item}")
endforeach()
list(REMOVE_DUPLICATES titles)
list(SORT titles)
if(NOT "${titles}" STREQUAL "${TITLES}")
  string(REPLACE ";" " | " shown_script "${titles}")
  string(REPLACE ";" " | " shown_test "${TITLES}")
  list(APPEND problems "the uninstaller's window titles are [${shown_script}] and this test expects [${shown_test}]")
endif()

# ---- 4. the program's lines the uninstaller gives advice for
file(READ "${ROOT}/src/setup/setup_cmds_win.c" src)
string(REGEX MATCHALL "StartsWith\\((Line|Lines\\[I\\]), '(LEFT|KEPT): (''|[^'\n])+'\\)" found "${pas}")
set(known 0)
foreach(item IN LISTS found)
  string(REGEX REPLACE "^StartsWith\\([^,]+, '" "" item "${item}")
  string(REGEX REPLACE "'\\)$" "" item "${item}")
  string(REPLACE "''" "'" item "${item}")
  math(EXPR known "${known} + 1")
  # "LEFT: its log (" is written by the program as "LEFT: %s could not be removed" with the
  # words "its log (frontend.log)" given to it: look for the words after the prefix
  string(REGEX REPLACE "^(LEFT|KEPT): its " "its " words "${item}")
  string(FIND "${src}" "${words}" at)
  if(at EQUAL -1)
    list(APPEND problems "the uninstaller gives advice for a line of the program that begins [${item}], and src/setup/setup_cmds_win.c no longer holds [${words}]: the advice would never be shown")
  endif()
endforeach()
if(known LESS 9)
  list(APPEND problems "only ${known} beginnings of the program's lines were found in installer/code_uninstall.pas: this test no longer reads the script as it is written")
endif()
string(REGEX MATCHALL "\"LEFT: " lefts "${src}")
list(LENGTH lefts left_count)
string(REGEX MATCHALL "\"KEPT: " kepts "${src}")
list(LENGTH kepts kept_count)
if(NOT left_count EQUAL PROGRAM_LEFT OR NOT kept_count EQUAL PROGRAM_KEPT)
  list(APPEND problems "src/setup/setup_cmds_win.c writes LEFT: in ${left_count} places and KEPT: in ${kept_count}, this test expects ${PROGRAM_LEFT} and ${PROGRAM_KEPT}: read the new line, give the uninstaller its advice for it (LeftAdvice in installer/code_uninstall.pas), then change the number")
endif()

# the program's line about an entry ends "(the reason is above)", and on the uninstaller's
# screen nothing is above it: the script takes the phrase out of the line it shows
string(FIND "${src}" "could not be removed (the reason is above)\"" at)
if(at EQUAL -1)
  list(APPEND problems "src/setup/setup_cmds_win.c no longer ends its line about an entry with (the reason is above): read what it ends with now, and what the uninstaller should take out of the line it shows")
endif()
string(FIND "${pas}" "StringChangeEx(Steps, ' (the reason is above)', '', True)" at)
if(at EQUAL -1)
  list(APPEND problems "installer/code_uninstall.pas no longer takes (the reason is above) out of the line it shows: on its screen nothing is above that line")
endif()

# "below" is said only when a part follows, and a silent result does not point at a window
# (in a silent run the administrator step's console closes with the step)
if(pas MATCHES "\\(below\\)")
  list(APPEND problems "installer/code_uninstall.pas says (below) in a text: say what is below, and only when a part follows (the variable Below)")
endif()
if(NOT pas MATCHES "if \\(Failed <> ''\\) or \\(Kept <> ''\\) then Below := ' What was kept on purpose or could not be removed is below\\.'")
  list(APPEND problems "installer/code_uninstall.pas no longer says what is below only when a part follows")
endif()
string(REGEX MATCHALL "own window" windows "${pas}")
list(LENGTH windows window_count)
if(NOT window_count EQUAL 2 OR NOT pas MATCHES "if UninstallSilent then begin\n    WhyStays := '[^\n]*\n    WhyGone := '[^\n]*\n  end else begin\n    WhyStays := '[^\n]*own window[^\n]*\n    WhyGone := '[^\n]*own window[^\n]*\n  end")
  list(APPEND problems "installer/code_uninstall.pas names the administrator step's own window ${window_count} times, and this test expects 2, both only in a run with windows: in a silent run no window waits")
endif()

# ---- 4a. an AI app that is running (the second laptop, 2026-12-14. the wording is the design
# reviewer's): the first window says to close the apps and why. Under a LEFT: line about an
# entry the likely reason stands before the steps. A kept entry gets the same steps without it.
string(FIND "${pas}" "S := 'Close your AI apps completely first, also from the icons near the clock. A running app rewrites its own settings file, so its entry cannot be removed.' + NL + NL +" at)
if(at EQUAL -1)
  list(APPEND problems "the uninstaller's first window no longer begins by saying to close the AI apps completely, also from the icons near the clock, and that a running app's entry cannot be removed")
endif()
string(FIND "${pas}" "if StartsWith(Line, 'LEFT: the entry in ') then\n    Result := 'Usually the app was running: close it completely first.' + NL + EntrySteps(Line, AppName)\n" at)
if(at EQUAL -1)
  list(APPEND problems "under a LEFT: line about an entry, installer/code_uninstall.pas no longer says [Usually the app was running: close it completely first.] before the steps")
endif()
string(REGEX MATCHALL "Usually the app was running" hits "${pas}")
list(LENGTH hits hit_count)
if(NOT hit_count EQUAL 1)
  list(APPEND problems "installer/code_uninstall.pas says [Usually the app was running] in ${hit_count} places, and this test expects 1, under a LEFT: line about an entry: a kept entry was not left because an app was running")
endif()
string(FIND "${pas}" "        Steps := EntrySteps(Lines[I], AppName)" at)
if(at EQUAL -1)
  list(APPEND problems "installer/code_uninstall.pas no longer takes a kept entry's steps straight from EntrySteps: read what stands under KEPT: AN ENTRY THAT IS YOURS now")
endif()

# ---- 5. Setup's reading of the first line
file(READ "${ROOT}/installer/code_setup.pas" setup)
if(NOT setup MATCHES "StartsWith\\(String\\(Said\\), 'REMOVED'\\)")
  list(APPEND problems "installer/code_setup.pas no longer decides by whether the uninstaller's result starts with REMOVED: read how it decides now, against this test's list of first lines")
endif()
if(NOT setup MATCHES "StartsWith\\(String\\(Said\\), 'NOT ALL REMOVED'\\)")
  list(APPEND problems "installer/code_setup.pas no longer has its own text for an uninstaller's result that starts with NOT ALL REMOVED: its other text sends the person to an uninstaller that has removed itself")
endif()

if(problems)
  string(REPLACE ";" "\n  " shown "${problems}")
  message(FATAL_ERROR "uninstaller_results:\n  ${shown}")
endif()
list(LENGTH written n_written)
message(STATUS "uninstaller_results: ${n_written} first lines, ${save_count} places save a result, ${known} beginnings of the program's lines known to the uninstaller (the program writes LEFT: in ${left_count} places and KEPT: in ${kept_count})")
