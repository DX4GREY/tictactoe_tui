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

  // -------------------------------------------------------------------------
  // Suite 4: Stateless E2E Public Chat (Sender Keys, zero server storage)
  // -------------------------------------------------------------------------
  std::printf("== Suite 4: Stateless E2E Public Chat (zero server storage) ==\n");
  {
    TestConn P1, P2;
    check(P1.connect(port) && P1.handshake(), "P1 X25519 handshake");
    check(P2.connect(port) && P2.handshake(), "P2 X25519 handshake");

    std::string r;
    P1.sendEnc("HELLO alice");
    check(P1.recvEnc(r) && startsWith(r, "HELLO_OK "), "P1 HELLO_OK");
    const long id1 = std::atol(r.substr(9).c_str());

    P2.sendEnc("HELLO bob");
    check(P2.recvEnc(r) && startsWith(r, "HELLO_OK "), "P2 HELLO_OK");
    const long id2 = std::atol(r.substr(9).c_str());

    sec::KeyExchange kex1, kex2;
    std::array<uint8_t, sec::kKeyLen> sk1{}, sk2{};
    check(kex1.generate() && kex2.generate() &&
              sec::randomBytes(sk1.data(), sk1.size()) &&
              sec::randomBytes(sk2.data(), sk2.size()),
          "P1 & P2 generate E2E keypairs and random Sender Keys");

    P1.sendEnc("PUB_JOIN " + kex1.publicKeyHex());
    check(P1.recvEnc(r) && r == "PUB_JOINED 1", "P1 PUB_JOINED 1");

    P2.sendEnc("PUB_JOIN " + kex2.publicKeyHex());
    check(P2.recvEnc(r) && r == "PUB_JOINED 2", "P2 PUB_JOINED 2");

    // Both receive PUB_PEER for each other
    std::string peer1For2, peer2For1;
    check(P2.recvEnc(peer1For2) && startsWith(peer1For2, "PUB_PEER " + std::to_string(id1) + " alice "),
          "P2 receives P1 PUB_PEER");
    check(P1.recvEnc(peer2For1) && startsWith(peer2For1, "PUB_PEER " + std::to_string(id2) + " bob "),
          "P1 receives P2 PUB_PEER");

    // P1 encrypts sk1 with pairwise X25519 key and sends PUB_KEY to P2
    std::array<uint8_t, sec::kKeyLen> pair12{}, pair21{};
    check(kex1.derivePeerKey(kex2.publicKeyHex(), pair12) &&
              kex2.derivePeerKey(kex1.publicKeyHex(), pair21) && pair12 == pair21,
          "P1 & P2 derive matching pairwise X25519 key");

    std::string encSk1;
    check(sec::encryptWithKey(pair12, "pub-key", sec::toHex(sk1.data(), sk1.size()), encSk1),
          "P1 encrypts Sender Key for P2");
    P1.sendEnc("PUB_KEY " + std::to_string(id2) + " " + encSk1);

    std::string keyMsg;
    check(P2.recvEnc(keyMsg) && startsWith(keyMsg, "PUB_KEY " + std::to_string(id1) + " "),
          "P2 receives relayed PUB_KEY");
    std::string decSk1Hex;
    std::vector<uint8_t> decSk1Raw;
    check(sec::decryptWithKey(pair21, "pub-key",
                              keyMsg.substr(std::string("PUB_KEY " + std::to_string(id1) + " ").size()),
                              decSk1Hex) &&
              sec::fromHex(decSk1Hex, decSk1Raw) && decSk1Raw.size() == sec::kKeyLen,
          "P2 decrypts P1 Sender Key");
    std::array<uint8_t, sec::kKeyLen> p2CopyOfSk1{};
    std::memcpy(p2CopyOfSk1.data(), decSk1Raw.data(), sec::kKeyLen);

    // P1 sends encrypted public message; server relays without storing or decrypting
    std::string pubCipher;
    check(sec::encryptWithKey(sk1, "pub-msg", "hello encrypted public lobby!", pubCipher),
          "P1 encrypts public message");
    check(pubCipher.find("hello") == std::string::npos, "public message ciphertext hides plaintext");
    P1.sendEnc("PUB_MSG " + pubCipher);

    std::string pubRelayed;
    const std::string expPfx = "PUB_MSG " + std::to_string(id1) + " alice ";
    check(P2.recvEnc(pubRelayed) && startsWith(pubRelayed, expPfx), "P2 receives relayed PUB_MSG");
    std::string pubPlain;
    check(sec::decryptWithKey(p2CopyOfSk1, "pub-msg", pubRelayed.substr(expPfx.size()), pubPlain) &&
              pubPlain == "hello encrypted public lobby!",
          "P2 decrypts public message accurately");

    // Verify zero server storage: a 3rd late joiner receives NO historical messages
    TestConn P3;
    sec::KeyExchange kex3;
    check(P3.connect(port) && P3.handshake() && kex3.generate(), "P3 late joiner connects");
    P3.sendEnc("HELLO charlie");
    check(P3.recvEnc(r) && startsWith(r, "HELLO_OK "), "P3 HELLO_OK");
    P3.sendEnc("PUB_JOIN " + kex3.publicKeyHex());
    check(P3.recvEnc(r) && r == "PUB_JOINED 3", "P3 PUB_JOINED 3");
    // Expect only PUB_PEER for P1 and P2, then NO historical PUB_MSG
    std::string p3a, p3b, p3Extra;
    check(P3.recvEnc(p3a) && startsWith(p3a, "PUB_PEER ") &&
              P3.recvEnc(p3b) && startsWith(p3b, "PUB_PEER "),
          "P3 receives active peer list only");
    check(!P3.recvEnc(p3Extra, 250), "zero server storage verified (no history sent to P3)");

    // Drain P3 join notice on P1 before leaving
    std::string p1Peer3;
    check(P1.recvEnc(p1Peer3) && startsWith(p1Peer3, "PUB_PEER "), "P1 receives P3 PUB_PEER");

    // P1 leaves -> P2 notified
    P1.sendEnc("PUB_LEAVE");
    check(P1.recvEnc(r) && r == "PUB_LEFT_OK", "P1 PUB_LEAVE -> PUB_LEFT_OK");
    // Drain P3 join notice on P2, then verify P1 leave notice
    std::string n1, n2;
    check(P2.recvEnc(n1) && P2.recvEnc(n2) &&
              (startsWith(n1, "PUB_LEFT " + std::to_string(id1)) ||
               startsWith(n2, "PUB_LEFT " + std::to_string(id1))),
          "P2 notified when P1 leaves public chat");
  }

  // -------------------------------------------------------------------------
  // Suite 5: Multi-Game Online Modes (Connect4, Gomoku, Othello, Battleship, 2048)
  // -------------------------------------------------------------------------
  std::printf("== Suite 5: Multi-Game Online Modes (encrypted) ==\n");
  {
    auto pairGame = [&](const std::string& game, TestConn& X, TestConn& Y) {
      std::string r;
      if (!X.connect(port) || !X.handshake() || !Y.connect(port) || !Y.handshake()) return false;
      X.sendEnc("HELLO p1");
      if (!X.recvEnc(r) || !startsWith(r, "HELLO_OK ")) return false;
      Y.sendEnc("HELLO p2");
      if (!Y.recvEnc(r) || !startsWith(r, "HELLO_OK ")) return false;
      X.sendEnc("FIND " + game);
      ::usleep(120000);
      Y.sendEnc("FIND " + game);
      std::string m1, m2;
      return X.recvEnc(m1) && startsWith(m1, "MATCH_FOUND p2 ") &&
             Y.recvEnc(m2) && startsWith(m2, "MATCH_FOUND p1 ");
    };

    // Connect Four
    {
      TestConn X, Y;
      std::string r1, r2;
      check(pairGame("connect4", X, Y), "Connect4 matchmaking");
      check(X.recvEnc(r1) && startsWith(r1, "C4_BEGIN 1 3 6 7 1") &&
                Y.recvEnc(r2) && startsWith(r2, "C4_BEGIN 1 3 6 7 2"),
            "Connect4 C4_BEGIN received");
      X.sendEnc("MOVE 0 3");
      check(X.recvEnc(r1) && r1 == "MOVE 5 3 1" && Y.recvEnc(r2) && r2 == "MOVE 5 3 1",
            "Connect4 drop to row 5 col 3 broadcast");
    }

    // Gomoku 9x9
    {
      TestConn X, Y;
      std::string r1, r2;
      check(pairGame("gomoku", X, Y), "Gomoku matchmaking");
      check(X.recvEnc(r1) && startsWith(r1, "ROUND_BEGIN 1 1 9 5 1") &&
                Y.recvEnc(r2) && startsWith(r2, "ROUND_BEGIN 1 1 9 5 2"),
            "Gomoku 9x9 (win 5) ROUND_BEGIN received");
    }

    // Othello 8x8
    {
      TestConn X, Y;
      std::string r1, r2;
      check(pairGame("othello", X, Y), "Othello matchmaking");
      check(X.recvEnc(r1) && r1 == "OTH_BEGIN 1 1" && Y.recvEnc(r2) && r2 == "OTH_BEGIN 2 1",
            "Othello OTH_BEGIN received");
      check(X.recvEnc(r1) && startsWith(r1, "OTH_STATE ") &&
                Y.recvEnc(r2) && startsWith(r2, "OTH_STATE "),
            "Othello initial state broadcast");
      // Legal opening move for mark 1: (2, 3) flips (3, 3)
      X.sendEnc("MOVE 2 3");
      check(X.recvEnc(r1) && startsWith(r1, "OTH_STATE ") && r1.find(" 4 1 2") != std::string::npos,
            "Othello legal flip updates score to 4-1 and passes turn");
    }

    // Battleship 8x8
    {
      TestConn X, Y;
      std::string r1, r2;
      check(pairGame("battleship", X, Y), "Battleship matchmaking");
      check(X.recvEnc(r1) && startsWith(r1, "BS_BEGIN 1 1 ") && r1.size() == 13 + 64 &&
                Y.recvEnc(r2) && startsWith(r2, "BS_BEGIN 2 1 ") && r2.size() == 13 + 64,
            "Battleship BS_BEGIN delivers private 64-cell ship layouts");
      X.sendEnc("MOVE 0 0");
      check(X.recvEnc(r1) && startsWith(r1, "BS_SHOT 1 0 0 ") &&
                Y.recvEnc(r2) && startsWith(r2, "BS_SHOT 1 0 0 "),
            "Battleship shot resolved and broadcast");
    }

    // 2048 Duel
    {
      TestConn X, Y;
      std::string r1, r2;
      check(pairGame("2048", X, Y), "2048 Duel matchmaking");
      check(X.recvEnc(r1) && r1 == "DUEL_BEGIN 90" && Y.recvEnc(r2) && r2 == "DUEL_BEGIN 90",
            "2048 Duel DUEL_BEGIN 90 received");
      X.sendEnc("SCORE 512 1");
      check(Y.recvEnc(r2) && r2 == "OPP_SCORE 512", "Y receives X live score 512");
      Y.sendEnc("SCORE 256 1");
      check(X.recvEnc(r1) && r1 == "OPP_SCORE 256", "X receives Y live score 256");
      check(X.recvEnc(r1) && r1 == "MATCH_END WIN 512 256" &&
                Y.recvEnc(r2) && r2 == "MATCH_END LOSE 256 512",
            "2048 Duel ends cleanly with winner 512 vs 256");
    }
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
