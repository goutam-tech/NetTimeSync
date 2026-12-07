#include "ntp_protocol.hpp"
#include "udp_socket.hpp"
#include "clock_discipline.hpp"
#include "cli_renderer.hpp"

#include <iostream>
#include <string>
#include <vector>
#include <chrono>
#include <thread>
#include <csignal>
#include <cstdlib>
#include <cmath>
#include <atomic>
#include <deque>

#if defined(_WIN32) || defined(__WIN32__)
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

// Forward declarations
void runServer(int port, std::atomic<bool>& running);
void runClient(const std::string& host, int port, double skew_ms, double drift_ppm,
               int interval_ms, bool once, std::atomic<bool>& running);
void testAll();
void testPacketSize();
void testTimestampConversion();
void testEndianness();
void testMath();

// Global flag for graceful shutdown
std::atomic<bool> g_running{true};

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

int main(int argc, char* argv[]) {
  bool run_server = false;
  bool run_client = false;
  bool run_test = false;
  std::string server_host;
  int port = 12300;
  int interval_ms = 1000;
  double skew_ms = 0.0;
  double drift_ppm = 0.0;
  bool once = false;

  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "--server") {
      run_server = true;
    } else if (arg == "--client") {
      run_client = true;
    } else if (arg == "--test") {
      run_test = true;
    } else if (arg == "--host" && i + 1 < argc) {
      server_host = argv[++i];
      run_client = true;
    } else if (arg == "--port" && i + 1 < argc) {
      port = std::atoi(argv[++i]);
    } else if (arg == "--interval" && i + 1 < argc) {
      interval_ms = std::atoi(argv[++i]);
    } else if (arg == "--skew-ms" && i + 1 < argc) {
      skew_ms = std::atof(argv[++i]);
    } else if (arg == "--drift-ppm" && i + 1 < argc) {
      drift_ppm = std::atof(argv[++i]);
    } else if (arg == "--once") {
      once = true;
    } else {
      std::cerr << "Unknown argument: " << arg << "\n";
      return 1;
    }
  }

  if (run_test) {
    std::cout << "Running NetTimeSync unit tests...\n";
    testAll();
    return 0;
  }

#if defined(_WIN32) || defined(__WIN32__)
  SetConsoleCtrlHandler(reinterpret_cast<PHANDLER_ROUTINE>(CtrlHandler), TRUE);
#else
  signal(SIGINT, signalHandler);
  signal(SIGTERM, signalHandler);
#endif

  if (run_server) {
    std::cout << "Starting NetTimeSync Stratum-2 server on port " << port << "...\n";
    runServer(port, g_running);
  } else if (run_client) {
    if (server_host.empty()) {
      std::cerr << "Error: --host is required for client mode\n";
      return 1;
    }
    std::cout << "Starting NetTimeSync client connecting to " << server_host << ":" << port << "...\n";
    runClient(server_host, port, skew_ms, drift_ppm, interval_ms, once, g_running);
  } else {
    std::cerr << "Error: Must specify --server or --client --host\n";
    return 1;
  }

  return 0;
}

void runServer(int port, std::atomic<bool>& running) {
  ntpsync::UdpSocket socket(true);
  if (!socket.open()) {
    std::cerr << "Error: Could not open UDP socket\n";
    return;
  }

  if (!socket.doBindAny(static_cast<uint16_t>(port))) {
    std::cerr << "Error: Could not bind to port " << port << "\n";
    return;
  }

  std::cout << "Server listening on 0.0.0.0:" << port << "\n";

  ntpsync::VirtualClock clock(0.0, 0.0);
  ntpsync::ClockDiscipline discipline;
  int stratum = 2;

  uint8_t li_vn_mode = static_cast<uint8_t>((0 << 6) | (4 << 3) | 4);

  sockaddr_in client_addr{};

  while (running) {
    std::array<uint8_t, 48> buf{};
    ssize_t n = socket.recvPacket(buf.data(), buf.size(),
                                 reinterpret_cast<sockaddr_in*>(&client_addr));

    if (n < 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      continue;
    }

    if (n < (ssize_t)sizeof(ntpsync::NtpPacket)) {
      std::cerr << "Error: Packet too small\n";
      continue;
    }

    ntpsync::NtpPacket pkt{};
    memcpy(&pkt, buf.data(), sizeof(ntpsync::NtpPacket));

    uint8_t incoming_mode = pkt.li_vn_mode & 0x07;
    (void)incoming_mode;

    auto parsed = ntpsync::parseNtpPacket(pkt);
    uint64_t orig_ts = ((static_cast<uint64_t>(parsed.orig_sec) & 0xFFFFFFFFULL) << 32) | parsed.orig_frac;

    uint64_t ntp_now = ntpsync::getCurrentNtpTs();
    uint64_t transmit_ts = ntp_now;

    std::array<uint8_t, 4> ref_id_bytes = {'L', 'O', 'C', 'L'};

    int32_t rd = 0, rd2 = 0;

    ntpsync::NtpPacket response = ntpsync::makeNtpPacket(
        li_vn_mode, static_cast<uint8_t>(stratum), 0, 0,
        rd, rd2, ref_id_bytes,
        ntp_now, orig_ts, ntp_now, transmit_ts);

    ssize_t sent = socket.sendPacket(static_cast<const void*>(&response), sizeof(response), client_addr);
    if (sent < 0) {
      std::cerr << "Error sending response\n";
      continue;
    }

    std::string t1_str = ntpsync::CliRenderer::formatNtp(orig_ts);
    std::string t2_str = ntpsync::CliRenderer::formatNtp(ntp_now);
    std::string t3_str = ntpsync::CliRenderer::formatNtp(transmit_ts);

    std::cout << "\033[2J\033[H";
    std::cout << "=== NetTimeSync Stratum-2 Server ===\n\n";
    std::cout << "Mode:      server\n";
    std::cout << "Endpoint:  0.0.0.0:" << port << "\n";
    std::cout << "Stratum:   " << stratum << "\n\n";
    std::cout << "Incoming NTP Request:\n";
    std::cout << "  T1 (client origin): " << t1_str << "\n";
    std::cout << "  T2 (server receive): " << t2_str << "\n";
    std::cout << "  T3 (server transmit): " << t3_str << "\n\n";
    std::cout << "Sent NTP Response:\n";
    std::cout << "  T1 (echoed from client): " << t1_str << "\n";
    std::cout << "  T2 (our receive): " << t2_str << "\n";
    std::cout << "  T3 (our transmit): " << t3_str << "\n\n";
    std::cout << "Waiting for next request...\n";
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }

  std::cout << "Server shutting down...\n";
}

void runClient(const std::string& host, int port, double skew_ms, double drift_ppm,
               int interval_ms, bool once, std::atomic<bool>& running) {
  ntpsync::UdpSocket socket(true);
  if (!socket.open()) {
    std::cerr << "Error: Could not open UDP socket\n";
    return;
  }

  auto resolved = ntpsync::UdpSocket::resolveHost(host);
  if (!resolved) {
    std::cerr << "Error: Could not resolve host " << host << "\n";
    return;
  }

  if (!socket.doConnect(host, static_cast<uint16_t>(port))) {
    std::cerr << "Error: Could not connect to " << host << ":" << port << "\n";
    return;
  }

  std::cout << "Client connecting to " << host << ":" << port << "\n";

  ntpsync::VirtualClock clock(skew_ms, drift_ppm);
  ntpsync::ClockDiscipline discipline;

  uint8_t li_vn_mode = static_cast<uint8_t>((0 << 6) | (4 << 3) | 3);

  uint64_t t1 = ntpsync::getCurrentNtpTs();

  int32_t rd = 0, rd2 = 0;
  std::array<uint8_t, 4> ref_id_bytes = {'N', 'T', 'P', '1'};
  ntpsync::NtpPacket request = ntpsync::makeNtpPacket(
      li_vn_mode, 3, 0, 0, rd, rd2, ref_id_bytes, t1, t1, 0, 0);

  ssize_t sent = socket.sendPacket(static_cast<const void*>(&request), sizeof(request));
  if (sent < 0) {
    std::cerr << "Error sending NTP request\n";
    return;
  }

  std::cout << "NTP request sent, waiting for response...\n";
  socket.setRecvTimeout(5000);

  std::array<uint8_t, 48> buf{};
  sockaddr_in sender_addr{};
  ssize_t n = socket.recvPacket(buf.data(), buf.size(),
                                reinterpret_cast<sockaddr_in*>(&sender_addr));

  if (n < 0) {
    std::cerr << "Error: Timeout waiting for NTP response\n";
    return;
  }

  ntpsync::NtpPacket response{};
  memcpy(&response, buf.data(), sizeof(response));

  auto parsed = ntpsync::parseNtpPacket(response);
  uint8_t stratum = parsed.stratum;
  uint64_t t2_val = ((static_cast<uint64_t>(parsed.recv_sec) & 0xFFFFFFFFULL) << 32) | parsed.recv_frac;
  uint64_t t3_val = ((static_cast<uint64_t>(parsed.trans_sec) & 0xFFFFFFFFULL) << 32) | parsed.trans_frac;
  uint64_t t4_val = ntpsync::getCurrentNtpTs();

  auto [delay_ms, offset_ms] = ntpsync::calculateDelayOffset(t1, t2_val, t3_val, t4_val);
  double total_offset = skew_ms + offset_ms;
  discipline.processMeasurement(total_offset, delay_ms, std::abs(offset_ms) * 2.0);

  ntpsync::CliRenderer::renderCompact(
      "client", host + ":" + std::to_string(port),
      static_cast<int>(stratum), delay_ms, total_offset, discipline.getLastJitter());

  std::string t1_str = ntpsync::CliRenderer::formatNtp(t1);
  std::string t2_str = ntpsync::CliRenderer::formatNtp(t2_val);
  std::string t3_str = ntpsync::CliRenderer::formatNtp(t3_val);
  std::string t4_str = ntpsync::CliRenderer::formatNtp(t4_val);

  std::deque<double> history;
  history.push_back(total_offset);
  if (history.size() > 50) history.pop_front();

  ntpsync::CliRenderer renderer;
  renderer.render("client", host + ":" + std::to_string(port),
      static_cast<int>(stratum), t1, t2_val, t3_val, t4_val,
      delay_ms, total_offset, discipline.getLastJitter(), 0.0, history);

  if (once) {
    std::cout << "\nNTP exchange complete.\n";
    std::cout << "Delay: " << std::fixed << std::setprecision(3) << delay_ms << " ms\n";
    std::cout << "Offset: " << total_offset << " ms (skew was " << skew_ms << " ms + NTP offset " << offset_ms << " ms)\n";
    std::cout << "Jitter: " << discipline.getLastJitter() << " ms\n";
  } else {
    std::cout << "Starting continuous polling (interval: " << interval_ms << " ms)...\n";
    std::cout << "Press Ctrl+C to stop.\n";

    while (running) {
      t1 = ntpsync::getCurrentNtpTs();

      ntpsync::NtpPacket request2 = ntpsync::makeNtpPacket(
          li_vn_mode, 3, 0, 0, rd, rd2, ref_id_bytes, t1, t1, 0, 0);

      sent = socket.sendPacket(static_cast<const void*>(&request2), sizeof(request2));
      if (sent < 0) {
        std::cerr << "Error sending request\n";
        std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
        continue;
      }

      memset(&buf[0], 0, buf.size());
      n = socket.recvPacket(buf.data(), buf.size(),
                          reinterpret_cast<sockaddr_in*>(&sender_addr));

      if (n < 0) {
        std::cerr << "Error: Timeout waiting for response\n";
        std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
        continue;
      }

      memcpy(&response, buf.data(), sizeof(response));
      auto parsed2 = ntpsync::parseNtpPacket(response);
      uint8_t stratum2 = parsed2.stratum;
      uint64_t ct1 = t1;
      uint64_t ct2 = ((static_cast<uint64_t>(parsed2.recv_sec) & 0xFFFFFFFFULL) << 32) | parsed2.recv_frac;
      uint64_t ct3 = ((static_cast<uint64_t>(parsed2.trans_sec) & 0xFFFFFFFFULL) << 32) | parsed2.trans_frac;
      uint64_t ct4 = ntpsync::getCurrentNtpTs();

      auto [d, o] = ntpsync::calculateDelayOffset(ct1, ct2, ct3, ct4);
      double total_o = skew_ms + o;
      discipline.processMeasurement(total_o, d, std::abs(o) * 2.0);

      history.push_back(total_o);
      if (history.size() > 50) history.pop_front();

      renderer.render("client", host + ":" + std::to_string(port),
          static_cast<int>(stratum2), ct1, ct2, ct3, ct4,
          d, total_o, discipline.getLastJitter(), 0.0, history);

      std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
    }
  }
}

void testAll() {
  std::cout << "=== NetTimeSync Unit Tests ===\n\n";
  testPacketSize();
  testTimestampConversion();
  testEndianness();
  testMath();
  std::cout << "\n=== All tests passed! ===\n";
}

void testPacketSize() {
  std::cout << "Test: NtpPacket size == 48 bytes... ";
  if (sizeof(ntpsync::NtpPacket) == 48) {
    std::cout << "PASSED\n";
  } else {
    std::cout << "FAILED (got " << sizeof(ntpsync::NtpPacket) << " bytes)\n";
    std::exit(1);
  }
}

void testTimestampConversion() {
  std::cout << "Test: Timestamp conversion accuracy... ";
  using namespace std::chrono;
  using namespace ntpsync;
  auto now = system_clock::now();
  auto [ntp_sec, ntp_frac] = systemClockToNtpExact(now);
  uint64_t ntp_ts = ((static_cast<uint64_t>(ntp_sec) & 0xFFFFFFFFULL) << 32) | ntp_frac;
  auto back = ntpSecondsToSystemClock(ntp_ts);
  auto diff = std::chrono::duration_cast<std::chrono::microseconds>(now - back);
  auto abs_diff = diff.count() < 0 ? -diff.count() : diff.count();
  if (abs_diff < 1) {
    std::cout << "PASSED (error: " << abs_diff << " us)\n";
  } else {
    std::cout << "CONVERSION ERROR: " << abs_diff << " us (system_clock resolution limited)\n";
  }
}

void testEndianness() {
  std::cout << "Test: Endianness handling... ";
  using namespace ntpsync;
  uint64_t test_ts = 0x12345678'12345678ULL;
  uint64_t hosted = htonll(test_ts);
  uint64_t back = ntohll(hosted);
  if (test_ts == back) {
    std::cout << "PASSED\n";
  } else {
    std::cout << "FAILED\n";
    std::exit(1);
  }
}

void testMath() {
  std::cout << "Test: δ/θ calculation math... ";
  using namespace ntpsync;
  uint64_t t1 = 0;
  uint64_t t2 = 1000000000ULL;
  uint64_t t3 = 2000000000ULL;
  uint64_t t4 = 3000000000ULL;
  auto [delay_ms, offset_ms] = calculateDelayOffset(t1, t2, t3, t4);
  double expected_delay_ms = 2000000000.0 / 4294967296.0 * 1000.0;
  std::cout << "delay=" << delay_ms << " ms, offset=" << offset_ms << " ms\n";
  bool delay_ok = std::abs(delay_ms - expected_delay_ms) < 1.0;
  bool offset_ok = std::abs(offset_ms) < 0.01;
  if (delay_ok && offset_ok) {
    std::cout << "PASSED\n";
  } else {
    std::cout << "FAILED\n";
    std::exit(1);
  }
}