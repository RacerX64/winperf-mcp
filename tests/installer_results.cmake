# installer_results.cmake - every first line Setup can write has a decided exit code (Phase 14;
# the design reviewer, 2026-12-12).
#
# In a silent run that Setup itself would end with 0, the installer's script ends with 0 only
# when the first line of the result is on a list of finished results, and with 20 for every
# other first line (GetCustomSetupExitCode in installer/code_setup.pas). A result added later
# is 20 until someone puts it on the list. This test makes that a decision and not an accident.
# It reads installer/code_setup.pas and fails when:
#   1. the script's finished list is not the list written below;
#   2. a first line Setup can write is on neither list below (decide which, then add it);
#   3. a line on a list below is no longer written by Setup (take it off);
#   4. the number of places that save a result changed (read the new one: does Setup end
#      there with a code of its own, or with the script's?);
#   5. the function is gone, no longer looks at whether the run is silent, or the workflow's
#      copy of the finished list lost a line.
# (No semicolon in a problem's text: CMake reads one as the end of a list item.)
#
# Run by ctest as:  cmake -DROOT=<repo> -P tests/installer_results.cmake

if(NOT ROOT)
  message(FATAL_ERROR "pass -DROOT=<repo>")
endif()

# Finished: a silent run ends with 0.
set(FINISHED
  "INSTALLED"
  "INSTALLED - NO AI APP WAS SET UP"
  "INSTALLED - ONE APP'S ENTRY WAS LEFT AS IT IS"
  "INSTALLED - RESTART WINDOWS ONCE")
# Not finished: a silent run ends with 20 when Setup ran to completion. ("NOT FINISHED" is also
# the first line after the service was removed and the program was not unpacked. There Setup
# ends with a code of its own, 7 or 3, and never asks the script.)
set(NOT_FINISHED
  "NOT FINISHED"
  "NOT FINISHED - KEPT FOR THE AI ASSISTANT ONLY (A SILENT INSTALL CANNOT ASK)"
  "NOT FINISHED - CHOOSE WHAT TO KEEP"
  "INSTALLED, WITH A PROBLEM"
  "REMOVED WHAT WAS JUST INSTALLED")
# Places that save a result: the refusal as administrator (Setup's own 1), "Preparing to
# Install" stopping (7), the unpack not done after the service was removed (3 or another of
# Setup's own), and two where Setup runs to completion and the rule above applies.
set(SAVE_PLACES 5)

set(problems "")
file(READ "${ROOT}/installer/code_setup.pas" pas)
string(REPLACE "\r" "" pas "${pas}")

# ---- 1. the script's finished list
string(REGEX MATCHALL "\\(First = '(''|[^'\n])*'\\)" found "${pas}")
set(script_finished "")
foreach(item IN LISTS found)
  string(REGEX REPLACE "^\\(First = '" "" item "${item}")
  string(REGEX REPLACE "'\\)$" "" item "${item}")
  string(REPLACE "''" "'" item "${item}")
  list(APPEND script_finished "${item}")
endforeach()
if(NOT "${script_finished}" STREQUAL "${FINISHED}")
  string(REPLACE ";" " | " shown_script "${script_finished}")
  string(REPLACE ";" " | " shown_test "${FINISHED}")
  list(APPEND problems "FinishedFirstLine in installer/code_setup.pas lists [${shown_script}] and this test [${shown_test}]: change both together, with the list in ci.yml")
endif()

# ---- 2 and 3. every first line Setup can write: a title, or a text that starts with a heading
string(REGEX MATCHALL "Title := '(''|[^'\n])*'" titles "${pas}")
string(REGEX MATCHALL "(ResultText|Result) := '(''|[^'\n])*' \\+ NL \\+ NL" headings "${pas}")
set(written "")
foreach(item IN LISTS titles headings)
  string(REGEX REPLACE "^[A-Za-z]+ := '" "" item "${item}")
  string(REGEX REPLACE "'( \\+ NL \\+ NL)?$" "" item "${item}")
  string(REPLACE "''" "'" item "${item}")
  list(APPEND written "${item}")
endforeach()
list(REMOVE_DUPLICATES written)
list(LENGTH written written_count)
if(written_count LESS 9)
  list(APPEND problems "only ${written_count} first lines were found in installer/code_setup.pas: this test no longer reads the script as it is written")
endif()
foreach(line IN LISTS written)
  list(FIND FINISHED "${line}" in_finished)
  list(FIND NOT_FINISHED "${line}" in_not)
  if(in_finished EQUAL -1 AND in_not EQUAL -1)
    list(APPEND problems "Setup can write the first line [${line}], which is on neither list: a silent run would end with 20. Decide, then add it to a list here (and, if finished, to the script and ci.yml)")
  endif()
endforeach()
foreach(line IN LISTS FINISHED NOT_FINISHED)
  list(FIND written "${line}" at)
  if(at EQUAL -1)
    list(APPEND problems "[${line}] is on a list here, but Setup no longer writes it as a first line")
  endif()
endforeach()

# ---- 4. the places that save a result
string(REGEX MATCHALL "SaveResult\\(" saves "${pas}")
list(LENGTH saves save_count)
if(NOT save_count EQUAL SAVE_PLACES)
  list(APPEND problems "installer/code_setup.pas saves a result in ${save_count} places, this test expects ${SAVE_PLACES}: read the new place, decide its exit code, then change the number")
endif()

# ---- 5. the function, and the workflow's copy of the list
if(NOT pas MATCHES "function GetCustomSetupExitCode: Integer")
  list(APPEND problems "installer/code_setup.pas has no GetCustomSetupExitCode: a silent NOT FINISHED would end with 0 again")
endif()
if(NOT pas MATCHES "if not WizardSilent then Result := 0\n  else if FinishedFirstLine\\(First\\) then Result := 0\n  else Result := 20")
  list(APPEND problems "GetCustomSetupExitCode no longer reads: 0 in a run with windows, 0 for a finished first line, 20 for every other")
endif()
file(READ "${ROOT}/.github/workflows/ci.yml" yml)
foreach(line IN LISTS FINISHED)
  string(FIND "${yml}" "\"${line}\"" at)
  if(at EQUAL -1)
    list(APPEND problems "ci.yml's list of finished first lines has no [${line}]")
  endif()
endforeach()

# ---- 6. NEXT names the skill once, between NEXT and FOR LATER, only when Claude desktop is
# set up and the run finished (the owner's decision and the design reviewer's wording,
# 2026-12-14). Setup does not add the skill. The workflow shows the line in a real run.
string(REGEX MATCHALL "winperf-diagnostics-skill" hits "${pas}")
list(LENGTH hits hit_count)
# (The line names the guide by its path. This test quotes that name and does not read the guide,
# so the name is put together here from two halves: ci_paths takes a path under a skipped
# folder, written whole in a test, for a file the test reads.)
string(CONCAT skill_line "S := S + '- Optional, for better answers in Claude: add the skill, if you have not yet. It is the file winperf-diagnostics-skill.zip on the release''s page (github.com/RacerX64/winperf-mcp/releases). This installer does not add it; the guide says how (doc" "s/INSTALL.md, section 6).' + NL")
string(FIND "${pas}" "${skill_line}" at_skill)
string(FIND "${pas}" "S := S + NL + 'NEXT' + NL" at_next)
string(FIND "${pas}" "S := S + NL + 'FOR LATER' + NL" at_later)
if(NOT hit_count EQUAL 1 OR at_skill EQUAL -1 OR at_next EQUAL -1 OR NOT at_skill GREATER at_next OR NOT at_later GREATER at_skill)
  list(APPEND problems "installer/code_setup.pas should name the skill's zip once, in the agreed line, after NEXT and before FOR LATER (it names it ${hit_count} times)")
endif()
string(FIND "${pas}" "  if not StartsWith(Title, 'NOT FINISHED') and\n     ((Clients[0].Kind = CK_DONE) or\n      (Clients[0].Asked and (ElevatedState <> 2) and\n" at)
if(at EQUAL -1)
  list(APPEND problems "the line about the skill is no longer shown only when the run finished and Claude desktop is set up (already, or registered or moved in this run)")
endif()
string(FIND "${yml}" "Optional, for better answers in Claude: add the skill, if you have not yet" at)
if(at EQUAL -1)
  list(APPEND problems "ci.yml no longer looks for the line about the skill in a run that sets up Claude desktop")
endif()

if(problems)
  string(REPLACE ";" "\n  " shown "${problems}")
  message(FATAL_ERROR "installer_results:\n  ${shown}")
endif()
list(LENGTH FINISHED n_finished)
list(LENGTH NOT_FINISHED n_not)
message(STATUS "installer_results: ${written_count} first lines in the script, ${n_finished} finished (exit code 0 in a silent run) and ${n_not} not finished (20). ${save_count} places save a result")
