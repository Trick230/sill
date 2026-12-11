#include "platform/crypto.h"

#include <cryptohi.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <glib.h>
#include <keyhi.h>
#include <nss.h>
#include <pk11pub.h>
#include <secoid.h>
#include <sys/file.h>
#include <sys/random.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include "core/base64.h"
#include "platform/linux/crypto_seam.h"

namespace sill {
namespace {

constexpr size_t kHashSize = 32;
constexpr size_t kKeySize = 32;
constexpr size_t kIdSize = 8;
constexpr size_t kNonceSize = 12;
constexpr size_t kTagSize = 16;
constexpr size_t kMost = 1 << 30;
constexpr std::string_view kMagic = "SLK1";
constexpr size_t kAadSize = 4 + kIdSize;
constexpr auto kBound = std::chrono::seconds(60);
// One deadline for a whole key fetch, set where the fetch starts.
std::chrono::steady_clock::time_point g_deadline;

bool InitNss() {
  static std::once_flag once;
  static bool ok = false;
  // Only a context: Chromium may run its own NSS init later. The context stays open for good.
  std::call_once(once, [] {
    ok = NSS_InitContext("", "", "", "", nullptr,
                         NSS_INIT_READONLY | NSS_INIT_NOCERTDB | NSS_INIT_NOMODDB |
                             NSS_INIT_FORCEOPEN | NSS_INIT_NOROOTINIT | NSS_INIT_OPTIMIZESPACE |
                             NSS_INIT_PK11RELOAD) != nullptr;
  });
  return ok;
}

const unsigned char* Bytes(std::string_view data) {
  return reinterpret_cast<const unsigned char*>(data.data());
}

void Wipe(std::string& text) {
  explicit_bzero(text.data(), text.size());
  text.clear();
}

void WipeAll(std::vector<std::string>& keys) {
  for (auto& key : keys) Wipe(key);
  keys.clear();
}

// The libsecret and GLib ABI that is used, declared by hand: the sysroot has no headers for it.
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

constexpr int kSearchAll = 1 << 1;  // SECRET_SEARCH_ALL; never SECRET_SEARCH_UNLOCK

struct Libs {
  bool ok = false;
  GList* (*search)(const SecretSchema*, GHashTable*, int, void*, GError**) = nullptr;
  gboolean (*store)(const SecretSchema*, GHashTable*, const char*, const char*, const char*, void*,
                    GError**) = nullptr;
  void* (*retrieve)(void*, void*, GError**) = nullptr;
  const char* (*text)(void*) = nullptr;
  void (*value_unref)(void*) = nullptr;
  gboolean (*locked)(void*) = nullptr;
  size_t (*item_type)() = nullptr;
  gboolean (*is_a)(void*, size_t) = nullptr;
  void* (*cancellable_new)() = nullptr;
  void (*cancel)(void*) = nullptr;
  void (*unref)(void*) = nullptr;
};

template <class Fn>
void Load(void* lib, const char* name, Fn& fn) {
  fn = reinterpret_cast<Fn>(dlsym(lib, name));
}

const Libs& SecretLibs() {
  static Libs libs;
  static std::once_flag once;
  std::call_once(once, [] {
    void* secret = dlopen("libsecret-1.so.0", RTLD_NOW | RTLD_LOCAL);
    void* object = dlopen("libgobject-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
    void* gio = dlopen("libgio-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!secret || !object || !gio) return;
    Libs found;
    Load(secret, "secret_password_searchv_sync", found.search);
    Load(secret, "secret_password_storev_sync", found.store);
    Load(secret, "secret_retrievable_retrieve_secret_sync", found.retrieve);
    Load(secret, "secret_value_get_text", found.text);
    Load(secret, "secret_value_unref", found.value_unref);
    Load(secret, "secret_item_get_locked", found.locked);
    Load(secret, "secret_item_get_type", found.item_type);
    Load(object, "g_type_check_instance_is_a", found.is_a);
    Load(object, "g_object_unref", found.unref);
    Load(gio, "g_cancellable_new", found.cancellable_new);
    Load(gio, "g_cancellable_cancel", found.cancel);
    // searchv needs libsecret 0.19; a missing symbol means no keyring use at all.
    if (found.search && found.store && found.retrieve && found.text && found.value_unref &&
        found.locked && found.item_type && found.is_a && found.unref && found.cancellable_new &&
        found.cancel) {
      found.ok = true;
      libs = found;
    }
  });
  return libs;
}

const SecretSchema& Schema() {
  static const SecretSchema schema{
      "app.sill.DataKey", 0, {{"version", 0}, {"id", 0}}, 0, {}, {}, {}, {}, {}, {}, {}};
  return schema;
}

GHashTable* Attributes(const char* id) {
  GHashTable* table = g_hash_table_new(g_str_hash, g_str_equal);
  g_hash_table_insert(table, const_cast<char*>("version"), const_cast<char*>("1"));
  if (id) g_hash_table_insert(table, const_cast<char*>("id"), const_cast<char*>(id));
  return table;
}

// Runs the call with a cancellable that a watcher cancels after a bounded wait.
template <class Fn>
void Bounded(const Libs& libs, Fn&& fn) {
  void* cancellable = libs.cancellable_new();
  std::mutex mutex;
  std::condition_variable wake;
  bool done = false;
  std::thread watcher([&] {
    std::unique_lock lock(mutex);
    if (!wake.wait_until(lock, g_deadline, [&] { return done; })) libs.cancel(cancellable);
  });
  fn(cancellable);
  {
    std::lock_guard lock(mutex);
    done = true;
  }
  wake.notify_all();
  watcher.join();
  libs.unref(cancellable);
}

bool SecretSearch(std::vector<crypto_seam::KeyItem>* items) {
  const Libs& libs = SecretLibs();
  if (!libs.ok) return false;
  GHashTable* attributes = Attributes(nullptr);
  bool ok = true;
  Bounded(libs, [&](void* cancellable) {
    GError* error = nullptr;
    GList* list = libs.search(&Schema(), attributes, kSearchAll, cancellable, &error);
    if (error) {
      g_error_free(error);
      ok = false;
    }
    for (GList* node = list; ok && node; node = node->next) {
      crypto_seam::KeyItem item;
      if (libs.is_a(node->data, libs.item_type()) && libs.locked(node->data)) {
        item.locked = true;
        items->push_back(item);
        continue;
      }
      void* value = libs.retrieve(node->data, cancellable, &error);
      if (error) {
        g_error_free(error);
        ok = false;
        break;
      }
      if (!value) {
        item.locked = true;  // no secret without unlocking: same as locked
      } else {
        const char* text = libs.text(value);
        if (text) item.key_b64 = text;
        libs.value_unref(value);  // wipes it
      }
      items->push_back(std::move(item));
    }
    g_list_free_full(list, libs.unref);
  });
  g_hash_table_unref(attributes);
  return ok;
}

// Items with equal attributes are replaced, so the key id is one: a hidden old key is never hit.
bool SecretStore(std::string_view key_b64, std::string_view id_hex) {
  const Libs& libs = SecretLibs();
  if (!libs.ok) return false;
  const std::string id(id_hex);
  GHashTable* attributes = Attributes(id.c_str());
  std::string text(key_b64);
  bool ok = false;
  Bounded(libs, [&](void* cancellable) {
    GError* error = nullptr;
    ok = libs.store(&Schema(), attributes, "default", "Sill data key", text.c_str(), cancellable,
                    &error) != 0;
    if (error) {
      g_error_free(error);
      ok = false;
    }
  });
  Wipe(text);
  g_hash_table_unref(attributes);
  return ok;
}

int g_lock_fd = -1;

bool LockKeys() {
  const char* dir = std::getenv("XDG_RUNTIME_DIR");
  if (!dir || !*dir) return false;
  const std::string path = std::string(dir) + "/sill-datakey.lock";
  const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0) return false;
  const auto end = g_deadline;
  while (true) {
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
      g_lock_fd = fd;
      return true;
    }
    if ((errno != EWOULDBLOCK && errno != EINTR) || std::chrono::steady_clock::now() >= end) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  close(fd);
  return false;
}

void UnlockKeys() {
  if (g_lock_fd < 0) return;
  flock(g_lock_fd, LOCK_UN);
  close(g_lock_fd);
  g_lock_fd = -1;
}

std::mutex g_key_mutex;
std::string g_cached_key;         // the key to protect with
std::vector<std::string> g_keys;  // every key of the last successful search
bool g_searched = false;          // g_keys is from a search
bool g_created = false;           // this process made a key after that search

void ForgetKeys() {
  Wipe(g_cached_key);
  WipeAll(g_keys);
  g_searched = false;
  g_created = false;
}

// The keys of all items. False (and nothing kept) when the keyring errs, an item is locked or
// something other than a 32-byte key is stored: then nothing is made or overwritten.
bool CollectKeys(std::vector<std::string>* keys) {
  std::vector<crypto_seam::KeyItem> items;
  bool ok = crypto_seam::search_keys(&items);
  for (auto& item : items) {
    if (ok && item.locked) ok = false;
    if (ok) {
      std::wstring wide(item.key_b64.begin(), item.key_b64.end());
      auto decoded = DecodeBase64(wide);
      explicit_bzero(wide.data(), wide.size() * sizeof(wchar_t));
      if (decoded && decoded->size() == kKeySize) {
        keys->push_back(*decoded);
      } else {
        ok = false;
      }
      if (decoded) Wipe(*decoded);
    }
    Wipe(item.key_b64);
  }
  if (!ok) WipeAll(*keys);
  return ok;
}

std::string KeyId(std::string_view key) {
  std::string input = "sill-key-id";
  input += key;
  std::string id = Sha256(input).substr(0, kIdSize);
  Wipe(input);
  return id;
}

std::string ToHex(std::string_view data) {
  std::string out;
  for (char ch : data) {
    out += "0123456789abcdef"[static_cast<unsigned char>(ch) >> 4];
    out += "0123456789abcdef"[static_cast<unsigned char>(ch) & 15];
  }
  return out;
}

// The one key to protect with: found, or made once under the cross-process lock. The whole fetch
// has one deadline.
std::string KeyToProtect() {
  std::lock_guard guard(g_key_mutex);
  if (!g_cached_key.empty()) return g_cached_key;
  g_deadline = std::chrono::steady_clock::now() + kBound;
  std::vector<std::string> keys;
  if (!CollectKeys(&keys) || keys.size() > 1) {
    WipeAll(keys);
    return {};
  }
  if (keys.empty()) {
    if (!crypto_seam::lock_keys()) return {};
    // Look again under the lock: another process may have made it meanwhile.
    bool ok = CollectKeys(&keys) && keys.size() <= 1;
    if (ok && keys.empty()) {
      std::string fresh = RandomBytes(kKeySize);
      std::string text = ToBase64(fresh);
      ok = fresh.size() == kKeySize && crypto_seam::store_key(text, ToHex(KeyId(fresh)));
      Wipe(text);
      Wipe(fresh);
      g_created = true;
      ok = ok && CollectKeys(&keys) && keys.size() == 1;
    }
    crypto_seam::unlock_keys();
    if (!ok) {
      WipeAll(keys);
      return {};
    }
  }
  g_cached_key = keys[0];
  WipeAll(keys);
  return g_cached_key;
}

// The key with this id, if the keyring has it. Never makes one. The keyring is searched once per
// process, and again only after this process made a key.
std::string KeyForId(std::string_view id) {
  std::lock_guard guard(g_key_mutex);
  if (!g_cached_key.empty() && KeyId(g_cached_key) == id) return g_cached_key;
  for (const auto& key : g_keys) {
    if (KeyId(key) == id) return key;
  }
  if (g_searched && !g_created) return {};
  g_deadline = std::chrono::steady_clock::now() + kBound;
  std::vector<std::string> keys;
  if (!CollectKeys(&keys)) return {};
  WipeAll(g_keys);
  g_keys = keys;
  g_searched = true;
  g_created = false;
  std::string found;
  for (const auto& key : keys) {
    if (KeyId(key) == id) found = key;
  }
  WipeAll(keys);
  return found;
}

// AES-256-GCM: the output of encrypting has the tag at the end, as decrypting wants it.
std::optional<std::string> Gcm(bool encrypt, std::string_view key, std::string_view nonce,
                               std::string_view aad, std::string_view in) {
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
  // The NSS layout, not CK_GCM_PARAMS_V3: older softoken rejects V3.
  CK_NSS_GCM_PARAMS gcm{const_cast<unsigned char*>(Bytes(nonce)), kNonceSize,
                        const_cast<unsigned char*>(Bytes(aad)), aad.size(), kTagSize * 8};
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

namespace crypto_seam {

bool (*search_keys)(std::vector<KeyItem>* items) = SecretSearch;
bool (*store_key)(std::string_view key_b64, std::string_view id_hex) = SecretStore;
bool (*lock_keys)() = LockKeys;
void (*unlock_keys)() = UnlockKeys;

void ResetKeyCache() {
  std::lock_guard guard(g_key_mutex);
  ForgetKeys();
}

}  // namespace crypto_seam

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
      ok = VFY_Begin(context) == SECSuccess;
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

// Blob: magic, key id, nonce, then the ciphertext with its tag; magic and id are authenticated.
std::optional<std::string> Protect(std::string_view data) {
  std::string key = KeyToProtect();
  if (key.empty()) return std::nullopt;
  std::string header(kMagic);
  header += KeyId(key);
  const std::string nonce = RandomBytes(kNonceSize);
  std::optional<std::string> sealed;
  if (nonce.size() == kNonceSize && header.size() == kAadSize) {
    sealed = Gcm(true, key, nonce, header, data);
  }
  Wipe(key);
  if (!sealed) return std::nullopt;
  return header + nonce + *sealed;
}

std::optional<std::string> Unprotect(std::string_view data) {
  if (data.size() < kAadSize + kNonceSize + kTagSize || data.substr(0, kMagic.size()) != kMagic) {
    return std::nullopt;
  }
  std::string key = KeyForId(data.substr(kMagic.size(), kIdSize));
  if (key.empty()) return std::nullopt;
  auto plain = Gcm(false, key, data.substr(kAadSize, kNonceSize), data.substr(0, kAadSize),
                   data.substr(kAadSize + kNonceSize));
  Wipe(key);
  return plain;
}

}  // namespace sill
