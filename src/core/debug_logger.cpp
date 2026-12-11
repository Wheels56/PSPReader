#include "debug_logger.h"
#include <cstring>
#include <pspthreadman.h>

namespace {
bool g_dirty = false;
unsigned int g_lastFlushUs = 0;
} // namespace

FILE *DebugLogger::logFile = nullptr;

void DebugLogger::Init() {
  // Off unless asked for: writing the log costs Memory Stick writes and
  // battery. A file named debug.txt in the PSPReader folder turns it on.
  FILE *marker = fopen("debug.txt", "r");
  if (!marker) {
    remove("debug.log"); // an old log would only mislead
    return;
  }
  fclose(marker);
  logFile = fopen("debug.log", "w");
  if (logFile) {
    fprintf(logFile, "=== PSPReader Debug Log ===\n");
    fflush(logFile);
  }
}

void DebugLogger::Log(const char *format, ...) {
  if (!logFile)
    return;

  va_list args, args2;
  va_start(args, format);
  va_copy(args2, args);
  vfprintf(logFile, format, args);
  vprintf(format, args2);
  printf("\n");
  va_end(args2);
  va_end(args);
  fprintf(logFile, "\n");
  g_dirty = true;
  if (sceKernelGetSystemTimeLow() - g_lastFlushUs >= 1000000)
    Flush();
}

void DebugLogger::Flush() {
  if (!logFile || !g_dirty)
    return;
  fflush(logFile);
  g_dirty = false;
  g_lastFlushUs = sceKernelGetSystemTimeLow();
}

void DebugLogger::Close() {
  if (logFile) {
    fprintf(logFile, "=== Log End ===\n");
    fclose(logFile);
    logFile = nullptr;
  }
}
