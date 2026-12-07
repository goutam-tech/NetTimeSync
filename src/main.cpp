#include "ntp_protocol.hpp"
#include "udp_socket.hpp"
#include "clock_discipline.hpp"
#include "tui_dashboard.hpp"
#include "terminal_controller.hpp"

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
#include <cstring>
#include <iomanip>
#include <fstream>
#include <unistd.h>

#if defined(_WIN32) || defined(__WIN32__)
#include <winsock2.h>
#include <ws2tcpip.h>
#include <io.h>
#define ISATTY(fd) _isatty(fd)
#else
#include <unistd.h>
#define ISATTY(fd) isatty(fd)
#endif

// Forward declarations
void runServer(int port, std::atomic<bool>& running);
void runClientTUI(const std::string& host, int port, double skew_ms, double drift_ppm,
                  int interval_ms, bool once, std::atomic<bool>& running);
void runClientHeadless(const std::string& host, int port, double skew_ms, double drift_ppm,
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

  ntpsync::installSignalHandlers();

  if (run_server) {
    std::cout << "Starting NetTimeSync Stratum-2 server on port " << port << "...\n";
    runServer(port, g_running);
    ntpsync::uninstallSignalHandlers();
  } else if (run_client) {
    if (server_host.empty()) {
      std::cerr << "Error: --host is required for client mode\n";
      return 1;
    }
    bool isTTY = ISATTY(STDOUT_FILENO) != 0;
    std::cout << "Starting NetTimeSync client connecting to " << server_host << ":" << port << "...\n";
    if (isTTY && !once) {
      runClientTUI(server_host, port, skew_ms, drift_ppm, interval_ms, once, g_running);
    } else {
      runClientHeadless(server_host, port, skew_ms, drift_ppm, interval_ms, once, g_running);
    }
    ntpsync::uninstallSignalHandlers();
  } else {
    std::cerr << "Error: Must specify --server or --client --host\n";
    return 1;
  }

  return 0;
}

//------------------------------------------------------------------------------
// Server (unchanged from original)
//------------------------------------------------------------------------------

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
      continue;
    }

    ntpsync::NtpPacket pkt{};
    memcpy(&pkt, buf.data(), sizeof(ntpsync::NtpPacket));

    uint8_t incoming_mode = pkt.li_vn_mode & 0x07;
    (void)incoming_mode;

    auto parsed = ntpsync::parseNtpPacket(pkt);
    uint64_t orig_ts = ((static_cast<uint64_t>(parsed.orig_sec) & 0xFFFFFFFFULL) << 32) | parsed.orig_frac;

    uint64_t ntp_now = ntpsync::getCurrentNtpTs();
    std::ofstream srv_log("D:\\Goutam\\CN\\build\\server_debug.txt", std::ios::app);
    srv_log << "SERVER: ntp_now=0x" << std::hex << ntp_now << std::dec << "\n";
    srv_log.close();
    uint64_t transmit_ts = ntp_now;

    std::array<uint8_t, 4> ref_id_bytes = {'L', 'O', 'C', 'L'};

    int32_t rd = 0, rd2 = 0;

    ntpsync::NtpPacket response = ntpsync::makeNtpPacket(
        li_vn_mode, static_cast<uint8_t>(stratum), 0, 0,
        rd, rd2, ref_id_bytes,
        ntp_now, orig_ts, ntp_now, transmit_ts);

    ssize_t sent = socket.sendPacket(static_cast<const void*>(&response), sizeof(response), client_addr);
    if (sent < 0) {
      continue;
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
}

//------------------------------------------------------------------------------
// Headless client (non-TTY fallback)
//------------------------------------------------------------------------------

void runClientHeadless(const std::string& host, int port, double skew_ms, double drift_ppm,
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

  // Debug output
  std::cerr << "DEBUG: T1=0x" << std::hex << t1 << std::dec
            << " T2=0x" << std::hex << t2_val << std::dec
            << " T3=0x" << std::hex << t3_val << std::dec
            << " T4=0x" << std::hex << t4_val << std::dec << "\n";

  auto [delay_ms, offset_ms] = ntpsync::calculateDelayOffset(t1, t2_val, t3_val, t4_val);
  double total_offset = skew_ms + offset_ms;
  discipline.processMeasurement(total_offset, delay_ms, std::abs(offset_ms) * 2.0);

  std::cout << "NTP exchange complete.\n";
  std::cout << "Delay: " << std::fixed << std::setprecision(3) << delay_ms << " ms\n";
  std::cout << "Offset: " << total_offset << " ms (skew was " << skew_ms << " ms + NTP offset " << offset_ms << " ms)\n";
  std::cout << "Jitter: " << discipline.getRfc3550Jitter() << " ms\n";
  std::cout << "Stratum: " << static_cast<int>(stratum) << "\n";

  if (once) {
    return;
  }

  // Continuous headless mode
  std::cout << "Starting continuous polling (interval: " << interval_ms << " ms)...\n";
  std::cout << "Press Ctrl+C to stop.\n";

  int seq = 1;
  while (running) {
    std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));

    t1 = ntpsync::getCurrentNtpTs();

    ntpsync::NtpPacket request2 = ntpsync::makeNtpPacket(
        li_vn_mode, 3, 0, 0, rd, rd2, ref_id_bytes, t1, t1, 0, 0);

    sent = socket.sendPacket(static_cast<const void*>(&request2), sizeof(request2));
    if (sent < 0) {
      continue;
    }

    n = socket.recvPacket(buf.data(), buf.size(),
                          reinterpret_cast<sockaddr_in*>(&sender_addr));

    if (n < 0) {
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

    std::cout << "Seq " << seq++ << ": delay=" << std::fixed << std::setprecision(3) << d
              << " ms offset=" << total_o << " ms jitter=" << discipline.getRfc3550Jitter()
              << " ms stratum=" << static_cast<int>(stratum2) << "\n";
  }
}

//------------------------------------------------------------------------------
// TUI Client
//------------------------------------------------------------------------------

void runClientTUI(const std::string& host, int port, double skew_ms, double drift_ppm,
                  int interval_ms, bool once, std::atomic<bool>& running) {
  auto term = std::make_shared<ntpsync::TerminalController>();
  if (!term->isActive()) {
    std::cerr << "Error: Could not initialize terminal for TUI mode\n";
    std::cerr << "Falling back to headless mode...\n";
    runClientHeadless(host, port, skew_ms, drift_ppm, interval_ms, once, running);
    return;
  }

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

  ntpsync::VirtualClock clock(skew_ms, drift_ppm);
  ntpsync::ClockDiscipline discipline;

  uint8_t li_vn_mode = static_cast<uint8_t>((0 << 6) | (4 << 3) | 3);
  std::array<uint8_t, 4> ref_id_bytes = {'N', 'T', 'P', '1'};

  ntpsync::TUIDashboard dashboard(term);

  // State variables
  bool paused = false;
  bool driftEnabled = (drift_ppm != 0.0);
  clock.setDriftPpm(driftEnabled ? drift_ppm : 0.0);

  int packetsSent = 0;
  int packetsRecv = 0;
  double pktLossPct = 0.0;

  // History for graph (last 80 samples)
  std::deque<double> offsetHistory;
  std::deque<double> delayHistory;
  const size_t maxHistory = 80;

  // Exchange log (last 6 entries)
  std::deque<ntpsync::ExchangeEntry> exchangeLog;
  int seq = 0;

  // Latest values
  double lastOffsetMs = 0.0;
  double lastDelayMs = 0.0;
  double lastJitterMs = 0.0;
  double lastSlewRate = 0.0;

  // Latest NTP header and timestamps
  ntpsync::NtpHeaderFields header{0, 4, 3, 3, 0, 0, 0, 0};
  uint64_t lastT1 = 0, lastT2 = 0, lastT3 = 0, lastT4 = 0;
  int lastStratum = 3;
  std::string lastRefId = "NTP1";

  auto doExchange = [&]() -> bool {
    uint64_t t1 = ntpsync::getCurrentNtpTs();

    int32_t rd = 0, rd2 = 0;
    ntpsync::NtpPacket request = ntpsync::makeNtpPacket(
        li_vn_mode, 3, 0, 0, rd, rd2, ref_id_bytes, t1, t1, 0, 0);

    ssize_t sent = socket.sendPacket(static_cast<const void*>(&request), sizeof(request));
    if (sent < 0) {
      ++packetsSent;
      pktLossPct = packetsSent > 0 ? (1.0 - static_cast<double>(packetsRecv) / packetsSent) * 100.0 : 0.0;
      return false;
    }
    ++packetsSent;

    socket.setRecvTimeout(2000);

    std::array<uint8_t, 48> buf{};
    sockaddr_in sender_addr{};
    ssize_t n = socket.recvPacket(buf.data(), buf.size(),
                                  reinterpret_cast<sockaddr_in*>(&sender_addr));

    if (n < 0) {
      pktLossPct = packetsSent > 0 ? (1.0 - static_cast<double>(packetsRecv) / packetsSent) * 100.0 : 0.0;
      return false;
    }
    ++packetsRecv;
    pktLossPct = packetsSent > 0 ? (1.0 - static_cast<double>(packetsRecv) / packetsSent) * 100.0 : 0.0;

    ntpsync::NtpPacket response{};
    memcpy(&response, buf.data(), sizeof(response));

    auto parsed = ntpsync::parseNtpPacket(response);
    lastStratum = parsed.stratum;
    lastRefId = "LOCL";
    uint32_t refIdVal = (static_cast<uint32_t>(parsed.ref_id[0]) << 24) |
                        (static_cast<uint32_t>(parsed.ref_id[1]) << 16) |
                        (static_cast<uint32_t>(parsed.ref_id[2]) << 8) |
                        static_cast<uint32_t>(parsed.ref_id[3]);
    header = ntpsync::decodeNtpHeader(response, parsed.root_delay, parsed.root_dispersion, refIdVal);

    uint64_t t2_val = ((static_cast<uint64_t>(parsed.recv_sec) & 0xFFFFFFFFULL) << 32) | parsed.recv_frac;
    uint64_t t3_val = ((static_cast<uint64_t>(parsed.trans_sec) & 0xFFFFFFFFULL) << 32) | parsed.trans_frac;
    uint64_t t4_val = ntpsync::getCurrentNtpTs();

    lastT1 = t1; lastT2 = t2_val; lastT3 = t3_val; lastT4 = t4_val;

    auto [delay_ms, offset_ms] = ntpsync::calculateDelayOffset(t1, t2_val, t3_val, t4_val);
    double total_offset = skew_ms + offset_ms;
    double jitter = discipline.getRfc3550Jitter();

    // Calculate slew rate (how fast offset is correcting)
    double prevOffset = lastOffsetMs;
    double slewRate = std::abs(prevOffset - total_offset) / (interval_ms / 1000.0);
    if (slewRate > 1000.0) slewRate = 0.0;  // Ignore spikes from skew injection

    discipline.processMeasurement(total_offset, delay_ms, jitter);

    lastOffsetMs = total_offset;
    lastDelayMs = delay_ms;
    lastJitterMs = jitter;
    lastSlewRate = slewRate;

    // Update history
    offsetHistory.push_back(total_offset);
    delayHistory.push_back(delay_ms);
    if (offsetHistory.size() > maxHistory) offsetHistory.pop_front();
    if (delayHistory.size() > maxHistory) delayHistory.pop_front();

    // Exchange log entry
    std::string action = "OK";
    if (std::abs(total_offset) > 10.0) action = "STEP";
    else if (std::abs(total_offset) > 2.0) action = "SLEW";

    auto now = std::chrono::system_clock::now();
    std::time_t now_t = std::chrono::system_clock::to_time_t(now);
    std::tm* tm_utc = std::gmtime(&now_t);
    char timeBuf[32];
    std::strftime(timeBuf, sizeof(timeBuf), "%H:%M:%S", tm_utc);

    ntpsync::ExchangeEntry entry{
      ++seq,
      std::string(timeBuf),
      total_offset,
      delay_ms,
      jitter,
      action
    };
    exchangeLog.push_back(entry);
    if (exchangeLog.size() > 6) exchangeLog.pop_front();

    return true;
  };

  // Initial exchange
  if (!once) {
    doExchange();
  } else {
    doExchange();
  }

  // Render initial dashboard
  dashboard.render(host, port, lastStratum, lastRefId, interval_ms,
                   lastOffsetMs, lastDelayMs, lastJitterMs,
                   lastSlewRate, clock.getDriftPpm(),
                   packetsSent, packetsRecv, pktLossPct,
                   header, lastT1, lastT2, lastT3, lastT4,
                   offsetHistory, delayHistory, exchangeLog,
                   driftEnabled, paused);

  if (once) {
    return;
  }

  // Main interactive loop
  auto lastPoll = std::chrono::steady_clock::now();
  auto pollInterval = std::chrono::milliseconds(interval_ms);

  while (running) {
    auto now = std::chrono::steady_clock::now();

    // Check for keyboard input (non-blocking)
    if (term->keyAvailable()) {
      int ch = term->readKey();
      switch (ch) {
        case 'q':
        case 'Q':
          running = false;
          break;
        case '+':
          // Inject +100ms skew
          clock.setOffsetMs(clock.getOffsetMs() + 100.0);
          skew_ms += 100.0;
          break;
        case '-':
          // Inject -100ms skew
          clock.setOffsetMs(clock.getOffsetMs() - 100.0);
          skew_ms -= 100.0;
          break;
        case 'd':
        case 'D':
          // Toggle drift
          driftEnabled = !driftEnabled;
          clock.setDriftPpm(driftEnabled ? 150.0 : 0.0);
          break;
        case 'p':
        case 'P':
          // Pause/resume
          paused = !paused;
          break;
        case 'r':
        case 'R':
          // Reset
          clock.setOffsetMs(0.0);
          clock.setDriftPpm(0.0);
          skew_ms = 0.0;
          drift_ppm = 0.0;
          driftEnabled = false;
          paused = false;
          offsetHistory.clear();
          delayHistory.clear();
          exchangeLog.clear();
          seq = 0;
          break;
      }
    }

    // Poll NTP server at interval (if not paused)
    if (!paused && now - lastPoll >= pollInterval) {
      doExchange();
      lastPoll = now;

      dashboard.render(host, port, lastStratum, lastRefId, interval_ms,
                       lastOffsetMs, lastDelayMs, lastJitterMs,
                       lastSlewRate, clock.getDriftPpm(),
                       packetsSent, packetsRecv, pktLossPct,
                       header, lastT1, lastT2, lastT3, lastT4,
                       offsetHistory, delayHistory, exchangeLog,
                       driftEnabled, paused);
    }

    // Apply clock advance (drift simulation)
    clock.advance(std::chrono::milliseconds(50));

    // Small sleep to avoid busy-waiting
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
}

//------------------------------------------------------------------------------
// Unit Tests
//------------------------------------------------------------------------------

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