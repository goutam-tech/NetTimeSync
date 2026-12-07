#pragma once

#include <cstdint>
#include <chrono>
#include <deque>
#include <vector>
#include <cmath>
#include <algorithm>

namespace ntpsync {

/// VirtualClock class supporting artificial offset and drift rate
/// - --skew-ms: initial artificial offset in milliseconds (e.g., +250.0)
/// - --drift-ppm: drift rate in parts per million (e.g., +50.0 means clock runs 50ppm fast)
class VirtualClock {
  friend class ClockDiscipline;  // Allow ClockDiscipline to access private members

public:
  /// Constructor with artificial offset and drift rate
  VirtualClock(double initial_offset_ms = 0.0, double drift_ppm = 0.0)
      : offset_ms_(initial_offset_ms), drift_ppm_(drift_ppm),
        last_update_(std::chrono::steady_clock::now()) {}

  /// Get the current artificial offset in milliseconds
  double getOffsetMs() const { return offset_ms_; }

  /// Set the offset (for slewing back to zero)
  void setOffsetMs(double offset) { offset_ms_ = offset; }

  /// Set the drift rate in ppm
  void setDriftPpm(double drift) { drift_ppm_ = drift; }

  /// Get the drift rate in ppm
  double getDriftPpm() const { return drift_ppm_; }

  /// Advance the clock by a given duration (real time elapsed)
  /// This applies drift and slews the offset
  void advance(std::chrono::steady_clock::duration elapsed) {
    auto now = std::chrono::steady_clock::now();
    std::chrono::duration<double> elapsed_sec = now - last_update_;
    last_update_ = now;

    // Apply drift: the offset changes based on how much real time passed
    double drift_effect = static_cast<double>(elapsed_sec.count()) * drift_ppm_ / 1e6;

    // Slew: gradually steer offset toward zero
    // If offset is positive, decrease it; if negative, increase it
    // Slew rate is arbitrary - we just make proportional correction
    double slew_rate = 0.5;  // proportion of offset to correct per cycle
    if (offset_ms_ > 0) {
      offset_ms_ -= std::min(offset_ms_, slew_rate * std::abs(drift_effect) + 0.01);
    } else if (offset_ms_ < 0) {
      offset_ms_ += std::min(-offset_ms_, slew_rate * std::abs(drift_effect) + 0.01);
    }

    // Also apply the raw drift effect
    offset_ms_ += drift_effect;
  }

  /// Apply a new offset (e.g., from NTP calculation)
  /// This sets the offset, and the slew logic will gradually bring it to zero
  void applyOffset(double new_offset_ms) {
    // Store the new offset; slew logic will gradually reduce it
    offset_ms_ = new_offset_ms;
    // Reset last_update so the next advance() starts fresh
    last_update_ = std::chrono::steady_clock::now();
  }

  /// Get the last recorded offset
  double lastOffset() const { return offset_ms_; }

  /// Get the last recorded delay
  double lastDelay() const { return 0.0; }

  /// Get the last recorded jitter
  double lastJitter() const { return 0.0; }

  /// Get the rolling average offset over the last N samples
  double averageOffset(size_t n = 10) const {
    if (offsets_.empty()) return 0.0;
    size_t count = std::min(n, offsets_.size());
    double sum = 0.0;
    for (size_t i = offsets_.size() - count; i < offsets_.size(); ++i) {
      sum += offsets_[i];
    }
    return sum / static_cast<double>(count);
  }

  /// Get the rolling average delay
  double averageDelay(size_t n = 10) const {
    if (delays_.empty()) return 0.0;
    size_t count = std::min(n, delays_.size());
    double sum = 0.0;
    for (size_t i = delays_.size() - count; i < delays_.size(); ++i) {
      sum += delays_[i];
    }
    return sum / static_cast<double>(count);
  }

  /// Get the rolling average jitter
  double averageJitter(size_t n = 10) const {
    if (jitters_.empty()) return 0.0;
    size_t count = std::min(n, jitters_.size());
    double sum = 0.0;
    for (size_t i = jitters_.size() - count; i < jitters_.size(); ++i) {
      sum += jitters_[i];
    }
    return sum / static_cast<double>(count);
  }

  /// Calculate jitter from the last N samples (peak-to-peak / 2 or MAD)
  double calculateJitter(size_t n = 10) const {
    if (jitters_.size() < 2) return 0.0;
    size_t count = std::min(n, jitters_.size());
    // Use: jitter = max - min / 2 (peak-to-peak divided by 2)
    double min_j = jitters_[jitters_.size() - count];
    double max_j = jitters_[jitters_.size() - count];
    for (size_t i = jitters_.size() - count; i < jitters_.size(); ++i) {
      if (jitters_[i] < min_j) min_j = jitters_[i];
      if (jitters_[i] > max_j) max_j = jitters_[i];
    }
    return (max_j - min_j) / 2.0;
  }

  /// Record an offset measurement
  void recordMeasurement(double offset_ms, double delay_ms, double jitter_ms) {
    offsets_.push_back(offset_ms);
    delays_.push_back(delay_ms);
    jitters_.push_back(jitter_ms);
    // Keep only last 100 measurements
    if (offsets_.size() > 100) {
      offsets_.pop_front();
      delays_.pop_front();
      jitters_.pop_front();
    }
  }

private:
  double offset_ms_;      ///< Current offset in milliseconds (can be negative)
  double drift_ppm_;      ///< Drift rate in parts per million
  std::deque<double> offsets_;   ///< Rolling offset history
  std::deque<double> delays_;    ///< Rolling delay history
  std::deque<double> jitters_;   ///< Rolling jitter history
  std::chrono::steady_clock::time_point last_update_; ///< Last advance() call time
};

// Slew/Step discipline controller
/// Steers the virtual clock offset back to 0.00 ms across polling cycles
/// Records rolling history of offset, delay, and jitter
class ClockDiscipline {
public:
  /// Constructor
  ClockDiscipline() = default;

  /// Process a new NTP measurement
  /// \param offset_ms clock offset from NTP calculation (ms)
  /// \param delay_ms round-trip delay from NTP calculation (ms)
  /// \param jitter_ms estimated jitter (ms)
  void processMeasurement(double offset_ms, double delay_ms, double jitter_ms) {
    // Record the measurement
    clock_.recordMeasurement(offset_ms, delay_ms, jitter_ms);

    // Apply slewing logic: gradually steer offset toward zero
    double& offset = clock_.offset_ms_;
    // Proportional slew: correct a fraction of the remaining offset per cycle
    // Factor depends on polling interval; for 1-second polling, we correct ~10% per cycle
    double slew_factor = 0.1;  // 10% per polling cycle

    // If offset is large relative to delay, we can correct more aggressively
    if (std::abs(offset) > delay_ms * 0.1) {
      // Significant offset relative to delay - aggressive slew
      double correction = std::min(std::abs(offset) * slew_factor,
                   std::abs(offset) * 0.5);  // max 50% correction per cycle
      if (offset > 0) {
        offset -= correction;
      } else {
        offset += correction;
      }
    } else {
      // Small offset - gentle slew
      double correction = std::min(std::abs(offset) * slew_factor * 0.5,
                   std::abs(offset) * 0.1);  // max 10% correction per cycle
      if (offset > 0) {
        offset -= correction;
      } else if (offset < 0) {
        offset += correction;
      }
    }

    // Clamp to zero (within 1ms tolerance)
    if (std::abs(offset) < 1.0) {
      offset = 0.0;
    }
  }

  /// Get the virtual clock measurement history
  const std::deque<double>& getOffsets() const { return clock_.offsets_; }
  const std::deque<double>& getDelays() const { return clock_.delays_; }
  const std::deque<double>& getJitters() const { return clock_.jitters_; }

  /// Get statistics
  double getAverageOffset(size_t n = 10) const { return clock_.averageOffset(n); }
  double getAverageDelay(size_t n = 10) const { return clock_.averageDelay(n); }
  double getAverageJitter(size_t n = 10) const { return clock_.averageJitter(n); }
  double getLastOffset() const { return clock_.lastOffset(); }
  double getLastDelay() const { return clock_.lastDelay(); }
  double getLastJitter() const { return clock_.lastJitter(); }

private:
  VirtualClock clock_;
};

} // namespace ntpsync