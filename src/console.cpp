#include "../include/output.h"

#include <cstdio>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <io.h>
#include <windows.h>
#define ISATTY _isatty
#define FILENO _fileno
#else
#include <unistd.h>
#define ISATTY isatty
#define FILENO fileno
#endif

namespace report {

bool console_uses_unicode() {
#ifdef _WIN32
  const bool is_tty = ISATTY(FILENO(stdout)) != 0;
  if (!is_tty) return true;
  return console_uses_unicode(is_tty,
                              static_cast<unsigned int>(GetConsoleOutputCP()));
#else
  return true;
#endif
}

}  // namespace report
