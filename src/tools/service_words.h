/*
 * service_words.h - words a tool's message quotes from the installer's screens (Phase 14,
 * build\p14-batch1.md, part 1).
 *
 * When `history` cannot run because the background service is not there, its message tells
 * the person what to choose in the installer. The quoted choice must be the label the
 * installer really shows, so it is written once, here, and the test `installer_words`
 * (tests/installer_words.cmake) fails unless RadioService.Caption in
 * installer/code_setup.pas begins with exactly this text. Change both together.
 *
 * C note: a #define of a string literal can be joined to its neighbours by writing them side
 * by side ("choose \"" WP_INSTALLER_SERVICE_CHOICE "\"."): the compiler makes one string.
 */
#ifndef WP_TOOLS_SERVICE_WORDS_H
#define WP_TOOLS_SERVICE_WORDS_H

#define WP_INSTALLER_SERVICE_CHOICE "With the background service"

#endif
