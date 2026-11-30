// net.h — non-blocking TCP client for line-based text protocol.
#pragma once

#include <string>
#include <vector>

#include "crypto.h"

namespace net {

class Client {
 public:
  Client() = default;
  ~Client();
  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;

  bool connectTo(const std::string& host, int port, std::string& err, int timeoutMs = 4000);
  // Initiate X25519 end-to-end key exchange (sends KEYX <pub>).
  bool beginHandshake();
  void close();
  bool connected() const { return fd_ >= 0; }
  bool encrypted() const { return channel_.ready(); }
  bool authFailed() const { return authFailed_; }
  int fd() const { return fd_; }

  bool sendLine(const std::string& line);
  // Read all complete lines currently buffered (non-blocking).
  // Automatically handles KEYX_OK (emits "__SECURE_READY__") and decrypts ENC frames.
  std::vector<std::string> readLines();
  // True if the peer closed the connection.
  bool peerClosed() const { return peerClosed_; }

 private:
  bool sendRawLine(const std::string& line);

  int fd_ = -1;
  std::string inbuf_;
  bool peerClosed_ = false;
  bool authFailed_ = false;
  sec::KeyExchange kex_;
  sec::Channel channel_;
};

std::vector<std::string> splitWs(const std::string& s);

// Default public server host (stored encrypted in binary, decoded at runtime).
bool isPublicHostAlias(const std::string& host);
std::string defaultPublicHost();
std::string resolveHost(const std::string& host);
std::string displayHost(const std::string& host);

}  // namespace net
