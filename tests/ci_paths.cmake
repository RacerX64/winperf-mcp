# ci_paths.cmake - the path rule of .github/workflows/ci.yml and the files a build or a test
# reads stay in step (Phase 13, step 0; build\p13-batch0.md S2 and S3).
#
# CI does not run for a pull request that changes only documents: docs/ (but not
# docs/schemas/), a .md file in the repository's root, LICENSE. (skills/ counted as documents
# until Phase 14. A release carries the skill as a zip that CI packs and checks, so it is source.) That is safe only
# while no build, test, lint or CI step reads one of those files. This test fails when:
#   1. the workflow's `paths:` list is not the list written below;
#   2. a file of the build identity (DESIGN.md D17; the build's own list) would be skipped;
#   3. a build script, a test or a CI step names a file under a skipped path.
# So a new test that reads docs/TOOLS.md fails here until the rule counts that file as source.
#
# One stated exception (Phase 14; the design reviewer, 2026-12-13): the release notes are made
# from the changelog in the repository's root, which stays a document. The script that reads
# it (installer/ci/draft-release.ps1) is run for a tag, and a tag's run ignores this rule. On a
# pull request the installer_release job runs it as a dry run on whatever changelog the tree
# holds, so a pull request that changes only the changelog starts no run and its section is
# first read by that script at the next full run. The script's own test (release_files) reads
# a sample kept under tests/release, not the changelog.
#
# Run by ctest as:  cmake -DROOT=<repo> -DLIST=<build>/generated/build_id_files.txt -P tests/ci_paths.cmake

if(NOT ROOT OR NOT LIST)
  message(FATAL_ERROR "pass -DROOT=<repo> -DLIST=<build_id_files.txt>")
endif()

# The rule, as GitHub reads it: patterns in order, the last one that matches a path decides;
# "!" excludes. A run starts when at least one changed file is left included.
# `**` matches anything, `*` anything but "/".
set(RULE "'**', '!docs/**', 'docs/schemas/**', '!*.md', '!LICENSE'")
string(REGEX MATCHALL "'[^']+'" patterns "${RULE}")

set(problems "")

# ---- 1. the workflow carries exactly this rule, and still runs for tags and by hand
file(READ "${ROOT}/.github/workflows/ci.yml" yml)
string(REPLACE "\r" "" yml "${yml}")
if(NOT yml MATCHES "\n  pull_request:\n    paths: \\[([^\n]*)\\]\n")
  list(APPEND problems "ci.yml: no `paths: [...]` line directly under `pull_request:`")
elseif(NOT CMAKE_MATCH_1 STREQUAL RULE)
  list(APPEND problems "ci.yml: paths is [${CMAKE_MATCH_1}], this test expects [${RULE}]: change both together")
endif()
if(yml MATCHES "paths-ignore")
  list(APPEND problems "ci.yml: paths-ignore is not used; the rule is the one `paths:` list")
endif()
if(NOT yml MATCHES "\n  push:\n    tags: \\['v\\*'\\]\n")
  list(APPEND problems "ci.yml: a pushed tag v* must start the full run (`push:` with `tags: ['v*']`)")
endif()
if(NOT yml MATCHES "\n  workflow_dispatch:")
  list(APPEND problems "ci.yml: workflow_dispatch (the manual run) is missing")
endif()
if(yml MATCHES "\n  push:\n    branches:")
  list(APPEND problems "ci.yml: no run on a push to a branch (the pull request's run is the one)")
endif()

# ---- the rule as a function: sets ${out} to TRUE when a change to `path` alone starts no run
function(ci_skipped path out)
  set(included FALSE)
  foreach(quoted IN LISTS patterns)
    string(REGEX REPLACE "^'(.*)'$" "\\1" pat "${quoted}")
    set(negative FALSE)
    if(pat MATCHES "^!")
      set(negative TRUE)
      string(SUBSTRING "${pat}" 1 -1 pat)
    endif()
    string(REPLACE "." "\\." re "${pat}")
    string(REPLACE "**" "<ANY>" re "${re}")
    string(REPLACE "*" "[^/]*" re "${re}")
    string(REPLACE "<ANY>" ".*" re "${re}")
    if(path MATCHES "^${re}$")
      if(negative)
        set(included FALSE)
      else()
        set(included TRUE)
      endif()
    endif()
  endforeach()
  if(included)
    set(${out} FALSE PARENT_SCOPE)
  else()
    set(${out} TRUE PARENT_SCOPE)
  endif()
endfunction()

# The rule means what the comment above says (so a slip in this script shows, too).
foreach(p docs/STATUS.md docs/ROADMAP.md README.md PRIVACY.md LICENSE)
  ci_skipped("${p}" s)
  if(NOT s)
    list(APPEND problems "${p} is a document, but the rule starts a run for it")
  endif()
endforeach()
foreach(p .github/workflows/ci.yml .gitattributes CMakeLists.txt CMakePresets.json
          cmake/build_id.cmake docs/schemas/history.output.json scripts/pipe-limits.ps1
          scripts/ci-msvc-env.ps1 scripts/package-skill.ps1 scripts/package-bundle.ps1 skills/winperf-diagnostics/SKILL.md
          src/main.c tests/lint.cmake tests/fuzz/README.md third_party/yyjson/yyjson.c)
  ci_skipped("${p}" s)
  if(s)
    list(APPEND problems "${p} is skipped by the rule; a change to it must start the full run")
  endif()
endforeach()

# ---- 2. nothing the exe is built from is skipped
file(STRINGS "${LIST}" id_files)
list(LENGTH id_files id_count)
if(id_count LESS 100)
  list(APPEND problems "${LIST}: only ${id_count} files listed; this is not the build identity list")
endif()
foreach(rel IN LISTS id_files)
  ci_skipped("${rel}" s)
  if(s)
    list(APPEND problems "${rel} is in the build identity (D17) but skipped by the rule")
  endif()
endforeach()

# ---- 3. no build script, test or CI step names a file under a skipped path
file(GLOB hash_files "${ROOT}/CMakeLists.txt" "${ROOT}/cmake/*.cmake" "${ROOT}/tests/*.cmake"
     "${ROOT}/.github/workflows/*.yml" "${ROOT}/scripts/pipe-limits.ps1"
     "${ROOT}/scripts/ci-msvc-env.ps1" "${ROOT}/scripts/package-skill.ps1"
     "${ROOT}/scripts/package-bundle.ps1")
file(GLOB_RECURSE c_files "${ROOT}/tests/*.mjs" "${ROOT}/tests/*.c" "${ROOT}/tests/*.h")
set(scanned 0)
foreach(f IN LISTS hash_files c_files)
  file(RELATIVE_PATH rel "${ROOT}" "${f}")
  if(rel STREQUAL "tests/ci_paths.cmake")
    continue()   # this file spells the rule out
  endif()
  file(READ "${f}" text)
  string(REPLACE "\r" "" text "${text}")
  if(f IN_LIST hash_files)
    string(REGEX REPLACE "#[^\n]*" " " text "${text}")            # comments
    string(REGEX REPLACE "\n    paths: [^\n]*" " " text "${text}")  # the rule itself, in ci.yml
  else()
    string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" " " text "${text}")
    string(REGEX REPLACE "//[^\n]*" " " text "${text}")
  endif()
  math(EXPR scanned "${scanned} + 1")
  # a path under docs/, or a root document reached as a path (.../README.md)
  string(REGEX MATCHALL "(docs)[/\\\\][A-Za-z0-9_.*/\\\\-]*|[/\\\\}](README|CHANGELOG|PRIVACY|DESIGN|CONTRIBUTING|CLAUDE)\\.md|[/\\\\}]LICENSE" names "${text}")
  foreach(name IN LISTS names)
    string(REPLACE "\\" "/" name "${name}")
    string(REGEX REPLACE "^[/}]" "" name "${name}")
    string(REGEX REPLACE "[.]$" "" name "${name}")   # a sentence's full stop
    if(name MATCHES "^docs/schemas(/|$)")
      continue()
    endif()
    list(APPEND problems "${rel} names ${name}, which the rule skips: a change there would not be tested. Count it as source in ci.yml and in this test")
  endforeach()
endforeach()
if(scanned LESS 50)
  list(APPEND problems "only ${scanned} build and test files were scanned; this test is not looking where it expects")
endif()

if(problems)
  string(REPLACE ";" "\n  " shown "${problems}")
  message(FATAL_ERROR "ci_paths:\n  ${shown}")
endif()
message(STATUS "ci_paths: the rule matches ci.yml; ${id_count} build-identity files start a run; ${scanned} build and test files name no skipped path")
