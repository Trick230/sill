#include "platform/crypto.h"

#include <cryptohi.h>
#include <dlfcn.h>
#include <glib.h>
#include <keyhi.h>
#include <nss.h>
#include <pk11pub.h>
#include <secoid.h>
#include <sys/random.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <mutex>

#include "platform/linux/crypto_seam.h"

namespace sill {
namespace crypto_seam {

std::string (*data_key_fn)() = nullptr;

}  // namespace crypto_seam

namespace {

constexpr size_t kHashSize = 32;
constexpr size_t kKeySize = 32;
constexpr size_t kNonceSize = 12;
constexpr size_t kTagSize = 16;
constexpr unsigned char kVersion = 1;
constexpr size_t kMost = 1 << 30;

bool InitNss() {
  static std::once_flag once;
  static bool ok = false;
  std::call_once(once, [] { ok = NSS_NoDB_Init(nullptr) == SECSuccess; });
  return ok;
}

const unsigned char* Bytes(std::string_view data) {
  return reinterpret_cast<const unsigned char*>(data.data());
}

void Wipe(std::string& text) {
  explicit_bzero(text.data(), text.size());
  text.clear();
}

// The libsecret ABI that is used, declared by hand: the sysroot has no headers for it.
struct SecretSchemaAttribute {
  const char* name;
  int type;  // 0: string
};

struct SecretSchema {
  const char* name;
  int flags;
  SecretSchemaAttribute attributes[32];
  int reserved;
  void* reserved1;
  void* reserved2;
  void* reserved3;
  void* reserved4;
  void* reserved5;
  void* reserved6;
  void* reserved7;
};

using LookupFn = char* (*)(const SecretSchema*, void*, GError**, ...);
using StoreFn = gboolean (*)(const SecretSchema*, const char*, const char*, const char*, void*,
                             GError**, ...);
using FreeFn = void (*)(char*);

struct Secret {
  LookupFn lookup = nullptr;
  StoreFn store = nullptr;
  FreeFn free_password = nullptr;
};

const Secret& SecretService() {
  static Secret secret;
  static std::once_flag once;
  std::call_once(once, [] {
    void* lib = dlopen("libsecret-1.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return;
    Secret found;
    found.lookup = reinterpret_cast<LookupFn>(dlsym(lib, "secret_password_lookup_sync"));
    found.store = reinterpret_cast<StoreFn>(dlsym(lib, "secret_password_store_sync"));
    found.free_password = reinterpret_cast<FreeFn>(dlsym(lib, "secret_password_free"));
    if (found.lookup && found.store && found.free_password) secret = found;
  });
  return secret;
}

constexpr char kHex[] = "0123456789abcdef";

std::string ToHex(std::string_view data) {
  std::string out;
  for (char ch : data) {
    const auto c = static_cast<unsigned char>(ch);
    out += kHex[c >> 4];
    out += kHex[c & 15];
  }
  return out;
}

int HexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

std::string FromHex(std::string_view text) {
  std::string out;
  if (text.size() % 2) return {};
  for (size_t i = 0; i < text.size(); i += 2) {
    const int high = HexValue(text[i]);
    const int low = HexValue(text[i + 1]);
    if (high < 0 || low < 0) return {};
    out += static_cast<char>(high << 4 | low);
  }
  return out;
}

// The data key in the Secret Service: made on first use, empty when there is no keyring.
std::string KeyFromKeyring() {
  const Secret& secret = SecretService();
  if (!secret.lookup) return {};
  static const SecretSchema schema{
      "app.sill.DataKey", 0, {{"purpose", 0}}, 0, {}, {}, {}, {}, {}, {}, {}};
  GError* error = nullptr;
  char* stored = secret.lookup(&schema, nullptr, &error, "purpose", "data-key", nullptr);
  if (error) g_error_free(error);
  if (stored) {
    std::string hex(stored);
    secret.free_password(stored);
    std::string key = FromHex(hex);
    Wipe(hex);
    if (key.size() == kKeySize) return key;
    Wipe(key);
    return {};  // Something else is there: leave it alone.
  }
  std::string key = RandomBytes(kKeySize);
  if (key.size() != kKeySize) return {};
  std::string hex = ToHex(key);
  error = nullptr;
  const gboolean saved = secret.store(&schema, "default", "Sill data key", hex.c_str(), nullptr,
                                      &error, "purpose", "data-key", nullptr);
  if (error) g_error_free(error);
  Wipe(hex);
  if (!saved) Wipe(key);
  return key;
}

std::string DataKey() {
  if (crypto_seam::data_key_fn) return crypto_seam::data_key_fn();
  static std::mutex mutex;
  static std::string cached;
  std::lock_guard lock(mutex);
  if (cached.empty()) cached = KeyFromKeyring();
  return cached;
}

// AES-256-GCM: the output of encrypting has the tag at the end, as decrypting wants it.
std::optional<std::string> Gcm(bool encrypt, std::string_view key, std::string_view nonce,
                               std::string_view in) {
  if (key.size() != kKeySize || nonce.size() != kNonceSize || in.size() > kMost || !InitNss()) {
    return std::nullopt;
  }
  PK11SlotInfo* slot = PK11_GetInternalSlot();
  if (!slot) return std::nullopt;
  SECItem key_item{siBuffer, const_cast<unsigned char*>(Bytes(key)),
                   static_cast<unsigned int>(key.size())};
  PK11SymKey* sym = PK11_ImportSymKey(slot, CKM_AES_GCM, PK11_OriginUnwrap,
                                      encrypt ? CKA_ENCRYPT : CKA_DECRYPT, &key_item, nullptr);
  PK11_FreeSlot(slot);
  if (!sym) return std::nullopt;
  CK_GCM_PARAMS_V3 gcm{const_cast<unsigned char*>(Bytes(nonce)),
                       kNonceSize,
                       kNonceSize * 8,
                       nullptr,
                       0,
                       kTagSize * 8};
  SECItem param{siBuffer, reinterpret_cast<unsigned char*>(&gcm), sizeof(gcm)};
  std::string out(in.size() + (encrypt ? kTagSize : 0), '\0');
  unsigned int length = 0;
  unsigned char* buffer = reinterpret_cast<unsigned char*>(out.data());
  const unsigned int max = static_cast<unsigned int>(out.size());
  const SECStatus status = encrypt ? PK11_Encrypt(sym, CKM_AES_GCM, &param, buffer, &length, max,
                                                  Bytes(in), static_cast<unsigned int>(in.size()))
                                   : PK11_Decrypt(sym, CKM_AES_GCM, &param, buffer, &length, max,
                                                  Bytes(in), static_cast<unsigned int>(in.size()));
  PK11_FreeSymKey(sym);
  if (status != SECSuccess || length > out.size()) {
    Wipe(out);
    return std::nullopt;
  }
  out.resize(length);
  return out;
}

}  // namespace

std::string Sha256(std::string_view data) {
  if (!InitNss()) return {};
  PK11Context* context = PK11_CreateDigestContext(SEC_OID_SHA256);
  if (!context) return {};
  unsigned char out[kHashSize];
  unsigned int length = 0;
  bool ok = PK11_DigestBegin(context) == SECSuccess;
  while (ok && !data.empty()) {
    const size_t size = std::min(data.size(), kMost);
    ok = PK11_DigestOp(context, Bytes(data), static_cast<unsigned int>(size)) == SECSuccess;
    data.remove_prefix(size);
  }
  ok =
      ok && PK11_DigestFinal(context, out, &length, kHashSize) == SECSuccess && length == kHashSize;
  PK11_DestroyContext(context, PR_TRUE);
  return ok ? std::string(reinterpret_cast<const char*>(out), kHashSize) : std::string();
}

bool IsSigned(std::string_view key, std::string_view signature, std::string_view first,
              std::string_view second) {
  if (key.size() > kMost || signature.size() > kMost || !InitNss()) return false;
  SECItem der{siBuffer, const_cast<unsigned char*>(Bytes(key)),
              static_cast<unsigned int>(key.size())};
  CERTSubjectPublicKeyInfo* info = SECKEY_DecodeDERSubjectPublicKeyInfo(&der);
  if (!info) return false;
  SECKEYPublicKey* public_key = SECKEY_ExtractPublicKey(info);
  SECKEY_DestroySubjectPublicKeyInfo(info);
  if (!public_key) return false;
  bool ok = false;
  if (public_key->keyType == rsaKey) {
    SECItem sig{siBuffer, const_cast<unsigned char*>(Bytes(signature)),
                static_cast<unsigned int>(signature.size())};
    VFYContext* context =
        VFY_CreateContext(public_key, &sig, SEC_OID_PKCS1_SHA256_WITH_RSA_ENCRYPTION, nullptr);
    if (context) {
      ok = true;
      for (std::string_view part : {first, second}) {
        while (ok && !part.empty()) {
          const size_t size = std::min(part.size(), kMost);
          ok = VFY_Update(context, Bytes(part), static_cast<unsigned int>(size)) == SECSuccess;
          part.remove_prefix(size);
        }
      }
      ok = ok && VFY_End(context) == SECSuccess;
      VFY_DestroyContext(context, PR_TRUE);
    }
  }
  SECKEY_DestroyPublicKey(public_key);
  return ok;
}

std::string RandomBytes(size_t count) {
  std::string out(count, '\0');
  size_t done = 0;
  while (done < count) {
    const ssize_t got = getrandom(out.data() + done, count - done, 0);
    if (got < 0) {
      if (errno == EINTR) continue;
      return {};
    }
    done += static_cast<size_t>(got);
  }
  return out;
}

// Blob: version byte, nonce, then the ciphertext with its tag.
std::optional<std::string> Protect(std::string_view data) {
  std::string key = DataKey();
  const std::string nonce = RandomBytes(kNonceSize);
  std::optional<std::string> sealed;
  if (nonce.size() == kNonceSize) sealed = Gcm(true, key, nonce, data);
  Wipe(key);
  if (!sealed) return std::nullopt;
  std::string blob;
  blob += static_cast<char>(kVersion);
  blob += nonce;
  blob += *sealed;
  return blob;
}

std::optional<std::string> Unprotect(std::string_view data) {
  if (data.size() < 1 + kNonceSize + kTagSize || static_cast<unsigned char>(data[0]) != kVersion) {
    return std::nullopt;
  }
  std::string key = DataKey();
  auto plain = Gcm(false, key, data.substr(1, kNonceSize), data.substr(1 + kNonceSize));
  Wipe(key);
  return plain;
}

}  // namespace sill
