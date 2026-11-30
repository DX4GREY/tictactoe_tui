// crypto.h — End-to-End X25519 key exchange + ViChaos v3 (AES-256-GCM) encryption.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "vichaos.h"

namespace sec {

constexpr size_t kPubKeyLen = 32;
constexpr size_t kKeyLen = VICHAOS_KEY_SIZE;  // 32 bytes (AES-256)

// Global init/cleanup (wraps vichaos_global_init / vichaos_global_cleanup).
bool init();
void cleanup();

// Hex encoding / decoding and CSPRNG helpers.
std::string toHex(const uint8_t* data, size_t len);
bool fromHex(const std::string& hex, std::vector<uint8_t>& out);
bool randomBytes(uint8_t* out, size_t len);

// Ephemeral X25519 keypair for End-to-End Diffie-Hellman key delivery.
class KeyExchange {
 public:
  KeyExchange() = default;
  ~KeyExchange();
  KeyExchange(const KeyExchange&) = delete;
  KeyExchange& operator=(const KeyExchange&) = delete;

  // Generate a fresh ephemeral X25519 keypair.
  bool generate();
  // Return 32-byte raw public key (hex-encoded, 64 chars).
  std::string publicKeyHex() const;
  const std::array<uint8_t, kPubKeyLen>& publicKey() const { return pub_; }
  bool valid() const { return pkey_ != nullptr; }

  // Derive two directional 256-bit AES keys (c2s, s2c) from peer's public key
  // using X25519 ECDH + HKDF-SHA256.
  // `isClient` determines salt ordering (clientPub || serverPub).
  bool deriveSessionKeys(const std::string& peerPubHex, bool isClient,
                         std::array<uint8_t, kKeyLen>& txKey,
                         std::array<uint8_t, kKeyLen>& rxKey) const;

  // Derive a symmetric 256-bit E2E key for peer-to-peer chat (order-independent
  // salt derived by sorting the two public keys lexicographically).
  bool derivePeerKey(const std::string& peerPubHex,
                     std::array<uint8_t, kKeyLen>& sharedKey) const;

  void reset();

 private:
  void* pkey_ = nullptr;  // EVP_PKEY*
  std::array<uint8_t, kPubKeyLen> pub_{};
};

// Authenticated encrypted channel using ViChaos v3 AES-256-GCM AEAD
// with monotonic 64-bit sequence numbers bound via AAD (anti-replay & anti-tamper).
class Channel {
 public:
  Channel() = default;
  ~Channel();

  void setKeys(const std::array<uint8_t, kKeyLen>& txKey,
               const std::array<uint8_t, kKeyLen>& rxKey);
  void reset();
  bool ready() const { return ready_; }

  // Encrypt plaintext into hex frame: seq(8) || iv(12) || ciphertext(n) || tag(16).
  bool encryptFrame(const std::string& plaintext, std::string& outHex);
  // Decrypt and authenticate hex frame; verifies strict sequence order and GCM tag.
  bool decryptFrame(const std::string& inHex, std::string& outPlaintext);

 private:
  bool ready_ = false;
  std::array<uint8_t, kKeyLen> txKey_{};
  std::array<uint8_t, kKeyLen> rxKey_{};
  uint64_t txSeq_ = 0;
  uint64_t rxSeq_ = 0;
};

// Single-shot peer-to-peer E2E message encryption (random IV + ViChaos AES-256-GCM).
// Output hex format: iv(12) || ciphertext(n) || tag(16).
bool encryptWithKey(const std::array<uint8_t, kKeyLen>& key,
                    const std::string& aad,
                    const std::string& plaintext,
                    std::string& outHex);

bool decryptWithKey(const std::array<uint8_t, kKeyLen>& key,
                    const std::string& aad,
                    const std::string& inHex,
                    std::string& outPlaintext);

// Local storage encryption using ViChaos v3 (PBKDF2-HMAC-SHA256 + AES-256-GCM).
// Produces the full ViChaos v3 binary format:
//   [MAGIC "ViChaos"(7)] [VER 0x03(1)] [SALT(16)] [IV(12)] [CIPHERTEXT(n)] [TAG(16)]
bool encryptLocalData(const std::string& plaintext, std::vector<uint8_t>& outBlob);
bool decryptLocalData(const std::vector<uint8_t>& blob, std::string& outPlaintext);

}  // namespace sec
