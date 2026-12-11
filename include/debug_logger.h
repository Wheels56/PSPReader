#pragma once

#include <cstdarg>
#include <cstdio>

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
