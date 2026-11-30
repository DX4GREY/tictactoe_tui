#include "net.h"

#include <cerrno>
#include <cstdint>
#include <cstring>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace net {

Client::~Client() { close(); }

std::vector<std::string> splitWs(const std::string& s) {
  std::vector<std::string> out;
  size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
    if (i >= s.size()) break;
    const size_t start = i;
    while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') ++i;
    out.push_back(s.substr(start, i - start));
  }
  return out;
}

bool Client::connectTo(const std::string& host, int port, std::string& err, int timeoutMs) {
  close();
  peerClosed_ = false;
  authFailed_ = false;
  inbuf_.clear();
  kex_.reset();
  channel_.reset();

  struct addrinfo hints;
  std::memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo* res = nullptr;
  const std::string portStr = std::to_string(port);
  const int gai = getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res);
  if (gai != 0 || res == nullptr) {
    err = std::string("resolve failed: ") + gai_strerror(gai);
    return false;
  }

  int lastErr = 0;
  for (struct addrinfo* ai = res; ai != nullptr; ai = ai->ai_next) {
    int fd = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0) {
      lastErr = errno;
      continue;
    }
    const int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = ::connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc != 0 && errno != EINPROGRESS) {
      lastErr = errno;
      ::close(fd);
      continue;
    }
    if (rc != 0) {
      struct pollfd pfd{fd, POLLOUT, 0};
      const int pr = poll(&pfd, 1, timeoutMs);
      if (pr <= 0) {
        lastErr = (pr == 0) ? ETIMEDOUT : errno;
        ::close(fd);
        continue;
      }
      int soerr = 0;
      socklen_t len = sizeof soerr;
      if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &len) != 0 || soerr != 0) {
        lastErr = soerr ? soerr : errno;
        ::close(fd);
        continue;
      }
    }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    fd_ = fd;
    freeaddrinfo(res);
    return true;
  }
  freeaddrinfo(res);
  err = std::string("connection failed: ") + std::strerror(lastErr ? lastErr : ECONNREFUSED);
  return false;
}

void Client::close() {
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
  peerClosed_ = true;
  inbuf_.clear();
  kex_.reset();
  channel_.reset();
}

bool Client::beginHandshake() {
  if (fd_ < 0) return false;
  if (!kex_.generate()) return false;
  return sendRawLine("KEYX " + kex_.publicKeyHex());
}

bool Client::sendRawLine(const std::string& line) {
  if (fd_ < 0) return false;
  std::string data = line;
  data += '\n';
  size_t off = 0;
  while (off < data.size()) {
    const ssize_t n = ::send(fd_, data.data() + off, data.size() - off, MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EINTR) continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        struct pollfd pfd{fd_, POLLOUT, 0};
        if (poll(&pfd, 1, 2000) <= 0) {
          close();
          return false;
        }
        continue;
      }
      close();
      return false;
    }
    off += static_cast<size_t>(n);
  }
  return true;
}

bool Client::sendLine(const std::string& line) {
  if (fd_ < 0) return false;
  if (channel_.ready()) {
    std::string hex;
    if (!channel_.encryptFrame(line, hex)) return false;
    return sendRawLine("ENC " + hex);
  }
  return sendRawLine(line);
}

std::vector<std::string> Client::readLines() {
  std::vector<std::string> out;
  if (fd_ < 0) return out;
  char buf[2048];
  for (;;) {
    const ssize_t n = ::recv(fd_, buf, sizeof buf, 0);
    if (n > 0) {
      inbuf_.append(buf, static_cast<size_t>(n));
      if (inbuf_.size() > 65536) {
        close();
        break;
      }
      continue;
    }
    if (n == 0) {
      peerClosed_ = true;
      ::close(fd_);
      fd_ = -1;
    } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
      peerClosed_ = true;
      ::close(fd_);
      fd_ = -1;
    }
    break;
  }
  size_t pos;
  while ((pos = inbuf_.find('\n')) != std::string::npos) {
    std::string line = inbuf_.substr(0, pos);
    inbuf_.erase(0, pos + 1);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.empty()) continue;

    if (!channel_.ready()) {
      const auto t = splitWs(line);
      if (t.size() == 2 && t[0] == "KEYX_OK") {
        std::array<uint8_t, sec::kKeyLen> txKey{};
        std::array<uint8_t, sec::kKeyLen> rxKey{};
        if (kex_.deriveSessionKeys(t[1], /*isClient=*/true, txKey, rxKey)) {
          channel_.setKeys(txKey, rxKey);
          vichaos_secure_zeroize(txKey.data(), txKey.size());
          vichaos_secure_zeroize(rxKey.data(), rxKey.size());
          kex_.reset();
          out.push_back("__SECURE_READY__");
        } else {
          authFailed_ = true;
          close();
          break;
        }
      } else {
        out.push_back(line);
      }
    } else {
      if (line.size() >= 5 && line.compare(0, 4, "ENC ") == 0) {
        std::string plain;
        if (channel_.decryptFrame(line.substr(4), plain)) {
          out.push_back(std::move(plain));
        } else {
          authFailed_ = true;
          close();
          break;
        }
      } else {
        // Reject unencrypted frames once channel is encrypted
        authFailed_ = true;
        close();
        break;
      }
    }
  }
  return out;
}

bool isPublicHostAlias(const std::string& host) {
  return host.empty() || host == "public";
}

std::string defaultPublicHost() {
  static constexpr uint8_t kCipher[] = {
      0x8e, 0x56, 0x7e, 0x1d, 0x6a, 0x7d, 0x6e, 0xcd,
      0x0d, 0x0d, 0x45, 0xb5, 0x26, 0x9f, 0xd1};
  uint32_t state = 0x5A3C9E17u;
  std::string host;
  host.reserve(sizeof(kCipher));
  for (size_t i = 0; i < sizeof(kCipher); ++i) {
    state = state * 1664525u + 1013904223u;
    const uint8_t k = static_cast<uint8_t>(((state >> 16) ^ (i * 0x4Du)) & 0xFFu);
    host.push_back(static_cast<char>(kCipher[i] ^ k));
  }
  return host;
}

std::string resolveHost(const std::string& host) {
  return isPublicHostAlias(host) ? defaultPublicHost() : host;
}

std::string displayHost(const std::string& host) {
  return isPublicHostAlias(host) ? "Public Server" : host;
}

}  // namespace net
