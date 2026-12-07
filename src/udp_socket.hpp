#pragma once

#include <string>
#include <array>
#include <chrono>
#include <system_error>
#include <optional>

#if defined(_WIN32) || defined(__WIN32__)
#define NTPSYNC_WINDOWS 1
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#ifndef INVALID_SOCKET
#define INVALID_SOCKET ((SOCKET)(~0))
#endif
#else
#define NTPSYNC_POSIX 1
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <errno.h>
#ifndef INVALID_SOCKET
#define INVALID_SOCKET (-1)
#endif
typedef int SOCKET;
#endif

namespace ntpsync {

class UdpSocket {
public:
  UdpSocket() : sock_fd_(INVALID_SOCKET) {
#if defined(NTPSYNC_WINDOWS)
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif
  }

  explicit UdpSocket(bool ipv4) : sock_fd_(INVALID_SOCKET) {
#if defined(NTPSYNC_WINDOWS)
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif
    open(ipv4);
  }

  ~UdpSocket() { close(); }

  UdpSocket(UdpSocket&& other) noexcept : sock_fd_(other.sock_fd_) {
    other.sock_fd_ = INVALID_SOCKET;
  }

  UdpSocket& operator=(UdpSocket&& other) noexcept {
    if (this != &other) {
      close();
      sock_fd_ = other.sock_fd_;
      other.sock_fd_ = INVALID_SOCKET;
    }
    return *this;
  }

  UdpSocket(const UdpSocket&) = delete;
  UdpSocket& operator=(const UdpSocket&) = delete;

  bool open(bool ipv4 = true) {
    close();
#if defined(NTPSYNC_WINDOWS)
    sock_fd_ = socket(AF_INET, SOCK_DGRAM, 0);
#else
    sock_fd_ = socket(AF_INET, SOCK_DGRAM, 0);
#endif
    return sock_fd_ != INVALID_SOCKET;
  }

  void close() {
    if (sock_fd_ != INVALID_SOCKET) {
#if defined(NTPSYNC_WINDOWS)
      closesocket(sock_fd_);
#else
      close(sock_fd_);
#endif
      sock_fd_ = INVALID_SOCKET;
    }
  }

  bool doBind(const std::string& address, uint16_t port) {
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (address.empty() || address == "0.0.0.0") {
      addr.sin_addr.s_addr = htons(INADDR_ANY);
    } else {
      in_addr in;
      if (inet_pton(AF_INET, address.c_str(), &in) <= 0) return false;
      addr.sin_addr = in;
    }
    return (::bind(sock_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
  }

  bool doBindAny(uint16_t port) { return doBind("0.0.0.0", port); }

  bool doConnect(const std::string& address, uint16_t port) {
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    in_addr in;
    if (inet_pton(AF_INET, address.c_str(), &in) <= 0) return false;
    addr.sin_addr = in;
    return (::connect(sock_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
  }

  static std::optional<std::string> resolveHost(const std::string& hostname) {
#if defined(NTPSYNC_WINDOWS)
    ADDRINFOA hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    PADDRINFOA result = nullptr;
    if (GetAddrInfoA(hostname.c_str(), nullptr, &hints, &result) != 0)
      return std::nullopt;
    char ipstr[INET_ADDRSTRLEN];
    sockaddr_in* sa = reinterpret_cast<sockaddr_in*>(result->ai_addr);
    inet_ntop(AF_INET, &(sa->sin_addr), ipstr, INET_ADDRSTRLEN);
    FreeAddrInfoA(result);
    return std::string(ipstr);
#else
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* result = nullptr;
    int status = getaddrinfo(hostname.c_str(), nullptr, &hints, &result);
    if (status != 0) return std::nullopt;
    char ipstr[INET_ADDRSTRLEN];
    sockaddr_in* sa = reinterpret_cast<sockaddr_in*>(result->ai_addr);
    inet_ntop(AF_INET, &(sa->sin_addr), ipstr, INET_ADDRSTRLEN);
    freeaddrinfo(result);
    return std::string(ipstr);
#endif
  }

  bool setRecvTimeout(int milliseconds) {
#if defined(NTPSYNC_WINDOWS)
    int timeout = milliseconds;
    return (setsockopt(sock_fd_, SOL_SOCKET, SO_RCVTIMEO,
                       reinterpret_cast<const char*>(&timeout), sizeof(timeout)) == 0);
#else
    timeval tv{};
    tv.tv_sec = milliseconds / 1000;
    tv.tv_usec = (milliseconds % 1000) * 1000;
    return (setsockopt(sock_fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0);
#endif
  }

  ssize_t sendPacket(const void* data, size_t size, const sockaddr_in& destination) const {
    return ::sendto(sock_fd_, reinterpret_cast<const char*>(data), static_cast<int>(size),
                  0, reinterpret_cast<const sockaddr*>(&destination), sizeof(destination));
  }

  ssize_t sendPacket(const void* data, size_t size) const {
    return ::send(sock_fd_, reinterpret_cast<const char*>(data), static_cast<int>(size), 0);
  }

  ssize_t recvPacket(void* buffer, size_t buffer_size, sockaddr_in* sender = nullptr) const {
    int from_len = sender ? static_cast<int>(sizeof(*sender)) : 0;
    return ::recvfrom(sock_fd_, reinterpret_cast<char*>(buffer),
                      static_cast<int>(buffer_size),
                      0, sender ? reinterpret_cast<sockaddr*>(&*sender) : nullptr,
                      &from_len);
  }

  explicit operator bool() const { return sock_fd_ != INVALID_SOCKET; }
  SOCKET fd() const { return sock_fd_; }
  bool isOpen() const { return sock_fd_ != INVALID_SOCKET; }

private:
  SOCKET sock_fd_;
};

inline sockaddr_in makeEndpoint(const std::string& ip, uint16_t port) {
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  in_addr in;
  inet_pton(AF_INET, ip.c_str(), &in);
  addr.sin_addr = in;
  return addr;
}

} // namespace ntpsync