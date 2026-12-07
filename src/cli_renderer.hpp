#pragma once

#include <string>
#include <iostream>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <vector>
#include <deque>
#include <cmath>

namespace ntpsync {

/// ANSI escape-code terminal dashboard renderer
class CliRenderer {
public:
  /// Render the full terminal dashboard
  /// \param mode "server" or "client"
  /// \param target_endpoint target IP:port (for client) or bind IP:port (for server)
  /// \param stratum NTP stratum level
  /// \param t1..t4 NTP timestamps as 64-bit NTP values (seconds << 32 | frac)
  /// \param delay_ms round-trip delay in milliseconds
  /// \param offset_ms clock offset in milliseconds
  /// \param jitter_ms estimated jitter in milliseconds
  /// \param slew_rate_msps slew rate in ms per second (how fast offset corrects)
  /// \param history offset history values in ms (for chart)
  void render(const std::string& mode,
              const std::string& target_endpoint,
              int stratum,
              uint64_t t1, uint64_t t2, uint64_t t3, uint64_t t4,
              double delay_ms, double offset_ms, double jitter_ms,
              double slew_rate_msps,
              const std::deque<double>& history) {
    // Clear screen and move cursor to home
    std::cout << "\033[2J\033[H";

    // Header
    std::cout << "=== NetTimeSync " << (mode == "server" ? "Stratum-2 Server" : "NTP Client") << " ===\n\n";

    // Mode and endpoint
    std::cout << "Mode:      " << mode << "\n";
    std::cout << "Endpoint:  " << target_endpoint << "\n";
    std::cout << "Stratum:   " << stratum << "\n\n";

    // Timestamps
    std::cout << "Timestamps (NTP, 1900 epoch):\n";
    std::cout << "  T1 (Tx):  " << formatNtp(t1) << "\n";
    std::cout << "  T2 (Rx):  " << formatNtp(t2) << "\n";
    std::cout << "  T3 (Tx):  " << formatNtp(t3) << "\n";
    std::cout << "  T4 (Rx):  " << formatNtp(t4) << "\n\n";

    // Calculated values
    std::cout << "Results:\n";
    std::cout << std::fixed << std::setprecision(3);
    std::cout << "  Delay:    " << delay_ms << " ms\n";
    std::cout << "  Offset:   " << offset_ms << " ms  " << offsetSign(offset_ms) << "\n";
    std::cout << "  Jitter:   " << jitter_ms << " ms\n";
    std::cout << "  Slew:     " << slew_rate_msps << " ms/s\n\n";

    // ASCII line chart of offset convergence
    renderOffsetChart(history);

    std::cout << "\n========================================\n";
    std::cout << "Press Ctrl+C to exit\n";
    std::cout << "========================================\n";
  }

  /// Render a simple ASCII line chart of offset convergence
  /// \param history vector of offset values in ms
  static void renderOffsetChart(const std::deque<double>& history) {
    if (history.empty()) {
      std::cout << "Offset chart: no data yet\n";
      return;
    }

    // Chart width
    const int CHART_WIDTH = 50;
    const int CHART_HEIGHT = 10;

    // Find min/max for scaling
    double min_val = history.front();
    double max_val = history.front();
    for (double v : history) {
      if (v < min_val) min_val = v;
      if (v > max_val) max_val = v;
    }

    // Avoid zero range
    if (max_val == min_val) {
      max_val += 1.0;
    }

    // Scale values to chart height
    std::cout << "Offset Chart (last " << history.size() << " samples):\n";
    for (int row = CHART_HEIGHT - 1; row >= 0; --row) {
      double threshold = min_val + (max_val - min_val) * (row / static_cast<double>(CHART_HEIGHT));
      std::cout << "  ";
      for (size_t i = 0; i < history.size() && i < static_cast<size_t>(CHART_WIDTH); ++i) {
        if (history[i] >= threshold) {
          std::cout << "#";
        } else {
          std::cout << " ";
        }
      }
      std::cout << "\n";
    }

    // X-axis label
    std::cout << "  ";
    for (size_t i = 0; i < history.size() && i < static_cast<size_t>(CHART_WIDTH); ++i) {
      std::cout << "=";
    }
    std::cout << "\n";
    std::cout << "  Min: " << std::fixed << std::setprecision(1) << min_val
              << " ms  Max: " << max_val << " ms\n";
  }

  /// Format a 64-bit NTP timestamp as a readable string
  /// \param ntp_ts 64-bit NTP timestamp (seconds << 32 | frac, 1900 epoch)
  static std::string formatNtp(uint64_t ntp_ts) {
    uint32_t sec = static_cast<uint32_t>(ntp_ts >> 32);
    uint32_t frac = static_cast<uint32_t>(ntp_ts & 0xFFFFFFFFU);

    // Convert from 1900 epoch to 1970 epoch
    uint32_t unix_sec = sec - 2208988800U;  // NTP_DELTA

    // Compute fractional milliseconds
    uint32_t frac_ms = (frac * 1000U) / 0x100000000U;

    // Format as YYYY-MM-DD HH:MM:SS.mmm
    // Calculate calendar date from Unix timestamp
    // tm structure for conversion
    std::time_t t = static_cast<std::time_t>(unix_sec);
    std::tm* tm_utc = std::gmtime(&t);

    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", tm_utc);
    // Append milliseconds
    std::string result = std::string(buf) + ".";
    result += (frac_ms < 100 ? "0" : "") + std::to_string(frac_ms);
    // Pad to 3 digits
    while (result.size() - 19 < 3) result += "0";  // adjust for prefix length
    // Actually let's redo this more carefully
    int ms_part = static_cast<int>(frac_ms);
    std::string ms_str = std::to_string(ms_part);
    if (ms_str.size() < 3) ms_str = std::string(3 - ms_str.size(), '0') + ms_str;
    result = std::string(buf) + "." + ms_str;

    return result;
  }

  /// Get the offset sign as a visual indicator
  static std::string offsetSign(double offset_ms) {
    if (offset_ms > 0) return "+";
    if (offset_ms < 0) return "-";
    return " ";
  }

  /// Render a compact summary line (overwrites current line for live updating)
  /// \param mode "server" or "client"
  /// \param target_endpoint target/bind endpoint
  /// \param stratum stratum level
  /// \param delay_ms delay in ms
  /// \param offset_ms offset in ms
  /// \param jitter_ms jitter in ms
  static void renderCompact(const std::string& mode,
                            const std::string& target_endpoint,
                            int stratum,
                            double delay_ms, double offset_ms, double jitter_ms) {
    std::cout << "\033[2J\033[H";
    std::cout << "NetTimeSync - " << (mode == "server" ? "Server" : "Client") << "\n";
    std::cout << "----------------------------------------\n";
    std::cout << "Endpoint:  " << target_endpoint << "\n";
    std::cout << "Stratum:   " << stratum << "\n";
    std::cout << "Delay:     " << std::fixed << std::setprecision(2) << delay_ms << " ms\n";
    std::cout << "Offset:    " << offset_ms << " ms\n";
    std::cout << "Jitter:    " << jitter_ms << " ms\n";
    std::cout << "----------------------------------------\n";
    std::cout << "Ctrl+C to exit\n";
  }

private:
  // Helper to properly format the date
  static std::string pad2(int val) {
    std::string s = std::to_string(val);
    return s.size() < 2 ? "0" + s : s;
  }
};

} // namespace ntpsync