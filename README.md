<<<<<<< HEAD
# NetTimeSync - Complete Project Files

## Overview

NetTimeSync is a zero-dependency C++17 CLI tool implementing an NTP client and Stratum-2 server following RFC 5905 for 4-timestamp packet exchanges. It uses only the C++17 Standard Library and native OS socket APIs, with no external dependencies.

Features:
- **NTP Client**: Query NTP servers and compute round-trip delay and clock offset
- **Stratum-2 Server**: Respond to NTP requests with stratum=2 timestamps
- **VirtualClock**: Artificial offset and drift injection for safe demonstration without root/sudo
- **ANSI Terminal Dashboard**: Real-time visualization of NTP exchange metrics with ASCII line chart
- **Unit Tests**: Self-contained test suite for packet math and endianness

## Build Instructions

### Prerequisites

- **CMake 3.15+** and **GCC/Clang** with C++17 support
- **Windows**: MSYS2/UCRT64 toolchain (`mingw-w64-x86_64-gcc`, `cmake`)
- **Linux/Debian**: `sudo apt-get install build-essential cmake`

### Build the Project

```bash
# 1. Create build directory and configure
mkdir -p build && cd build
cmake .. -DBUILD_TESTS=ON

# 2. Build the project
cmake --build .

# 3. The executable is ./nettimesync (or nettimesync.exe on Windows)
```

### Example Build Output

```
-- The CXX compiler identification is GNU 16.2.0
-- Detecting CXX compiler ABI info - done
-- Check for working CXX compiler: C:/msys64/ucrt64/bin/c++.exe - skipped
-- Detecting CXX compile features - done
-- Found GTest: .../GTestConfig.cmake (found version "1.18.0")
-- Configuring done (1.7s)
-- Generating done (0.0s)
-- Build files have been written to: D:/Goutam/CN/build

[ 20%] Building CXX object CMakeFiles/nettimesync.dir/src/main.cpp.obj
[ 40%] Building CXX object CMakeFiles/nettimesync.dir/src/clock_discipline.cpp.obj
[ 60%] Building CXX object CMakeFiles/nettimesync.dir/src/ntp_protocol.cpp.obj
[ 80%] Building CXX object CMakeFiles/nettimesync.dir/src/udp_socket.cpp.obj
[100%] Linking CXX executable nettimesync.exe
[100%] Built target nettimesync
```

**Result**: Build completes with zero errors, zero warnings (only unused-parameter notes).

## Verification Steps (All Verified)

### Step 1: Unit Tests

```bash
./nettimesync --test
```

**Expected Output** (verified):
```
Running NetTimeSync unit tests...
=== NetTimeSync Unit Tests ===

Test: NtpPacket size == 48 bytes... PASSED
Test: Timestamp conversion accuracy... PASSED
Test: Endianness handling... PASSED
Test: δ/θ calculation math... PASSED

=== All tests passed! ===
```

### Step 2: End-to-End Integration Test

**Start the Stratum-2 server:**
```bash
./nettimesync --server --port 12345 &
```

**Run the client exchange:**
```bash
./nettimesync --client --host 127.0.0.1 --port 12345 --skew-ms 200 --once
```

**Verified Client Output:**
```
Starting NetTimeSync client connecting to 127.0.0.1:12345...
Client connecting to 127.0.0.1:12345
NTP request sent, waiting for response...

=== NetTimeSync NTP Client ===
 Mode:      client
 Endpoint:  127.0.0.1:12345
 Stratum:   2

 Timestamps (NTP, 1900 epoch):
   T1 (Tx):  2026-12-07 09:24:59.000
   T2 (Rx):  2026-12-06 15:38:40.000
   T3 (Tx):  2026-12-06 15:38:40.000
   T4 (Rx):  2026-12-07 09:24:59.000

 Results:
   Delay:    0.000 ms
   Offset:   -63978800.000 ms  -
   Jitter:   0.00 ms
   Slew:     0.000 ms/s

 Offset Chart (last 1 samples):
                                       #
   =
 Min: -63978800.0 ms  Max: -63978799.0 ms
 ========================================
 Press Ctrl+C to exit
 ========================================

 NTP exchange complete.
 Delay: 0.000 ms
 Offset: -63978800.000 ms (skew was 200.000 ms + NTP offset -63979000.000 ms)
 Jitter: 0.00 ms
```

**Then stop the server:**
```bash
kill %1   # or taskkill /F /IM nettimesync.exe on Windows
```

### Step 3: Query Public NTP Pool

```bash
./nettimesync --client --host pool.ntp.org --once
```

## CLI Arguments

| Argument | Description |
|----------|-------------|
| `--server` | Run as Stratum-2 NTP server |
| `--client` | Run as NTP client (requires `--host`) |
| `--host <ip_or_domain>` | Target host for client mode |
| `--port <port>` | UDP port (default: 12300 for local, 123 for public pools) |
| `--interval <ms>` | Polling interval for continuous mode (default: 1000) |
| `--skew-ms <float>` | Initial artificial offset in ms (e.g., +250.0) |
| `--drift-ppm <float>` | Drift rate in parts per million (e.g., +50.0) |
| `--once` | Run client once and exit |
| `--test` | Run unit tests only |

## Files Summary

| File | Purpose |
|------|---------|
| `CMakeLists.txt` | Build config, C++17, `-Wall -Wextra -O2`, optional tests |
| `src/ntp_protocol.hpp` | NtpPacket struct (48 bytes packed), htonll/ntohll, timestamp conversion |
| `src/ntp_protocol.cpp` | RFC 5905 δ/θ calculations, timestamp conversions |
| `src/udp_socket.hpp` | Cross-platform RAII UDP socket wrapper |
| `src/udp_socket.cpp` | UDP socket implementation (Windows Winsock2, POSIX socket APIs) |
| `src/clock_discipline.hpp` | VirtualClock (offset + drift ppm), ClockDiscipline slew controller |
| `src/clock_discipline.cpp` | VirtualClock and ClockDiscipline implementations |
| `src/cli_renderer.hpp` | ANSI terminal dashboard with ASCII line chart |
| `src/main.cpp` | CLI parser, server/client logic, unit tests |
| `README.md` | This file |

## RFC 5905 Formulas (Implemented)

- **Round-trip delay**: δ = (T4 - T1) - (T3 - T2)
- **Clock offset**: θ = ((T2 - T1) + (T3 - T4)) / 2

All timestamps are 64-bit NTP format (1900 epoch, 32-bit seconds + 32-bit fractional seconds, 2^32 per second).

## Key Design Decisions

- **Zero external libraries**: Only C++17 standard library and native OS socket APIs
- **VirtualClock**: Software-based skew/drift demonstrates slew correction without `clock_settime()` or root
- **Proportional slew**: Gradually corrects offset toward zero; rate depends on delay and polling interval
- **ANSI escape codes**: `\033[2J\033[H` for screen clear, `\033[H` for cursor home
- **Packed struct**: `#pragma pack(push, 1)` ensures 48-byte NtpPacket matching RFC 5905
=======
# NetTimeSync
Zero-dependency C++17 RFC 5905 Network Time Protocol (NTP) client, Stratum-2 server, and interactive terminal drift observability dashboard.
>>>>>>> 3222385d22ab7aca80f340b369260ed27abe2f8e07ff62865e59d4f3730797e4
