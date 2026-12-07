#include "tui_dashboard.hpp"
#include "terminal_controller.hpp"
#include "ntp_protocol.hpp"

#include <iostream>
#include <sstream>
#include <iomanip>
#include <cmath>
#include <algorithm>
#include <cstring>

namespace ntpsync {

//------------------------------------------------------------------------------
// Terminal size detection
//------------------------------------------------------------------------------

#if defined(_WIN32) || defined(__WIN32__)
#include <windows.h>
#endif

int TUIDashboard::getTerminalWidth() {
#if defined(_WIN32) || defined(__WIN32__)
  CONSOLE_SCREEN_BUFFER_INFO csbi{};
  if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
    return static_cast<int>(csbi.srWindow.Right - csbi.srWindow.Left + 1);
  }
  return 80;
#else
  struct winsize w{};
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &w) == 0) {
    return static_cast<int>(w.ws_col);
  }
  return 80;
#endif
}

int TUIDashboard::getTerminalHeight() {
#if defined(_WIN32) || defined(__WIN32__)
  CONSOLE_SCREEN_BUFFER_INFO csbi{};
  if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
    return static_cast<int>(csbi.srWindow.Bottom - csbi.srWindow.Top + 1);
  }
  return 24;
#else
  struct winsize w{};
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &w) == 0) {
    return static_cast<int>(w.ws_row);
  }
  return 24;
#endif
}

//------------------------------------------------------------------------------
// Format helpers
//------------------------------------------------------------------------------

std::string TUIDashboard::formatMs(double val) const {
  char buf[32];
  snprintf(buf, sizeof(buf), "%+.3f", val);
  return std::string(buf);
}

std::string TUIDashboard::formatPpm(double val) const {
  char buf[32];
  snprintf(buf, sizeof(buf), "%+.1f ppm", val);
  return std::string(buf);
}

std::string TUIDashboard::formatPct(double val) const {
  char buf[32];
  snprintf(buf, sizeof(buf), "%.1f%%", val);
  return std::string(buf);
}

std::string TUIDashboard::getOffsetColor(double val) const {
  double a = std::abs(val);
  if (a < 2.0) return ansi::green();
  if (a < 10.0) return ansi::yellow();
  return ansi::red();
}

std::string TUIDashboard::getDelayColor(double val) const {
  if (val < 10.0) return ansi::green();
  if (val < 50.0) return ansi::yellow();
  return ansi::red();
}

//------------------------------------------------------------------------------
// Constructor
//------------------------------------------------------------------------------

TUIDashboard::TUIDashboard(std::shared_ptr<TerminalController> term)
    : term_(std::move(term)) {}

//------------------------------------------------------------------------------
// Main render
//------------------------------------------------------------------------------

void TUIDashboard::render(const std::string& host, int port,
                          int stratum, const std::string& refId,
                          int interval_ms,
                          double offset_ms, double delay_ms, double jitter_ms,
                          double slewRate, double driftPpm,
                          int packetsSent, int packetsRecv, double pktLossPct,
                          const NtpHeaderFields& header,
                          uint64_t t1, uint64_t t2, uint64_t t3, uint64_t t4,
                          const std::deque<double>& offsetHistory,
                          const std::deque<double>& delayHistory,
                          const std::deque<ExchangeEntry>& exchangeLog,
                          bool driftEnabled, bool paused) {

  int width = getTerminalWidth();
  int height = getTerminalHeight();

  if (width < 40) width = 40;
  if (height < 12) height = 12;

  SyncState state = computeSyncState(offset_ms);

  std::string out;
  out.reserve(width * height * 2);

  out += "\033[H";

  int statusRows = 2;
  int graphRows = std::max(6, height - 10);
  int logRows = 4;
  int midHeight = height - statusRows - graphRows - logRows;

  int leftCol = 1;
  int rightCol = width / 2 + 1;
  int leftWidth = width / 2;
  int rightWidth = width - width / 2;

  // ---- Status Bar ----
  renderStatusBar(out, width, host, port, stratum, refId, interval_ms, state);
  out += "\n";

  // ---- Upper panels ----
  for (int r = 0; r < midHeight; ++r) {
    int row = statusRows + 1 + r;
    term_->moveCursor(row, leftCol);

    std::string leftLine;
    std::string rightLine;

    if (r == 0) {
      leftLine = ansi::bold() + ansi::cyan() + " LIVE TELEMETRY & DISCIPLINE " + ansi::reset();
      rightLine = ansi::bold() + ansi::cyan() + " RFC 5905 PACKET FRAME (T1-T4) " + ansi::reset();
    } else if (r == 1) {
      leftLine = renderTelemetryLine(0, offset_ms, delay_ms, jitter_ms, slewRate, driftPpm,
                                     packetsSent, packetsRecv, pktLossPct);
      rightLine = renderPacketFrameLine(0, header, 0);
    } else if (r == 2) {
      leftLine = renderTelemetryLine(1, offset_ms, delay_ms, jitter_ms, slewRate, driftPpm,
                                     packetsSent, packetsRecv, pktLossPct);
      rightLine = renderPacketFrameLine(1, header, t1);
    } else if (r == 3) {
      leftLine = renderTelemetryLine(2, offset_ms, delay_ms, jitter_ms, slewRate, driftPpm,
                                     packetsSent, packetsRecv, pktLossPct);
      rightLine = renderPacketFrameLine(2, header, t2);
    } else if (r == 4) {
      leftLine = renderTelemetryLine(3, offset_ms, delay_ms, jitter_ms, slewRate, driftPpm,
                                     packetsSent, packetsRecv, pktLossPct);
      rightLine = renderPacketFrameLine(3, header, t3);
    } else if (r == 5) {
      leftLine = renderTelemetryLine(4, offset_ms, delay_ms, jitter_ms, slewRate, driftPpm,
                                     packetsSent, packetsRecv, pktLossPct);
      rightLine = renderPacketFrameLine(4, header, t4);
    } else {
      leftLine = std::string(leftWidth - 2, ' ');
      rightLine = std::string(rightWidth - 2, ' ');
    }

    if (static_cast<int>(leftLine.size()) > leftWidth - 2)
      leftLine = leftLine.substr(0, leftWidth - 2);
    leftLine.resize(leftWidth - 2, ' ');

    if (static_cast<int>(rightLine.size()) > rightWidth - 2)
      rightLine = rightLine.substr(0, rightWidth - 2);
    rightLine.resize(rightWidth - 2, ' ');

    out += " " + leftLine + " " + rightLine + "\n";
  }

  // ---- Graph Panel ----
  out += renderBrailleGraph(offsetHistory, delayHistory, width, graphRows);
  out += "\n";

  // ---- Log Panel + Hotkeys ----
  renderLogPanel(out, 0, logRows, exchangeLog, driftEnabled, paused);

  term_->write(out);
}

//------------------------------------------------------------------------------
// Status Bar
//------------------------------------------------------------------------------

void TUIDashboard::renderStatusBar(std::string& out, int width,
                                   const std::string& host, int port,
                                   int stratum, const std::string& refId,
                                   int interval_ms, SyncState state) const {
  out += ansi::bold() + ansi::white() + "NetTimeSync Client Dashboard" + ansi::reset();
  out += "  ";
  out += "Endpoint: " + ansi::cyan() + host + ":" + std::to_string(port) + ansi::reset();
  out += "  ";
  out += "Stratum: " + ansi::magenta() + std::to_string(stratum) + ansi::reset();
  out += "  ";
  out += "RefID: " + ansi::blue() + refId + ansi::reset();
  out += "  ";
  out += "Poll: " + std::to_string(interval_ms) + "ms";
  out += "  ";
  out += "State: " + syncStateBadge(state);
  out += "  ";
  out += ansi::dim() + "Ctrl+C to quit" + ansi::reset();
}

//------------------------------------------------------------------------------
// Telemetry Panel Lines
//------------------------------------------------------------------------------

std::string TUIDashboard::renderTelemetryLine(int lineIdx,
                                              double offset_ms, double delay_ms, double jitter_ms,
                                              double slewRate, double driftPpm,
                                              int packetsSent, int packetsRecv, double pktLossPct) const {
  std::ostringstream os;
  os << std::fixed << std::setprecision(3);

  switch (lineIdx) {
    case 0:
      os << " Offset (θ):  " << getOffsetColor(offset_ms) << formatMs(offset_ms) << ansi::reset() << " ms";
      break;
    case 1:
      os << " Delay (δ):   " << getDelayColor(delay_ms) << formatMs(delay_ms) << ansi::reset() << " ms";
      break;
    case 2:
      os << " Jitter:      " << getDelayColor(jitter_ms) << formatMs(jitter_ms) << ansi::reset() << " ms";
      break;
    case 3:
      os << " Slew Rate:   " << ansi::cyan() << formatMs(slewRate) << ansi::reset() << " ms/sec";
      break;
    case 4:
      os << " Drift:       " << ansi::magenta() << formatPpm(driftPpm) << ansi::reset();
      break;
    default:
      os << "";
      break;
  }
  return os.str();
}

std::string TUIDashboard::renderPacketFrameLine(int lineIdx,
                                                const NtpHeaderFields& header,
                                                uint64_t ts) const {
  std::ostringstream os;
  os << std::fixed << std::setprecision(3);

  switch (lineIdx) {
    case 0:
      os << " LI=" << (int)header.li
         << " VN=" << (int)header.vn
         << " Mode=" << (int)header.mode
         << " Stratum=" << (int)header.stratum
         << " Prec=" << (int)header.precision;
      break;
    case 1:
      os << " RootDelay=" << header.rootDelay << "us";
      os << " RootDisp=" << header.rootDispersion << "us";
      os << " RefID=";
      {
        char id[5] = {
          static_cast<char>((header.refId >> 24) & 0xFF),
          static_cast<char>((header.refId >> 16) & 0xFF),
          static_cast<char>((header.refId >> 8) & 0xFF),
          static_cast<char>(header.refId & 0xFF),
          0
        };
        os << id;
      }
      break;
    case 2:
      os << " T1: " << formatNtpDetailed(ts);
      break;
    case 3:
      os << " T2: " << formatNtpDetailed(ts);
      break;
    case 4:
      os << " T3: " << formatNtpDetailed(ts);
      break;
    default:
      os << "";
      break;
  }
  return os.str();
}

//------------------------------------------------------------------------------
// Braille Graph
//------------------------------------------------------------------------------

static const uint8_t brailleDots[8] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80};

static uint32_t brailleCodePoint(int col, int row, bool on) {
  if (!on) return 0x2800;
  uint8_t dot = 0;
  int dotNum = 0;
  if (col == 0) {
    switch (row) {
      case 0: dotNum = 1; break;
      case 1: dotNum = 2; break;
      case 2: dotNum = 3; break;
      case 3: dotNum = 7; break;
    }
  } else {
    switch (row) {
      case 0: dotNum = 4; break;
      case 1: dotNum = 5; break;
      case 2: dotNum = 6; break;
      case 3: dotNum = 8; break;
    }
  }
  return 0x2800 | brailleDots[dotNum - 1];
}

std::string TUIDashboard::renderBrailleGraph(const std::deque<double>& offsetHistory,
                                             const std::deque<double>& delayHistory,
                                             int width, int height) const {
  std::ostringstream os;

  if (offsetHistory.empty()) {
    os << "  " << ansi::dim() << "No data yet" << ansi::reset() << "\n";
    return os.str();
  }

  int graphWidth = width - 4;
  int graphHeight = height - 2;

  if (graphWidth < 4 || graphHeight < 2) {
    os << "  " << ansi::dim() << "Terminal too small for graph" << ansi::reset() << "\n";
    return os.str();
  }

  int brailleCols = graphWidth / 2;
  int brailleRows = graphHeight / 4;

  if (brailleCols < 1 || brailleRows < 1) {
    os << "  " << ansi::dim() << "Terminal too small for graph" << ansi::reset() << "\n";
    return os.str();
  }

  double minOffset = 0.0, maxOffset = 0.0;
  for (double v : offsetHistory) {
    if (v < minOffset) minOffset = v;
    if (v > maxOffset) maxOffset = v;
  }
  if (minOffset > 0.0) minOffset = 0.0;
  if (maxOffset < 0.0) maxOffset = 0.0;
  double offsetRange = maxOffset - minOffset;
  if (offsetRange < 0.1) offsetRange = 0.1;

  double minDelay = 0.0, maxDelay = 0.0;
  for (double v : delayHistory) {
    if (v < minDelay) minDelay = v;
    if (v > maxDelay) maxDelay = v;
  }
  double delayRange = maxDelay - minDelay;
  if (delayRange < 0.1) delayRange = 0.1;

  size_t numSamples = offsetHistory.size();
  if (numSamples == 0) numSamples = 1;

  std::vector<std::vector<uint32_t>> grid(brailleRows, std::vector<uint32_t>(brailleCols, 0x2800));

  for (size_t i = 0; i < numSamples && i < static_cast<size_t>(brailleCols * 2); ++i) {
    int col = static_cast<int>((static_cast<double>(i) / (numSamples - 1 > 0 ? numSamples - 1 : 1)) * (brailleCols * 2 - 1));
    int brailleCol = col / 2;
    int subCol = col % 2;

    if (brailleCol >= brailleCols) continue;

    double offVal = offsetHistory[i];
    int offRow;
    if (offVal >= 0) {
      offRow = static_cast<int>((offVal / maxOffset) * (brailleRows * 4 - 1));
      if (offRow < 0) offRow = 0;
    } else {
      offRow = static_cast<int>((offVal / minOffset) * (brailleRows * 4 - 1));
      offRow = (brailleRows * 4 - 1) + offRow;
      if (offRow > brailleRows * 4 - 1) offRow = brailleRows * 4 - 1;
      if (offRow < 0) offRow = 0;
    }
    if (offRow > brailleRows * 4 - 1) offRow = brailleRows * 4 - 1;
    if (offRow < 0) offRow = 0;

    int bRow = offRow / 4;
    int bSubRow = offRow % 4;

    if (bRow < brailleRows && bRow >= 0) {
      grid[bRow][brailleCol] = brailleCodePoint(subCol, bSubRow, true);
    }

    double delVal = delayHistory[i];
    int delRow;
    if (delayRange > 0.001) {
      delRow = static_cast<int>((delVal - minDelay) / delayRange * (brailleRows * 4 - 1));
    } else {
      delRow = brailleRows * 4 - 1;
    }
    if (delRow < 0) delRow = 0;
    if (delRow > brailleRows * 4 - 1) delRow = brailleRows * 4 - 1;

    int dbRow = delRow / 4;
    int dbSubRow = delRow % 4;

    if (dbRow < brailleRows && dbRow >= 0) {
      uint32_t existing = grid[dbRow][brailleCol];
      if (existing == 0x2800) {
        grid[dbRow][brailleCol] = brailleCodePoint(subCol, dbSubRow, true);
      }
    }
  }

  int centerRow;
  if (minOffset == 0.0 && maxOffset == 0.0) {
    centerRow = brailleRows * 4 / 2;
  } else if (maxOffset == 0.0) {
    centerRow = brailleRows * 4 - 1;
  } else if (minOffset == 0.0) {
    centerRow = 0;
  } else {
    centerRow = static_cast<int>((0.0 - minOffset) / offsetRange * (brailleRows * 4 - 1));
  }
  if (centerRow < 0) centerRow = 0;
  if (centerRow > brailleRows * 4 - 1) centerRow = brailleRows * 4 - 1;
  int cRow = centerRow / 4;
  int cSubRow = centerRow % 4;
  if (cRow < brailleRows) {
    for (int c = 0; c < brailleCols; ++c) {
      grid[cRow][c] = brailleCodePoint(c % 2, cSubRow, true);
    }
  }

  os << "  " << ansi::bold() + ansi::cyan() + "Drift Convergence (offset=θ, delay=δ)" + ansi::reset() << "\n";
  for (int r = 0; r < brailleRows; ++r) {
    os << "  ";
    for (int c = 0; c < brailleCols; ++c) {
      uint32_t cp = grid[r][c];
      if (cp >= 0x2800 && cp <= 0x28FF) {
        uint32_t val = cp - 0x2800;
        os << static_cast<char>(0xE0 | (val >> 12))
           << static_cast<char>(0x80 | ((val >> 6) & 0x3F))
           << static_cast<char>(0x80 | (val & 0x3F));
      } else {
        os << " ";
      }
    }
    os << "\n";
  }

  os << "  ";
  for (int c = 0; c < graphWidth; ++c) {
    if (c % 10 == 0) {
      os << ansi::dim() << "+" << ansi::reset();
    } else {
      os << ansi::dim() << "-" << ansi::reset();
    }
  }
  os << "\n";

  os << "  " << ansi::red() << "θ min:" << ansi::reset() << " " << formatMs(minOffset)
     << "  " << ansi::green() << "θ max:" << ansi::reset() << " " << formatMs(maxOffset)
     << "  " << ansi::blue() << "δ max:" << ansi::reset() << " " << formatMs(maxDelay) << " ms\n";

  return os.str();
}

//------------------------------------------------------------------------------
// Log Panel
//------------------------------------------------------------------------------

void TUIDashboard::renderLogPanel(std::string& out, int startRow, int height,
                                  const std::deque<ExchangeEntry>& exchangeLog,
                                  bool driftEnabled, bool paused) const {
  (void)startRow;

  out += ansi::bold() + ansi::cyan() + " EXCHANGE LOG & CONTROLS " + ansi::reset() + "\n";

  out += "  " + ansi::dim() + "Seq" + ansi::reset() + "  ";
  out += ansi::dim() + "Offset" + ansi::reset() + "   ";
  out += ansi::dim() + "Delay" + ansi::reset() + "   ";
  out += ansi::dim() + "Jitter" + ansi::reset() + "   ";
  out += ansi::dim() + "Action" + ansi::reset() + "\n";

  size_t start = exchangeLog.size() > 6 ? exchangeLog.size() - 6 : 0;
  for (size_t i = start; i < exchangeLog.size(); ++i) {
    const auto& e = exchangeLog[i];
    out += "  " + std::to_string(e.seq) + "  ";
    out += getOffsetColor(e.offset_ms) + formatMs(e.offset_ms) + ansi::reset() + "  ";
    out += getDelayColor(e.delay_ms) + formatMs(e.delay_ms) + ansi::reset() + "  ";
    out += getDelayColor(e.jitter_ms) + formatMs(e.jitter_ms) + ansi::reset() + "  ";
    std::string actionColor = (e.action == "STEP") ? ansi::red() :
                              (e.action == "SLEW") ? ansi::yellow() : ansi::green();
    out += actionColor + e.action + ansi::reset() + "\n";
  }

  out += "\n  " + ansi::bold() + "Hotkeys:" + ansi::reset() + "  ";
  out += ansi::cyan() + "[+]" + ansi::reset() + "/[-]" + ansi::cyan() + "[-] " + ansi::reset() + "Inject ±100ms skew  ";
  out += ansi::cyan() + "[d]" + ansi::reset() + " Toggle drift  ";
  out += ansi::cyan() + "[p]" + ansi::reset() + " Pause/Resume  ";
  out += ansi::cyan() + "[r]" + ansi::reset() + " Reset  ";
  out += ansi::cyan() + "[q]" + ansi::reset() + " Quit";

  if (paused) {
    out += "  " + ansi::red() + ansi::bold() + "[PAUSED]" + ansi::reset();
  }
  if (driftEnabled) {
    out += "  " + ansi::magenta() + ansi::bold() + "[DRIFT ON]" + ansi::reset();
  }

  out += "\n";
}

} // namespace ntpsync