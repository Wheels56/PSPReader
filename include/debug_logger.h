#pragma once

#include <cstdarg>
#include <cstdio>

// Writes debug.log, only when the PSPReader folder holds a file named
// debug.txt (logging is off otherwise, to spare the battery).
class DebugLogger {
public:
  static void Init();
  static void Log(const char *format, ...);
  static void Close();
  // Writes buffered lines to the Memory Stick. Quitting from the HOME
  // menu ends the app without Close(), so the log is flushed at most once
  // a second as lines come in, and by the main loop when it is idle.
  static void Flush();

private:
  static FILE *logFile;
};
