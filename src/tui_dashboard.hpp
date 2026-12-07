#pragma once

#include <string>
#include <deque>
#include <vector>
#include <chrono>
#include <cstdint>
#include <memory>

#include "ntp_protocol.hpp"

namespace ntpsync {

/// Forward declaration
class TerminalController;

/// Colored ANSI output helpers
namespace ansi {
inline std::string reset()  { return "\033[0m"; }
inline std::string bold()   { return "\033[1m"; }
inline std::string dim()    { return "\033[2m"; }
inline std::string red()    { return "\033[31m"; }
inline std::string green()  { return "\033[32m"; }
inline std::string yellow() { return "\033[33m"; }
inline std::string blue()   { return "\033[34m"; }
inline std::string magenta(){ return "\033[35m"; }
inline std::string cyan()   { return "\033[36m"; }
inline std::string white()  { return "\033[37m"; }
inline std::string bgBlack(){ return "\033[40m"; }
inline std::string clearLine(){ return "\033[2K"; }
inline std::string hideCursor(){ return "\033[?25l"; }
inline std::string showCursor(){ return "\033[?25h"; }
} // namespace ansi

/// Sync state badge
enum class SyncState {
  LOCKED,   // |offset| < 2.0 ms  -> green
  SLEWING,  // 2.0 <= |offset| < 10 ms -> yellow
  STEPPING  // |offset| >= 10 ms -> red
};

inline SyncState computeSyncState(double offset_ms) {
  double abs_offset = std::abs(offset_ms);
  if (abs_offset < 2.0) return SyncState::LOCKED;
  if (abs_offset < 10.0) return SyncState::SLEWING;
  return SyncState::STEPPING;
}

inline std::string syncStateBadge(SyncState state) {
  switch (state) {
    case SyncState::LOCKED:   return ansi::green() + "[LOCKED]"  + ansi::reset();
    case SyncState::SLEWING:  return ansi::yellow() + "[SLEWING]" + ansi::reset();
    case SyncState::STEPPING: return ansi::red() + "[STEPPING]" + ansi::reset();
  }
  return "[UNKNOWN]";
}

/// NTP Packet header decoded fields
struct NtpHeaderFields {
  uint8_t li;        // Leap indicator (0-3)
  uint8_t vn;        // Version number
  uint8_t mode;      // Mode (3=client, 4=server)
  uint8_t stratum;
  uint8_t precision;
  int32_t rootDelay;
  int32_t rootDispersion;
  uint32_t refId;
};

/// Decode NTP header from raw byte
inline NtpHeaderFields decodeNtpHeader(const ntpsync::NtpPacket& pkt,
                                        int32_t root_delay, int32_t root_dispersion,
                                        uint32_t ref_id) {
  NtpHeaderFields h{};
  h.li = (pkt.li_vn_mode >> 6) & 0x03;
  h.vn = (pkt.li_vn_mode >> 3) & 0x07;
  h.mode = pkt.li_vn_mode & 0x07;
  h.stratum = pkt.stratum;
  h.precision = pkt.precision;
  h.rootDelay = root_delay;
  h.rootDispersion = root_dispersion;
  h.refId = ref_id;
  return h;
}

/// Format NTP timestamp as decimal + hex
inline std::string formatNtpDetailed(uint64_t ntp_ts) {
  uint32_t sec = static_cast<uint32_t>(ntp_ts >> 32);
  uint32_t frac = static_cast<uint32_t>(ntp_ts & 0xFFFFFFFFU);
  uint32_t unix_sec = sec - 2208988800U;
  std::time_t t = static_cast<std::time_t>(unix_sec);
  std::tm* tm_utc = std::gmtime(&t);
  char time_buf[32];
  std::strftime(time_buf, sizeof(time_buf), "%H:%M:%S", tm_utc);
  uint32_t frac_ms = (frac * 1000U) / 0x100000000U;
  char buf[64];
  snprintf(buf, sizeof(buf), "%s.%03u (0x%016llX)", time_buf, frac_ms,
           static_cast<unsigned long long>(ntp_ts));
  return std::string(buf);
}

/// A single exchange log entry
struct ExchangeEntry {
  int seq;
  std::string timestamp;  // Human readable
  double offset_ms;
  double delay_ms;
  double jitter_ms;
  std::string action;  // SLEW / STEP / OK
};

/// TUI Dashboard renderer - double-buffered, multi-pane
class TUIDashboard {
public:
  TUIDashboard(std::shared_ptr<TerminalController> term);
  ~TUIDashboard() = default;

  // Non-copyable
  TUIDashboard(const TUIDashboard&) = delete;
  TUIDashboard& operator=(const TUIDashboard&) = delete;

  /// Render the full dashboard and write to terminal
  /// \param host          Target host
  /// \param port          Target port
  /// \param stratum       Upstream stratum
  /// \param refId         Reference ID string (4 chars)
  /// \param interval_ms   Poll interval in ms
  /// \param offset_ms     Current clock offset
  /// \param delay_ms      Current round-trip delay
  /// \param jitter_ms     Current jitter
  /// \param slewRate      Active slew rate (ms/sec)
  /// \param driftPpm      Virtual drift (ppm)
  /// \param packetsSent   Packets sent
  /// \param packetsRecv   Packets received
  /// \param pktLossPct    Packet loss percentage
  /// \param header        Decoded NTP header from last response
  /// \param t1..t4        Latest timestamps
  /// \param offsetHistory Offset history (last 80 samples)
  /// \param delayHistory  Delay history (last 80 samples)
  /// \param exchangeLog   Rolling exchange log (last 6 entries)
  /// \param driftEnabled  Whether drift simulation is active
  /// \param paused        Whether polling is paused
  void render(const std::string& host, int port,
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
              bool driftEnabled, bool paused);

  /// Get terminal width/height (best effort)
  static int getTerminalWidth();
  static int getTerminalHeight();

private:
  std::shared_ptr<TerminalController> term_;

  // Panel renderers - append to output string
  void renderStatusBar(std::string& out, int width,
                       const std::string& host, int port,
                       int stratum, const std::string& refId,
                       int interval_ms, SyncState state) const;

  void renderTelemetryPanel(std::string& out, int startRow, int height,
                            double offset_ms, double delay_ms, double jitter_ms,
                            double slewRate, double driftPpm,
                            int packetsSent, int packetsRecv, double pktLossPct) const;

  void renderPacketFramePanel(std::string& out, int startRow, int height,
                              const NtpHeaderFields& header,
                              uint64_t t1, uint64_t t2, uint64_t t3, uint64_t t4) const;

  // Single-line renderers for telemetry and packet frame panels
  std::string renderTelemetryLine(int lineIdx,
                                  double offset_ms, double delay_ms, double jitter_ms,
                                  double slewRate, double driftPpm,
                                  int packetsSent, int packetsRecv, double pktLossPct) const;

  std::string renderPacketFrameLine(int lineIdx,
                                    const NtpHeaderFields& header,
                                    uint64_t ts) const;

  void renderGraphPanel(std::string& out, int startRow, int height, int width,
                        const std::deque<double>& offsetHistory,
                        const std::deque<double>& delayHistory) const;

  void renderLogPanel(std::string& out, int startRow, int height,
                      const std::deque<ExchangeEntry>& exchangeLog,
                      bool driftEnabled, bool paused) const;

  // Braille rendering helpers
  std::string renderBrailleGraph(const std::deque<double>& offsetHistory,
                                 const std::deque<double>& delayHistory,
                                 int width, int height) const;

  // Format helpers
  std::string formatMs(double val) const;
  std::string formatPpm(double val) const;
  std::string formatPct(double val) const;
  std::string getOffsetColor(double val) const;
  std::string getDelayColor(double val) const;
};

} // namespace ntpsync