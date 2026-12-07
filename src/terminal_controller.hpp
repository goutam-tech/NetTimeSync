#pragma once

#include <string>
#include <atomic>
#include <chrono>

namespace ntpsync {

/// Global flag for graceful shutdown (signal-safe)
extern std::atomic<bool> g_running;

/// Install POSIX/Windows signal handlers that set g_running = false
void installSignalHandlers();

/// Uninstall signal handlers (restore defaults)
void uninstallSignalHandlers();

/// RAII class for raw terminal control.
/// Puts terminal into raw/non-canonical mode, hides cursor, uses alternate screen buffer.
/// Guarantees restoration on destruction.
class TerminalController {
public:
  TerminalController();
  ~TerminalController();

  // Non-copyable, non-movable
  TerminalController(const TerminalController&) = delete;
  TerminalController& operator=(const TerminalController&) = delete;

  /// Check if terminal is in TUI mode (successfully initialized)
  bool isActive() const { return active_; }

  /// Check if a key is available (non-blocking)
  bool keyAvailable() const;

  /// Read a key without blocking. Returns 0 if no key available.
  int readKey() const;

  /// Clear the screen and move cursor to home
  void clearScreen() const;

  /// Move cursor to position (row, col) - 1-indexed
  void moveCursor(int row, int col) const;

  /// Hide/show cursor
  void setCursorVisible(bool visible) const;

  /// Enable/disable alternate screen buffer
  void setAltScreen(bool enable) const;

  /// Write text to terminal (bypasses cout buffering for direct output)
  void write(const std::string& text) const;

private:
  void restore();

  bool active_;
#if defined(_WIN32) || defined(__WIN32__)
  void* hStdin_;
  void* hStdout_;
  unsigned long oldConsoleModeIn_;
  unsigned long oldConsoleModeOut_;
#else
  struct termios oldTermios_;
  int oldFlags_;
#endif
};

} // namespace ntpsync