#include "terminal_controller.hpp"

#include <iostream>
#include <cstdlib>

#if defined(_WIN32) || defined(__WIN32__)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <conio.h>
#include <io.h>
#else
#include <termios.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/select.h>
#include <csignal>
#endif

namespace ntpsync {

std::atomic<bool> g_running{true};

//------------------------------------------------------------------------------
// Signal handlers
//------------------------------------------------------------------------------

#if defined(_WIN32) || defined(__WIN32__)
BOOL WINAPI CtrlHandler(DWORD signal) {
  (void)signal;
  g_running = false;
  return TRUE;
}
#else
void signalHandler(int signo) {
  (void)signo;
  g_running = false;
}
#endif

void installSignalHandlers() {
#if defined(_WIN32) || defined(__WIN32__)
  SetConsoleCtrlHandler(reinterpret_cast<PHANDLER_ROUTINE>(CtrlHandler), TRUE);
#else
  struct sigaction sa{};
  sa.sa_handler = signalHandler;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
#endif
}

void uninstallSignalHandlers() {
#if defined(_WIN32) || defined(__WIN32__)
  SetConsoleCtrlHandler(reinterpret_cast<PHANDLER_ROUTINE>(CtrlHandler), FALSE);
#else
  struct sigaction sa{};
  sa.sa_handler = SIG_DFL;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
#endif
}

//------------------------------------------------------------------------------
// TerminalController
//------------------------------------------------------------------------------

TerminalController::TerminalController()
    : active_(false)
#if defined(_WIN32) || defined(__WIN32__)
    , hStdin_(nullptr)
    , hStdout_(nullptr)
    , oldConsoleModeIn_(0)
    , oldConsoleModeOut_(0)
#endif
{
#if defined(_WIN32) || defined(__WIN32__)
  hStdin_ = GetStdHandle(STD_INPUT_HANDLE);
  hStdout_ = GetStdHandle(STD_OUTPUT_HANDLE);
  if (hStdin_ == INVALID_HANDLE_VALUE || hStdout_ == INVALID_HANDLE_VALUE) {
    return;
  }

  DWORD inMode = 0, outMode = 0;
  if (!GetConsoleMode(hStdin_, &inMode) || !GetConsoleMode(hStdout_, &outMode)) {
    return;
  }

  oldConsoleModeIn_ = inMode;
  oldConsoleModeOut_ = outMode;

  // Raw mode: disable line editing, echo, echoctl, etc.
  DWORD newInMode = inMode & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT |
                                ENABLE_PROCESSED_INPUT | ENABLE_WINDOW_INPUT);
  // Enable mouse? No. Keep simple.
  DWORD newOutMode = outMode & ~(ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT);
  newOutMode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING; // Enable ANSI escape codes

  if (!SetConsoleMode(hStdin_, newInMode) || !SetConsoleMode(hStdout_, newOutMode)) {
    return;
  }

  // Hide cursor
  CONSOLE_CURSOR_INFO cci{};
  cci.dwSize = 100;
  cci.bVisible = FALSE;
  SetConsoleCursorInfo(hStdout_, &cci);

  // Switch to alternate screen buffer
  COORD coord{0, 0};
  SMALL_RECT rect{0, 0, 0, 0};
  CONSOLE_SCREEN_BUFFER_INFOEX csbi{};
  csbi.cbSize = sizeof(csbi);
  if (!GetConsoleScreenBufferInfoEx(hStdout_, &csbi)) {
    return;
  }

  // Save current buffer info for restoration
  // We'll just use ANSI escape sequence for alt screen
  write("\033[?1049h");

  active_ = true;
#else
  if (tcgetattr(STDIN_FILENO, &oldTermios_) != 0) {
    return;
  }
  oldFlags_ = fcntl(STDIN_FILENO, F_GETFL, 0);
  if (oldFlags_ < 0) {
    return;
  }

  struct termios newTermios = oldTermios_;
  // Raw mode: disable canonical mode, echo, signals
  newTermios.c_lflag &= ~(ICANON | ECHO | ECHOE | ECHOK | ECHONL | ISIG | IEXTEN);
  newTermios.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
  newTermios.c_oflag &= ~(OPOST | ONLCR);
  newTermios.c_cc[VMIN] = 0;   // Return immediately
  newTermios.c_cc[VTIME] = 0;  // No timeout

  if (tcsetattr(STDIN_FILENO, TCSANOW, &newTermios) != 0) {
    return;
  }

  // Set stdin to non-blocking
  if (fcntl(STDIN_FILENO, F_SETFL, oldFlags_ | O_NONBLOCK) != 0) {
    // Restore termios on failure
    tcsetattr(STDIN_FILENO, TCSANOW, &oldTermios_);
    return;
  }

  // Hide cursor + alternate screen buffer
  write("\033[?25l\033[?1049h");

  active_ = true;
#endif
}

TerminalController::~TerminalController() {
  restore();
}

void TerminalController::restore() {
  if (!active_) return;

#if defined(_WIN32) || defined(__WIN32__)
  write("\033[?1049l"); // Exit alternate screen
  write("\033[?25h");   // Show cursor

  if (hStdin_ != INVALID_HANDLE_VALUE) {
    SetConsoleMode(hStdin_, oldConsoleModeIn_);
  }
  if (hStdout_ != INVALID_HANDLE_VALUE) {
    SetConsoleMode(hStdout_, oldConsoleModeOut_);
  }
#else
  write("\033[?1049l"); // Exit alternate screen
  write("\033[?25h");   // Show cursor

  tcsetattr(STDIN_FILENO, TCSANOW, &oldTermios_);
  fcntl(STDIN_FILENO, F_SETFL, oldFlags_);
#endif

  active_ = false;
}

bool TerminalController::keyAvailable() const {
  if (!active_) return false;

#if defined(_WIN32) || defined(__WIN32__)
  return _kbhit() != 0;
#else
  fd_set fds;
  FD_ZERO(&fds);
  FD_SET(STDIN_FILENO, &fds);
  timeval tv{};
  tv.tv_sec = 0;
  tv.tv_usec = 0;
  int result = select(STDIN_FILENO + 1, &fds, nullptr, nullptr, &tv);
  return result > 0;
#endif
}

int TerminalController::readKey() const {
  if (!active_) return 0;

#if defined(_WIN32) || defined(__WIN32__)
  if (!_kbhit()) return 0;
  int ch = _getch();
  // Handle arrow keys / function keys (they come as 0 or 0xE0 prefix)
  if (ch == 0 || ch == 0xE0) {
    int ch2 = _getch();
    // Map common keys
    switch (ch2) {
      case 72: return 259;  // Up arrow
      case 80: return 258;  // Down arrow
      case 77: return 260;  // Right arrow
      case 75: return 261;  // Left arrow
      default: return ch2;
    }
  }
  return ch;
#else
  char ch = 0;
  int bytes = read(STDIN_FILENO, &ch, 1);
  if (bytes <= 0) return 0;
  return static_cast<unsigned char>(ch);
#endif
}

void TerminalController::clearScreen() const {
  write("\033[2J\033[H");
}

void TerminalController::moveCursor(int row, int col) const {
  char buf[32];
  int len = snprintf(buf, sizeof(buf), "\033[%d;%dH", row, col);
  write(std::string(buf, static_cast<size_t>(len)));
}

void TerminalController::setCursorVisible(bool visible) const {
  if (visible) {
    write("\033[?25h");
  } else {
    write("\033[?25l");
  }
}

void TerminalController::setAltScreen(bool enable) const {
  if (enable) {
    write("\033[?1049h");
  } else {
    write("\033[?1049l");
  }
}

void TerminalController::write(const std::string& text) const {
#if defined(_WIN32) || defined(__WIN32__)
  if (hStdout_ != INVALID_HANDLE_VALUE) {
    DWORD written = 0;
    WriteFile(hStdout_, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
  } else {
    std::cout << text;
    std::cout.flush();
  }
#else
  std::cout << text;
  std::cout.flush();
#endif
}

} // namespace ntpsync