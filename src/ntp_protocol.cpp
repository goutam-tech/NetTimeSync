#include "ntp_protocol.hpp"
#include <cstring>

namespace ntpsync {

uint64_t systemClockToNtpSeconds(
    const std::chrono::system_clock::time_point& tp) {
  auto duration = tp.time_since_epoch();
  auto seconds = std::chrono::duration_cast<std::chrono::seconds>(duration);
  return static_cast<uint64_t>(seconds.count()) + NTP_DELTA;
}

std::pair<double, double> calculateDelayOffset(
    uint64_t t1, uint64_t t2, uint64_t t3, uint64_t t4) {
  uint32_t t1_sec = getNtpSeconds(t1);
  uint32_t t1_frac = getNtpFraction(t1);
  uint32_t t2_sec = getNtpSeconds(t2);
  uint32_t t2_frac = getNtpFraction(t2);
  uint32_t t3_sec = getNtpSeconds(t3);
  uint32_t t3_frac = getNtpFraction(t3);
  uint32_t t4_sec = getNtpSeconds(t4);
  uint32_t t4_frac = getNtpFraction(t4);

  auto diffNtp = [](uint32_t s1, uint32_t f1, uint32_t s2, uint32_t f2)
      -> std::pair<int64_t, int64_t> {
    int64_t sec_diff = static_cast<int64_t>(s2) - static_cast<int64_t>(s1);
    int64_t frac_diff = static_cast<int64_t>(f2) - static_cast<int64_t>(f1);
    if (frac_diff < 0) {
      sec_diff--;
      frac_diff += (1LL << 32);
    }
    return {sec_diff, frac_diff};
  };

  auto [d1_sec, d1_frac] = diffNtp(t1_sec, t1_frac, t4_sec, t4_frac);
  auto [d2_sec, d2_frac] = diffNtp(t2_sec, t2_frac, t3_sec, t3_frac);

  int64_t delta_frac = (static_cast<int64_t>(d1_sec) * (1LL << 32) + d1_frac)
                       - (static_cast<int64_t>(d2_sec) * (1LL << 32) + d2_frac);

  double delta_ms = static_cast<double>(delta_frac) / static_cast<double>(1LL << 32) * 1000.0;
  if (delta_ms < 0.0) delta_ms = 0.0;

  auto [t2t1_sec, t2t1_frac] = diffNtp(t1_sec, t1_frac, t2_sec, t2_frac);

  auto [t4t3_sec, t4t3_frac] = diffNtp(t3_sec, t3_frac, t4_sec, t4_frac);
  int64_t t3t4_sec = -t4t3_sec;
  int64_t t3t4_frac = -t4t3_frac;
  if (t3t4_frac < 0) {
    t3t4_sec--;
    t3t4_frac += (1LL << 32);
  }

  int64_t theta_num = (static_cast<int64_t>(t2t1_sec) * (1LL << 32) + t2t1_frac)
                      + (t3t4_sec * (1LL << 32) + t3t4_frac);

  double theta_ms = static_cast<double>(theta_num) / (2.0 * static_cast<double>(1LL << 32)) * 1000.0;

  return {delta_ms, theta_ms};
}

} // namespace ntpsync