// security_test.cpp — Unit + end-to-end tests for ViChaos v3 encryption,
// X25519 end-to-end key delivery, anti-tamper/anti-replay, and live server protocol.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "crypto.h"

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& label) {
  if (cond) {
    ++g_pass;
    std::printf("  \033[32mPASS\033[0m %s\n", label.c_str());
  } else {
    ++g_fail;
    std::printf("  \033[31mFAIL\033[0m %s\n", label.c_str());
  }
}

class TestConn {
 public:
  ~TestConn() { close(); }

  bool connect(int port) {
    fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd_ < 0) return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (::connect(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
      ::close(fd_);
      fd_ = -1;
      return false;
    }
    return true;
  }

  void close() {
    if (fd_ >= 0) {
      ::close(fd_);
      fd_ = -1;
    }
  }

  bool sendRaw(const std::string& line) {
    std::string data = line + "\n";
    return ::send(fd_, data.data(), data.size(), MSG_NOSIGNAL) ==
           static_cast<ssize_t>(data.size());
  }

  bool recvRaw(std::string& out, int timeoutMs = 5000) {
    out.clear();
    for (;;) {
      const size_t nl = buf_.find('\n');
      if (nl != std::string::npos) {
        out = buf_.substr(0, nl);
        buf_.erase(0, nl + 1);
        while (!out.empty() && out.back() == '\r') out.pop_back();
        return true;
      }
      pollfd p{fd_, POLLIN, 0};
      const int pr = ::poll(&p, 1, timeoutMs);
      if (pr <= 0) return false;
      char tmp[1024];
      const ssize_t n = ::recv(fd_, tmp, sizeof(tmp), 0);
      if (n <= 0) return false;
      buf_.append(tmp, static_cast<size_t>(n));
    }
  }

  bool handshake() {
    sec::KeyExchange kex;
    if (!kex.generate()) return false;
    if (!sendRaw("KEYX " + kex.publicKeyHex())) return false;
    std::string resp;
    if (!recvRaw(resp)) return false;
    if (resp.compare(0, 8, "KEYX_OK ") != 0) return false;
    std::array<uint8_t, sec::kKeyLen> tx{}, rx{};
    if (!kex.deriveSessionKeys(resp.substr(8), true, tx, rx)) return false;
    ch_.setKeys(tx, rx);
    vichaos_secure_zeroize(tx.data(), tx.size());
    vichaos_secure_zeroize(rx.data(), rx.size());
    return true;
  }

  bool sendEnc(const std::string& line) {
    std::string hex;
    if (!ch_.encryptFrame(line, hex)) return false;
    return sendRaw("ENC " + hex);
  }

  bool recvEnc(std::string& out, int timeoutMs = 5000) {
    std::string raw;
    if (!recvRaw(raw, timeoutMs)) return false;
    if (raw.compare(0, 4, "ENC ") != 0) return false;
    return ch_.decryptFrame(raw.substr(4), out);
  }

 private:
  int fd_ = -1;
  std::string buf_;
  sec::Channel ch_;
};

bool startsWith(const std::string& s, const std::string& pfx) {
  return s.size() >= pfx.size() && s.compare(0, pfx.size(), pfx) == 0;
}

}  // namespace

int main(int argc, char** argv) {
  const int port = (argc > 1) ? std::atoi(argv[1]) : 19155;
  if (!sec::init()) {
    std::fprintf(stderr, "sec::init() failed\n");
    return 1;
  }

  // -------------------------------------------------------------------------
  // Suite 1: ViChaos v3 local config encryption & anti-tamper
  // -------------------------------------------------------------------------
  std::printf("== Suite 1: ViChaos v3 local data encryption & tamper detection ==\n");
  {
    const std::string cfg = "nick=Player\nhost=public\nport=7070\nwin=10\nlose=2\ndraw=3\n";
    std::vector<uint8_t> blob;
    check(sec::encryptLocalData(cfg, blob), "encryptLocalData succeeds");
    check(blob.size() >= VICHAOS_OVERHEAD &&
              std::memcmp(blob.data(), VICHAOS_FORMAT_MAGIC, VICHAOS_FORMAT_MAGIC_LEN) == 0 &&
              blob[VICHAOS_FORMAT_MAGIC_LEN] == VICHAOS_PAYLOAD_VERSION,
          "encrypted blob carries ViChaos v3 header");

    std::string dec;
    check(sec::decryptLocalData(blob, dec) && dec == cfg, "decryptLocalData round-trip matches");

    // Flip 1 bit in ciphertext
    std::vector<uint8_t> tampered = blob;
    tampered[VICHAOS_HEADER_OVERHEAD + 3] ^= 0x01;
    std::string badDec;
    check(!sec::decryptLocalData(tampered, badDec), "ciphertext 1-bit tamper rejected");

    // Flip 1 bit in header salt
    std::vector<uint8_t> tamperedHdr = blob;
    tamperedHdr[VICHAOS_FORMAT_MAGIC_LEN + 2] ^= 0x80;
    check(!sec::decryptLocalData(tamperedHdr, badDec), "header tamper rejected");
  }

  // -------------------------------------------------------------------------
  // Suite 2: X25519 E2E key delivery + ViChaos AEAD anti-replay & anti-tamper
  // -------------------------------------------------------------------------
  std::printf("== Suite 2: X25519 key delivery & channel anti-replay/tamper ==\n");
  {
    sec::KeyExchange cKex, sKex;
    check(cKex.generate() && sKex.generate(), "generate ephemeral X25519 keypairs");

    std::array<uint8_t, sec::kKeyLen> cTx{}, cRx{}, sTx{}, sRx{};
    check(cKex.deriveSessionKeys(sKex.publicKeyHex(), true, cTx, cRx), "client derives session keys");
    check(sKex.deriveSessionKeys(cKex.publicKeyHex(), false, sTx, sRx), "server derives session keys");
    check(cTx == sRx && cRx == sTx, "client & server derived matching directional keys");

    sec::Channel cCh, sCh;
    cCh.setKeys(cTx, cRx);
    sCh.setKeys(sTx, sRx);

    std::string f1, p1;
    check(cCh.encryptFrame("MOVE 1 1", f1), "encrypt frame #0");
    check(sCh.decryptFrame(f1, p1) && p1 == "MOVE 1 1", "decrypt frame #0 matches");

    // Replay frame #0 -> must fail
    std::string replayOut;
    check(!sCh.decryptFrame(f1, replayOut), "replayed frame #0 rejected");

    // Tamper 1 hex char in frame #1 -> must fail
    std::string f2, tamperOut;
    check(cCh.encryptFrame("MOVE 0 2", f2), "encrypt frame #1");
    std::string f2Bad = f2;
    f2Bad[f2Bad.size() - 4] = (f2Bad[f2Bad.size() - 4] == 'a') ? 'b' : 'a';
    check(!sCh.decryptFrame(f2Bad, tamperOut), "tampered frame #1 rejected");
    check(sCh.decryptFrame(f2, p1) && p1 == "MOVE 0 2", "valid frame #1 still decrypts");
  }

  // -------------------------------------------------------------------------
  // Suite 3: Live encrypted server protocol + Player-to-Player E2E chat
  // -------------------------------------------------------------------------
  std::printf("== Suite 3: Live server encrypted protocol & E2E chat (port %d) ==\n", port);
  pid_t srvPid = ::fork();
  if (srvPid == 0) {
    std::string portStr = std::to_string(port);
    ::execl("./bin/tictactoe-server", "./bin/tictactoe-server", "-p", portStr.c_str(), "--quiet",
            nullptr);
    _exit(127);
  }
  ::usleep(350000);

  // Plaintext downgrade attempt must be rejected
  {
    TestConn plain;
    check(plain.connect(port), "connect plaintext probe");
    plain.sendRaw("HELLO attacker");
    std::string r;
    check(plain.recvRaw(r) && startsWith(r, "ERR encryption required"),
          "plaintext command before KEYX rejected");
  }

  // Basic encrypted session
  {
    TestConn solo;
    check(solo.connect(port) && solo.handshake(), "solo X25519 handshake");
    solo.sendEnc("HELLO tester");
    std::string r;
    check(solo.recvEnc(r) && startsWith(r, "HELLO_OK "), "encrypted HELLO -> HELLO_OK");
    solo.sendEnc("PING");
    check(solo.recvEnc(r) && r == "PONG", "encrypted PING -> PONG");
    solo.sendEnc("QUIT");
    check(solo.recvEnc(r) && r == "BYE", "encrypted QUIT -> BYE");
  }

  // Two-player encrypted match + P2P E2E chat + full round 1 + round 2
  {
    TestConn A, B;
    check(A.connect(port) && A.handshake(), "A X25519 handshake");
    check(B.connect(port) && B.handshake(), "B X25519 handshake");

    std::string r;
    A.sendEnc("HELLO carol");
    check(A.recvEnc(r) && startsWith(r, "HELLO_OK "), "A HELLO_OK");
    B.sendEnc("HELLO dave");
    check(B.recvEnc(r) && startsWith(r, "HELLO_OK "), "B HELLO_OK");

    A.sendEnc("FIND");
    ::usleep(200000);
    B.sendEnc("FIND");

    check(A.recvEnc(r) && r == "MATCH_FOUND dave 3", "A MATCH_FOUND");
    check(B.recvEnc(r) && r == "MATCH_FOUND carol 3", "B MATCH_FOUND");
    check(A.recvEnc(r) && startsWith(r, "ROUND_BEGIN 1 3 3"), "A ROUND_BEGIN 1 3x3");
    check(B.recvEnc(r) && startsWith(r, "ROUND_BEGIN 1 3 3"), "B ROUND_BEGIN 1 3x3");

    // Player-to-player E2E chat key exchange relayed through server
    sec::KeyExchange e2eA, e2eB;
    check(e2eA.generate() && e2eB.generate(), "generate P2P E2E chat keypairs");
    A.sendEnc("E2E_PUB " + e2eA.publicKeyHex());
    B.sendEnc("E2E_PUB " + e2eB.publicKeyHex());

    std::string pubFromA, pubFromB;
    check(B.recvEnc(pubFromA) && startsWith(pubFromA, "E2E_PUB "), "B receives A E2E_PUB");
    check(A.recvEnc(pubFromB) && startsWith(pubFromB, "E2E_PUB "), "A receives B E2E_PUB");

    std::array<uint8_t, sec::kKeyLen> keyA{}, keyB{};
    check(e2eA.derivePeerKey(pubFromB.substr(8), keyA) &&
              e2eB.derivePeerKey(pubFromA.substr(8), keyB) && keyA == keyB,
          "A & B derived identical P2P E2E chat key");

    std::string cipherHex, plainChat;
    check(sec::encryptWithKey(keyA, "chat", "secret strategy glhf!", cipherHex),
          "A encrypts E2E chat with ViChaos AEAD");
    check(cipherHex.find("secret") == std::string::npos, "E2E chat ciphertext hides plaintext");
    A.sendEnc("E2E_CHAT " + cipherHex);
    check(B.recvEnc(r) && startsWith(r, "E2E_CHAT carol "), "B receives relayed E2E_CHAT");
    check(sec::decryptWithKey(keyB, "chat", r.substr(15), plainChat) &&
              plainChat == "secret strategy glhf!",
          "B decrypts E2E chat accurately");

    // Move validation over encrypted channel
    B.sendEnc("MOVE 0 0");
    check(B.recvEnc(r) && startsWith(r, "ERR not your turn"), "B out-of-turn rejected");
    A.sendEnc("MOVE 9 9");
    check(A.recvEnc(r) && startsWith(r, "ERR invalid move"), "A out-of-bounds rejected");

    // Complete round 1 (A wins row 0)
    auto moveStep = [&](TestConn& mover, TestConn& other, int row, int col, const std::string& exp) {
      mover.sendEnc("MOVE " + std::to_string(row) + " " + std::to_string(col));
      std::string r1, r2;
      return mover.recvEnc(r1) && r1 == exp && other.recvEnc(r2) && r2 == exp;
    };
    check(moveStep(A, B, 0, 0, "MOVE 0 0 1") && moveStep(B, A, 1, 0, "MOVE 1 0 2") &&
              moveStep(A, B, 0, 1, "MOVE 0 1 1") && moveStep(B, A, 1, 1, "MOVE 1 1 2") &&
              moveStep(A, B, 0, 2, "MOVE 0 2 1"),
          "encrypted round 1 moves broadcast cleanly");
    check(A.recvEnc(r) && startsWith(r, "ROUND_END WIN 3 0"), "A wins round 1 (3-0)");
    check(B.recvEnc(r) && startsWith(r, "ROUND_END LOSE 0 3"), "B loses round 1 (0-3)");

    // Automatic round 2 transition (4x4)
    check(A.recvEnc(r, 6000) && startsWith(r, "ROUND_BEGIN 2 3 4"), "A ROUND_BEGIN 2 4x4");
    check(B.recvEnc(r, 6000) && startsWith(r, "ROUND_BEGIN 2 3 4"), "B ROUND_BEGIN 2 4x4");

    A.sendEnc("QUIT");
    check(A.recvEnc(r) && r == "BYE", "A encrypted QUIT -> BYE");
  }

  if (srvPid > 0) {
    ::kill(srvPid, SIGTERM);
    ::waitpid(srvPid, nullptr, 0);
  }

  sec::cleanup();
  std::printf("\n======================================\n");
  std::printf("Result: \033[32m%d PASS\033[0m, \033[31m%d FAIL\033[0m\n", g_pass, g_fail);
  std::printf("======================================\n");
  return g_fail == 0 ? 0 : 1;
}
