# installer_words.cmake - a tool's message quotes the installer's own label (Phase 14,
# build\p14-batch1.md, part 1; the design reviewer's condition of 2026-12-12).
#
# `history` without the service says: run the installer and choose "With the background
# service". That is true only while the installer's second choice begins with those words.
# The words are one constant, WP_INSTALLER_SERVICE_CHOICE in src/tools/service_words.h; this
# test fails unless RadioService.Caption in installer/code_setup.pas begins with exactly that
# text, and unless the messages use the constant and do not spell the words out again.
# (No semicolon in a problem's text: CMake reads one as the end of a list item and would
# print the sentence as two problems.)
#
# Run by ctest as:  cmake -DROOT=<repo> -P tests/installer_words.cmake

if(NOT ROOT)
  message(FATAL_ERROR "pass -DROOT=<repo>")
endif()

set(problems "")

file(READ "${ROOT}/src/tools/service_words.h" header)
if(NOT header MATCHES "#define WP_INSTALLER_SERVICE_CHOICE \"([^\"\n]+)\"")
  message(FATAL_ERROR "installer_words: src/tools/service_words.h does not define WP_INSTALLER_SERVICE_CHOICE as one string")
endif()
set(words "${CMAKE_MATCH_1}")

# ---- 1. the installer's label begins with the words (compared as plain text, not a pattern)
file(READ "${ROOT}/installer/code_setup.pas" pas)
string(REGEX MATCHALL "RadioService\\.Caption := '[^'\n]*'" captions "${pas}")
list(LENGTH captions count)
if(NOT count EQUAL 1)
  list(APPEND problems "installer/code_setup.pas: expected one line `RadioService.Caption := '...'`, found ${count}")
else()
  list(GET captions 0 line)
  string(REGEX REPLACE "^RadioService\\.Caption := '" "" label "${line}")
  string(REGEX REPLACE "'$" "" label "${label}")
  string(LENGTH "${words}" n)
  string(LENGTH "${label}" label_n)
  set(start "")
  if(NOT label_n LESS n)
    string(SUBSTRING "${label}" 0 ${n} start)
  endif()
  if(NOT start STREQUAL words)
    list(APPEND problems "the installer's choice reads [${label}] but the tools' messages quote [${words}]: change src/tools/service_words.h and installer/code_setup.pas together")
  endif()
endif()

# ---- 2. the messages take the words from the constant
foreach(rel "src/svc/svc_proxy.c" "src/tools/history.c") # history.c: the bundle's message (0.14.1)
  file(READ "${ROOT}/${rel}" text)
  if(NOT text MATCHES "WP_INSTALLER_SERVICE_CHOICE")
    list(APPEND problems "${rel}: the message no longer uses WP_INSTALLER_SERVICE_CHOICE")
  endif()
  string(FIND "${text}" "${words}" at)
  if(NOT at EQUAL -1)
    list(APPEND problems "${rel}: spells out [${words}]: use WP_INSTALLER_SERVICE_CHOICE so the test above covers it")
  endif()
endforeach()

if(problems)
  string(REPLACE ";" "\n  " shown "${problems}")
  message(FATAL_ERROR "installer_words:\n  ${shown}")
endif()
message(STATUS "installer_words: the installer's choice begins with [${words}], and the messages quote it from one constant")
