#include "crypto.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

namespace sec {
namespace {

const char kHexDigits[] = "0123456789abcdef";

int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

void writeBe64(uint8_t out[8], uint64_t v) {
  for (int i = 7; i >= 0; --i) {
    out[i] = static_cast<uint8_t>(v & 0xFFu);
    v >>= 8;
  }
}

uint64_t readBe64(const uint8_t in[8]) {
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i) {
    v = (v << 8) | static_cast<uint64_t>(in[i]);
  }
  return v;
}

// RFC 5869 HKDF-SHA256 (Extract + Expand to 32 bytes).
bool hkdfSha256(const uint8_t* salt, size_t saltLen,
                const uint8_t* ikm, size_t ikmLen,
                const std::string& info,
                uint8_t outKey[kKeyLen]) {
  uint8_t prk[SHA256_DIGEST_LENGTH];
  unsigned int prkLen = 0;
  if (!HMAC(EVP_sha256(), salt, static_cast<int>(saltLen), ikm, ikmLen, prk, &prkLen) ||
      prkLen != SHA256_DIGEST_LENGTH) {
    return false;
  }
  std::vector<uint8_t> msg(info.begin(), info.end());
  msg.push_back(0x01);  // block counter = 1 (32 bytes output)
  unsigned int okmLen = 0;
  const bool ok = HMAC(EVP_sha256(), prk, static_cast<int>(prkLen), msg.data(), msg.size(),
                       outKey, &okmLen) != nullptr &&
                  okmLen == kKeyLen;
  vichaos_secure_zeroize(prk, sizeof(prk));
  return ok;
}

// Derive a machine+user-bound passphrase for ViChaos local config encryption
// so tampering or copying config files fails AEAD authentication.
std::string deriveLocalPassphrase() {
  static constexpr uint8_t kDomain[] = {
      0x37, 0xa2, 0x19, 0xe4, 0x5c, 0x81, 0x0f, 0xd6,
      0x4b, 0x93, 0x72, 0xc8, 0x1e, 0x65, 0xaf, 0x20};
  std::string seed;
  seed.reserve(128);
  for (size_t i = 0; i < sizeof(kDomain); ++i) {
    seed.push_back(static_cast<char>(kDomain[i] ^ static_cast<uint8_t>(0x5Au + i * 7u)));
  }

  // Bind to local machine-id (Linux) if available
  FILE* f = std::fopen("/etc/machine-id", "r");
  if (!f) f = std::fopen("/var/lib/dbus/machine-id", "r");
  if (f) {
    char buf[128] = {};
    if (std::fgets(buf, sizeof(buf), f)) {
      seed.append(buf);
    }
    std::fclose(f);
  }
  const char* user = std::getenv("USER");
  if (user && *user) seed.append(user);
  const char* home = std::getenv("HOME");
  if (home && *home) seed.append(home);

  uint8_t digest[SHA256_DIGEST_LENGTH];
  SHA256(reinterpret_cast<const uint8_t*>(seed.data()), seed.size(), digest);
  std::string pass = toHex(digest, sizeof(digest));
  vichaos_secure_zeroize(digest, sizeof(digest));
  return pass;
}

}  // namespace

bool init() { return vichaos_global_init() == VICHAOS_SUCCESS; }

void cleanup() { vichaos_global_cleanup(); }

std::string toHex(const uint8_t* data, size_t len) {
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out.push_back(kHexDigits[(data[i] >> 4) & 0x0Fu]);
    out.push_back(kHexDigits[data[i] & 0x0Fu]);
  }
  return out;
}

bool fromHex(const std::string& hex, std::vector<uint8_t>& out) {
  out.clear();
  if (hex.size() % 2 != 0) return false;
  out.reserve(hex.size() / 2);
  for (size_t i = 0; i < hex.size(); i += 2) {
    const int hi = hexVal(hex[i]);
    const int lo = hexVal(hex[i + 1]);
    if (hi < 0 || lo < 0) {
      out.clear();
      return false;
    }
    out.push_back(static_cast<uint8_t>((hi << 4) | lo));
  }
  return true;
}

bool randomBytes(uint8_t* out, size_t len) {
  if (!out || len == 0) return false;
  return RAND_bytes(out, static_cast<int>(len)) == 1;
}

// ---------------------------------------------------------------------------
// KeyExchange (X25519)
// ---------------------------------------------------------------------------
KeyExchange::~KeyExchange() { reset(); }

void KeyExchange::reset() {
  if (pkey_) {
    EVP_PKEY_free(static_cast<EVP_PKEY*>(pkey_));
    pkey_ = nullptr;
  }
  vichaos_secure_zeroize(pub_.data(), pub_.size());
}

bool KeyExchange::generate() {
  reset();
  EVP_PKEY_CTX* kctx = EVP_PKEY_CTX_new_id(EVP_PKEY_X25519, nullptr);
  if (!kctx) return false;
  EVP_PKEY* key = nullptr;
  bool ok = (EVP_PKEY_keygen_init(kctx) == 1 && EVP_PKEY_keygen(kctx, &key) == 1);
  EVP_PKEY_CTX_free(kctx);
  if (!ok || !key) {
    if (key) EVP_PKEY_free(key);
    return false;
  }
  size_t pubLen = pub_.size();
  if (EVP_PKEY_get_raw_public_key(key, pub_.data(), &pubLen) != 1 || pubLen != kPubKeyLen) {
    EVP_PKEY_free(key);
    return false;
  }
  pkey_ = key;
  return true;
}

std::string KeyExchange::publicKeyHex() const {
  return toHex(pub_.data(), pub_.size());
}

bool KeyExchange::deriveSessionKeys(const std::string& peerPubHex, bool isClient,
                                    std::array<uint8_t, kKeyLen>& txKey,
                                    std::array<uint8_t, kKeyLen>& rxKey) const {
  if (!pkey_) return false;
  std::vector<uint8_t> peerBytes;
  if (!fromHex(peerPubHex, peerBytes) || peerBytes.size() != kPubKeyLen) return false;

  EVP_PKEY* peerKey = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr,
                                                  peerBytes.data(), peerBytes.size());
  if (!peerKey) return false;

  EVP_PKEY_CTX* dctx = EVP_PKEY_CTX_new(static_cast<EVP_PKEY*>(pkey_), nullptr);
  if (!dctx) {
    EVP_PKEY_free(peerKey);
    return false;
  }

  uint8_t secret[32];
  size_t secretLen = sizeof(secret);
  bool ok = (EVP_PKEY_derive_init(dctx) == 1 &&
             EVP_PKEY_derive_set_peer(dctx, peerKey) == 1 &&
             EVP_PKEY_derive(dctx, secret, &secretLen) == 1 &&
             secretLen == sizeof(secret));
  EVP_PKEY_CTX_free(dctx);
  EVP_PKEY_free(peerKey);
  if (!ok) {
    vichaos_secure_zeroize(secret, sizeof(secret));
    return false;
  }

  // Deterministic salt = clientPub || serverPub
  uint8_t salt[kPubKeyLen * 2];
  if (isClient) {
    std::memcpy(salt, pub_.data(), kPubKeyLen);
    std::memcpy(salt + kPubKeyLen, peerBytes.data(), kPubKeyLen);
  } else {
    std::memcpy(salt, peerBytes.data(), kPubKeyLen);
    std::memcpy(salt + kPubKeyLen, pub_.data(), kPubKeyLen);
  }

  std::array<uint8_t, kKeyLen> c2s{};
  std::array<uint8_t, kKeyLen> s2c{};
  ok = hkdfSha256(salt, sizeof(salt), secret, secretLen, "tictactoe-vichaos-v3-c2s", c2s.data()) &&
       hkdfSha256(salt, sizeof(salt), secret, secretLen, "tictactoe-vichaos-v3-s2c", s2c.data());
  vichaos_secure_zeroize(secret, sizeof(secret));

  if (!ok) {
    vichaos_secure_zeroize(c2s.data(), c2s.size());
    vichaos_secure_zeroize(s2c.data(), s2c.size());
    return false;
  }

  if (isClient) {
    txKey = c2s;
    rxKey = s2c;
  } else {
    txKey = s2c;
    rxKey = c2s;
  }
  vichaos_secure_zeroize(c2s.data(), c2s.size());
  vichaos_secure_zeroize(s2c.data(), s2c.size());
  return true;
}

bool KeyExchange::derivePeerKey(const std::string& peerPubHex,
                                std::array<uint8_t, kKeyLen>& sharedKey) const {
  if (!pkey_) return false;
  std::vector<uint8_t> peerBytes;
  if (!fromHex(peerPubHex, peerBytes) || peerBytes.size() != kPubKeyLen) return false;

  EVP_PKEY* peerKey = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr,
                                                  peerBytes.data(), peerBytes.size());
  if (!peerKey) return false;

  EVP_PKEY_CTX* dctx = EVP_PKEY_CTX_new(static_cast<EVP_PKEY*>(pkey_), nullptr);
  if (!dctx) {
    EVP_PKEY_free(peerKey);
    return false;
  }

  uint8_t secret[32];
  size_t secretLen = sizeof(secret);
  bool ok = (EVP_PKEY_derive_init(dctx) == 1 &&
             EVP_PKEY_derive_set_peer(dctx, peerKey) == 1 &&
             EVP_PKEY_derive(dctx, secret, &secretLen) == 1 &&
             secretLen == sizeof(secret));
  EVP_PKEY_CTX_free(dctx);
  EVP_PKEY_free(peerKey);
  if (!ok) {
    vichaos_secure_zeroize(secret, sizeof(secret));
    return false;
  }

  // Order-independent salt = min(pubA, pubB) || max(pubA, pubB)
  uint8_t salt[kPubKeyLen * 2];
  const bool pubFirst = std::memcmp(pub_.data(), peerBytes.data(), kPubKeyLen) <= 0;
  if (pubFirst) {
    std::memcpy(salt, pub_.data(), kPubKeyLen);
    std::memcpy(salt + kPubKeyLen, peerBytes.data(), kPubKeyLen);
  } else {
    std::memcpy(salt, peerBytes.data(), kPubKeyLen);
    std::memcpy(salt + kPubKeyLen, pub_.data(), kPubKeyLen);
  }

  ok = hkdfSha256(salt, sizeof(salt), secret, secretLen, "tictactoe-vichaos-v3-e2e-chat",
                  sharedKey.data());
  vichaos_secure_zeroize(secret, sizeof(secret));
  return ok;
}

// ---------------------------------------------------------------------------
// Channel (ViChaos v3 AES-256-GCM AEAD + sequence AAD)
// ---------------------------------------------------------------------------
Channel::~Channel() { reset(); }

void Channel::setKeys(const std::array<uint8_t, kKeyLen>& txKey,
                      const std::array<uint8_t, kKeyLen>& rxKey) {
  txKey_ = txKey;
  rxKey_ = rxKey;
  txSeq_ = 0;
  rxSeq_ = 0;
  ready_ = true;
}

void Channel::reset() {
  vichaos_secure_zeroize(txKey_.data(), txKey_.size());
  vichaos_secure_zeroize(rxKey_.data(), rxKey_.size());
  txSeq_ = 0;
  rxSeq_ = 0;
  ready_ = false;
}

bool Channel::encryptFrame(const std::string& plaintext, std::string& outHex) {
  if (!ready_) return false;
  uint8_t iv[VICHAOS_IV_SIZE];
  if (RAND_bytes(iv, VICHAOS_IV_SIZE) != 1) return false;

  uint8_t seqBuf[8];
  writeBe64(seqBuf, txSeq_);

  // AAD binds ViChaos magic + version + sequence number + IV
  uint8_t aad[VICHAOS_FORMAT_MAGIC_LEN + 1 + 8 + VICHAOS_IV_SIZE];
  std::memcpy(aad, VICHAOS_FORMAT_MAGIC, VICHAOS_FORMAT_MAGIC_LEN);
  aad[VICHAOS_FORMAT_MAGIC_LEN] = VICHAOS_PAYLOAD_VERSION;
  std::memcpy(aad + VICHAOS_FORMAT_MAGIC_LEN + 1, seqBuf, 8);
  std::memcpy(aad + VICHAOS_FORMAT_MAGIC_LEN + 1 + 8, iv, VICHAOS_IV_SIZE);

  std::vector<uint8_t> frame(8 + VICHAOS_IV_SIZE + plaintext.size() + VICHAOS_TAG_SIZE);
  std::memcpy(frame.data(), seqBuf, 8);
  std::memcpy(frame.data() + 8, iv, VICHAOS_IV_SIZE);

  uint8_t* ct = frame.data() + 8 + VICHAOS_IV_SIZE;
  uint8_t* tag = ct + plaintext.size();

  const vichaos_result_t r = vichaos_cipher_encrypt(
      txKey_.data(), iv,
      reinterpret_cast<const uint8_t*>(plaintext.data()), plaintext.size(),
      aad, sizeof(aad), ct, tag);
  if (r != VICHAOS_SUCCESS) return false;

  ++txSeq_;
  outHex = toHex(frame.data(), frame.size());
  return true;
}

bool Channel::decryptFrame(const std::string& inHex, std::string& outPlaintext) {
  if (!ready_) return false;
  std::vector<uint8_t> frame;
  if (!fromHex(inHex, frame)) return false;
  constexpr size_t kMinLen = 8 + VICHAOS_IV_SIZE + VICHAOS_TAG_SIZE;
  if (frame.size() < kMinLen) return false;

  const uint8_t* seqBuf = frame.data();
  const uint64_t seq = readBe64(seqBuf);
  if (seq != rxSeq_) return false;  // anti-replay / strict ordering

  const uint8_t* iv = frame.data() + 8;
  const uint8_t* ct = frame.data() + 8 + VICHAOS_IV_SIZE;
  const size_t ctLen = frame.size() - kMinLen;
  const uint8_t* tag = ct + ctLen;

  uint8_t aad[VICHAOS_FORMAT_MAGIC_LEN + 1 + 8 + VICHAOS_IV_SIZE];
  std::memcpy(aad, VICHAOS_FORMAT_MAGIC, VICHAOS_FORMAT_MAGIC_LEN);
  aad[VICHAOS_FORMAT_MAGIC_LEN] = VICHAOS_PAYLOAD_VERSION;
  std::memcpy(aad + VICHAOS_FORMAT_MAGIC_LEN + 1, seqBuf, 8);
  std::memcpy(aad + VICHAOS_FORMAT_MAGIC_LEN + 1 + 8, iv, VICHAOS_IV_SIZE);

  std::string pt(ctLen, '\0');
  const vichaos_result_t r = vichaos_cipher_decrypt(
      rxKey_.data(), iv, ct, ctLen, aad, sizeof(aad), tag,
      ctLen > 0 ? reinterpret_cast<uint8_t*>(&pt[0]) : nullptr);
  if (r != VICHAOS_SUCCESS) return false;

  ++rxSeq_;
  outPlaintext = std::move(pt);
  return true;
}

// ---------------------------------------------------------------------------
// Peer-to-peer E2E single-shot encryption (ViChaos AES-256-GCM)
// ---------------------------------------------------------------------------
bool encryptWithKey(const std::array<uint8_t, kKeyLen>& key,
                    const std::string& aad,
                    const std::string& plaintext,
                    std::string& outHex) {
  uint8_t iv[VICHAOS_IV_SIZE];
  if (RAND_bytes(iv, VICHAOS_IV_SIZE) != 1) return false;

  std::vector<uint8_t> aadBuf;
  aadBuf.reserve(VICHAOS_FORMAT_MAGIC_LEN + 1 + VICHAOS_IV_SIZE + aad.size());
  aadBuf.insert(aadBuf.end(), VICHAOS_FORMAT_MAGIC,
                VICHAOS_FORMAT_MAGIC + VICHAOS_FORMAT_MAGIC_LEN);
  aadBuf.push_back(VICHAOS_PAYLOAD_VERSION);
  aadBuf.insert(aadBuf.end(), iv, iv + VICHAOS_IV_SIZE);
  aadBuf.insert(aadBuf.end(), aad.begin(), aad.end());

  std::vector<uint8_t> blob(VICHAOS_IV_SIZE + plaintext.size() + VICHAOS_TAG_SIZE);
  std::memcpy(blob.data(), iv, VICHAOS_IV_SIZE);
  uint8_t* ct = blob.data() + VICHAOS_IV_SIZE;
  uint8_t* tag = ct + plaintext.size();

  const vichaos_result_t r = vichaos_cipher_encrypt(
      key.data(), iv,
      reinterpret_cast<const uint8_t*>(plaintext.data()), plaintext.size(),
      aadBuf.data(), aadBuf.size(), ct, tag);
  if (r != VICHAOS_SUCCESS) return false;

  outHex = toHex(blob.data(), blob.size());
  return true;
}

bool decryptWithKey(const std::array<uint8_t, kKeyLen>& key,
                    const std::string& aad,
                    const std::string& inHex,
                    std::string& outPlaintext) {
  std::vector<uint8_t> blob;
  if (!fromHex(inHex, blob)) return false;
  constexpr size_t kMinLen = VICHAOS_IV_SIZE + VICHAOS_TAG_SIZE;
  if (blob.size() < kMinLen) return false;

  const uint8_t* iv = blob.data();
  const uint8_t* ct = blob.data() + VICHAOS_IV_SIZE;
  const size_t ctLen = blob.size() - kMinLen;
  const uint8_t* tag = ct + ctLen;

  std::vector<uint8_t> aadBuf;
  aadBuf.reserve(VICHAOS_FORMAT_MAGIC_LEN + 1 + VICHAOS_IV_SIZE + aad.size());
  aadBuf.insert(aadBuf.end(), VICHAOS_FORMAT_MAGIC,
                VICHAOS_FORMAT_MAGIC + VICHAOS_FORMAT_MAGIC_LEN);
  aadBuf.push_back(VICHAOS_PAYLOAD_VERSION);
  aadBuf.insert(aadBuf.end(), iv, iv + VICHAOS_IV_SIZE);
  aadBuf.insert(aadBuf.end(), aad.begin(), aad.end());

  std::string pt(ctLen, '\0');
  const vichaos_result_t r = vichaos_cipher_decrypt(
      key.data(), iv, ct, ctLen, aadBuf.data(), aadBuf.size(), tag,
      ctLen > 0 ? reinterpret_cast<uint8_t*>(&pt[0]) : nullptr);
  if (r != VICHAOS_SUCCESS) return false;

  outPlaintext = std::move(pt);
  return true;
}

// ---------------------------------------------------------------------------
// Local config encryption (ViChaos v3 PBKDF2-HMAC-SHA256 + AES-256-GCM)
// ---------------------------------------------------------------------------
bool encryptLocalData(const std::string& plaintext, std::vector<uint8_t>& outBlob) {
  std::string pass = deriveLocalPassphrase();
  vichaos_options_t opts;
  vichaos_options_init(&opts);
  opts.kdf_iter = VICHAOS_MIN_KDF_ITER;  // 100,000 PBKDF2-HMAC-SHA256 iterations (fast & OWASP-safe)

  uint8_t* enc = nullptr;
  size_t encLen = 0;
  const vichaos_result_t r = vichaos_encrypt(
      reinterpret_cast<const uint8_t*>(plaintext.data()), plaintext.size(),
      pass.data(), pass.size(), &opts, &enc, &encLen);
  vichaos_secure_zeroize(&pass[0], pass.size());
  if (r != VICHAOS_SUCCESS || !enc) return false;

  outBlob.assign(enc, enc + encLen);
  vichaos_secure_free(enc, encLen);
  return true;
}

bool decryptLocalData(const std::vector<uint8_t>& blob, std::string& outPlaintext) {
  if (blob.size() < VICHAOS_OVERHEAD) return false;
  std::string pass = deriveLocalPassphrase();
  vichaos_options_t opts;
  vichaos_options_init(&opts);
  opts.kdf_iter = VICHAOS_MIN_KDF_ITER;

  uint8_t* dec = nullptr;
  size_t decLen = 0;
  const vichaos_result_t r = vichaos_decrypt(
      blob.data(), blob.size(), pass.data(), pass.size(), &opts, &dec, &decLen);
  vichaos_secure_zeroize(&pass[0], pass.size());
  if (r != VICHAOS_SUCCESS) return false;

  if (dec && decLen > 0) {
    outPlaintext.assign(reinterpret_cast<const char*>(dec), decLen);
    vichaos_secure_free(dec, decLen);
  } else {
    outPlaintext.clear();
    if (dec) vichaos_free(dec);
  }
  return true;
}

}  // namespace sec
