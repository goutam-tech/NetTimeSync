#pragma once

#include <cstdint>
#include <chrono>
#include <array>
#include <tuple>
#include <cmath>
#include <cstddef>
#include <string>
#include <optional>

#if defined(_WIN32) || defined(__WIN32__)
#include <winsock2.h>
#include <ws2tcpip.h>
// htonll/ntohll are provided by Winsock2
#else
#include <arpa/inet.h>
// Provide htonll/ntohll if not available from arpa/inet.h
#ifndef htonll
inline uint64_t htonll(uint64_t val) {
  return ((static_cast<uint64_t>(htonl(static_cast<uint32_t>(val & 0xFFFFFFFFU))) << 32) |
          htonl(static_cast<uint32_t>((val >> 32) & 0xFFFFFFFFU)));
}
#endif
#ifndef ntohll
inline uint64_t ntohll(uint64_t val) {
  return ((static_cast<uint64_t>(ntohl(static_cast<uint32_t>(val & 0xFFFFFFFFU))) << 32) |
          ntohl(static_cast<uint32_t>((val >> 32) & 0xFFFFFFFFU)));
}
#endif
#endif

namespace ntpsync {

/// NTP timestamp epoch offset: 1970 - 1900 = 70 years in seconds
static constexpr uint64_t NTP_DELTA = 2208988800ULL;

// Forward declarations
struct NtpPacket;
struct NtpFields;
uint64_t systemClockToNtpSeconds(const std::chrono::system_clock::time_point& tp);
std::chrono::system_clock::time_point ntpSecondsToSystemClock(uint64_t ntp_seconds);
uint32_t ntpFraction(uint64_t ntp_ts);
uint32_t ntpSeconds(uint64_t ntp_ts);
std::pair<uint64_t, uint64_t> systemClockToNtpExact(const std::chrono::system_clock::time_point& tp);
uint64_t getCurrentNtpTs();
std::pair<double, double> calculateDelayOffset(uint64_t t1, uint64_t t2, uint64_t t3, uint64_t t4);

//=============================================================================
// Timestamp conversion helpers
//=============================================================================

inline uint64_t packNtpTimestamp(uint32_t sec, uint32_t frac) {
  return ((static_cast<uint64_t>(sec) & 0xFFFFFFFFULL) << 32) | frac;
}

inline uint32_t getNtpSeconds(uint64_t ntp_ts) {
  return static_cast<uint32_t>(ntp_ts >> 32);
}

inline uint32_t getNtpFraction(uint64_t ntp_ts) {
  return static_cast<uint32_t>(ntp_ts & 0xFFFFFFFFU);
}

/// Convert a 64-bit value to big-endian (network) byte order
inline uint64_t toBe64(uint64_t val) {
  return val;
}

/// Convert a 64-bit value from big-endian (network) byte order to host order
inline uint64_t fromBe64(uint64_t val) {
  return val;
}

inline uint32_t microsecondsToNtpFraction(uint64_t us) {
  return static_cast<uint32_t>((us * 4295ULL + 500000ULL) / 1000000ULL);
}

inline uint64_t ntpFractionToMicroseconds(uint32_t frac) {
  return static_cast<uint64_t>((static_cast<int64_t>(frac) * 1000000LL + 0x80000000LL) / 0x100000000LL);
}

inline std::pair<uint64_t, uint64_t> systemClockToNtpExact(
    const std::chrono::system_clock::time_point& tp) {
  auto duration = tp.time_since_epoch();
  auto seconds = std::chrono::duration_cast<std::chrono::seconds>(duration);
  auto micros = std::chrono::duration_cast<std::chrono::microseconds>(duration - seconds);
  uint64_t ntp_sec = static_cast<uint64_t>(seconds.count()) + NTP_DELTA;
  uint32_t ntp_frac = microsecondsToNtpFraction(micros.count());
  return {ntp_sec, static_cast<uint64_t>(ntp_frac)};
}

inline std::chrono::system_clock::time_point ntpSecondsToSystemClock(uint64_t ntp_seconds) {
  return std::chrono::system_clock::time_point(
      std::chrono::seconds(static_cast<int64_t>(ntp_seconds - NTP_DELTA)));
}

inline uint64_t getCurrentNtpTs() {
  auto [ntp_sec, ntp_frac] = systemClockToNtpExact(std::chrono::system_clock::now());
  return ((static_cast<uint64_t>(ntp_sec) & 0xFFFFFFFFULL) << 32) | ntp_frac;
}

//=============================================================================
// Packet parsing and creation
//=============================================================================

#pragma pack(push, 1)
struct NtpPacket {
  uint8_t li_vn_mode;
  uint8_t stratum;
  uint8_t poll;
  uint8_t precision;
  int32_t root_delay;
  int32_t root_dispersion;
  uint8_t ref_id[4];
  int64_t ref_ts;
  int64_t orig_ts;
  int64_t recv_ts;
  int64_t trans_ts;
};
#pragma pack(pop)

static_assert(sizeof(NtpPacket) == 48, "NtpPacket must be exactly 48 bytes");

/// Parsed NTP packet fields
struct NtpFields {
  uint8_t li_vn_mode;
  uint8_t stratum;
  uint8_t poll;
  uint8_t precision;
  int32_t root_delay;
  int32_t root_dispersion;
  std::array<uint8_t, 4> ref_id;
  uint32_t ref_sec;
  uint32_t ref_frac;
  uint32_t orig_sec;
  uint32_t orig_frac;
  uint32_t recv_sec;
  uint32_t recv_frac;
  uint32_t trans_sec;
  uint32_t trans_frac;
};

/// Parse a 48-byte NTP packet and extract the timestamps
inline NtpFields parseNtpPacket(const NtpPacket& pkt) {
  const uint8_t* raw = reinterpret_cast<const uint8_t*>(&pkt);

  NtpFields f{};
  f.li_vn_mode = raw[0];
  f.stratum = raw[1];
  f.poll = raw[2];
  f.precision = raw[3];

  f.root_delay = *reinterpret_cast<const int32_t*>(raw + 4);
  f.root_dispersion = *reinterpret_cast<const int32_t*>(raw + 8);

  f.ref_id[0] = pkt.ref_id[0];
  f.ref_id[1] = pkt.ref_id[1];
  f.ref_id[2] = pkt.ref_id[2];
  f.ref_id[3] = pkt.ref_id[3];

  uint64_t ref_ts_raw = *reinterpret_cast<const uint64_t*>(raw + 16);
  uint64_t orig_ts_raw = *reinterpret_cast<const uint64_t*>(raw + 24);
  uint64_t recv_ts_raw = *reinterpret_cast<const uint64_t*>(raw + 32);
  uint64_t trans_ts_raw = *reinterpret_cast<const uint64_t*>(raw + 40);

  auto fromBe64 = [](uint64_t val) -> uint64_t {
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    return ((val & 0x00000000000000FFULL) << 56) |
           ((val & 0x000000000000FF00ULL) << 40) |
           ((val & 0x0000000000FF0000ULL) << 24) |
           ((val & 0x00000000FF000000ULL) >> 24) |
           ((val & 0x000000FF00000000ULL) >> 40) |
           ((val & 0x0000FF0000000000ULL) >> 56) |
           ((val & 0x00FF000000000000ULL) >> 40) |
           ((val & 0xFF00000000000000ULL) >> 56);
#else
    return val;
#endif
  };

  uint64_t ref_ts = fromBe64(ref_ts_raw);
  uint64_t orig_ts = fromBe64(orig_ts_raw);
  uint64_t recv_ts = fromBe64(recv_ts_raw);
  uint64_t trans_ts = fromBe64(trans_ts_raw);

  f.ref_sec = getNtpSeconds(ref_ts);
  f.ref_frac = getNtpFraction(ref_ts);
  f.orig_sec = getNtpSeconds(orig_ts);
  f.orig_frac = getNtpFraction(orig_ts);
  f.recv_sec = getNtpSeconds(recv_ts);
  f.recv_frac = getNtpFraction(recv_ts);
  f.trans_sec = getNtpSeconds(trans_ts);
  f.trans_frac = getNtpFraction(trans_ts);

  return f;
}

/// Create an NTP packet with the given timestamps
inline NtpPacket makeNtpPacket(
    uint8_t li_vn_mode, uint8_t stratum, uint8_t poll, uint8_t precision,
    int32_t& root_delay_out, int32_t& root_dispersion_out,
    const std::array<uint8_t, 4>& ref_id_bytes,
    uint64_t ref_ts, uint64_t orig_ts, uint64_t recv_ts, uint64_t trans_ts) {
  NtpPacket pkt{};

  pkt.li_vn_mode = li_vn_mode;
  pkt.stratum = stratum;
  pkt.poll = poll;
  pkt.precision = precision;

  root_delay_out = 0;
  root_dispersion_out = 0;

  pkt.ref_id[0] = ref_id_bytes[0];
  pkt.ref_id[1] = ref_id_bytes[1];
  pkt.ref_id[2] = ref_id_bytes[2];
  pkt.ref_id[3] = ref_id_bytes[3];

  pkt.ref_ts = static_cast<int64_t>(toBe64(
      ((static_cast<uint64_t>(getNtpSeconds(ref_ts)) & 0xFFFFFFFFULL) << 32) | getNtpFraction(ref_ts)));
  pkt.orig_ts = static_cast<int64_t>(toBe64(
      ((static_cast<uint64_t>(getNtpSeconds(orig_ts)) & 0xFFFFFFFFULL) << 32) | getNtpFraction(orig_ts)));
  pkt.recv_ts = static_cast<int64_t>(toBe64(
      ((static_cast<uint64_t>(getNtpSeconds(recv_ts)) & 0xFFFFFFFFULL) << 32) | getNtpFraction(recv_ts)));
  pkt.trans_ts = static_cast<int64_t>(toBe64(
      ((static_cast<uint64_t>(getNtpSeconds(trans_ts)) & 0xFFFFFFFFULL) << 32) | getNtpFraction(trans_ts)));

  return pkt;
}

} // namespace ntpsync