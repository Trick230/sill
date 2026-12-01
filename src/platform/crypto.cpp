#include "platform/crypto.h"

#include <windows.h>

#include <bcrypt.h>
#include <dpapi.h>
#include <wincrypt.h>

#include <algorithm>
#include <array>

namespace sill {
namespace {

constexpr ULONG kHashSize = 32;

// BCrypt takes what it only reads as something it might change.
PUCHAR Bytes(std::string_view data) {
  return reinterpret_cast<PUCHAR>(const_cast<char*>(data.data()));
}

std::string Hash(std::string_view first, std::string_view second) {
  std::array<UCHAR, kHashSize> out{};
  BCRYPT_HASH_HANDLE hash = nullptr;
  if (!BCRYPT_SUCCESS(
          BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0))) {
    return {};
  }
  bool ok = true;
  for (std::string_view part : {first, second}) {
    while (ok && !part.empty()) {
      constexpr size_t kMost = 1 << 30;
      const size_t size = std::min(part.size(), kMost);
      ok = BCRYPT_SUCCESS(BCryptHashData(hash, Bytes(part), static_cast<ULONG>(size), 0));
      part.remove_prefix(size);
    }
  }
  ok = ok && BCRYPT_SUCCESS(BCryptFinishHash(hash, out.data(), kHashSize, 0));
  BCryptDestroyHash(hash);
  return ok ? std::string(reinterpret_cast<const char*>(out.data()), out.size()) : std::string();
}

}  // namespace

std::string Sha256(std::string_view data) { return Hash(data, {}); }

bool IsSigned(std::string_view key, std::string_view signature, std::string_view first,
              std::string_view second) {
  CERT_PUBLIC_KEY_INFO* info = nullptr;
  DWORD size = 0;
  if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, Bytes(key),
                           static_cast<DWORD>(key.size()), CRYPT_DECODE_ALLOC_FLAG, nullptr, &info,
                           &size)) {
    return false;
  }
  BCRYPT_KEY_HANDLE handle = nullptr;
  const bool imported =
      CryptImportPublicKeyInfoEx2(X509_ASN_ENCODING, info, 0, nullptr, &handle) != FALSE;
  LocalFree(info);
  if (!imported) return false;
  std::string hash = Hash(first, second);
  BCRYPT_PKCS1_PADDING_INFO padding{BCRYPT_SHA256_ALGORITHM};
  const bool ok =
      hash.size() == kHashSize && BCRYPT_SUCCESS(BCryptVerifySignature(
                                      handle, &padding, Bytes(hash), kHashSize, Bytes(signature),
                                      static_cast<ULONG>(signature.size()), BCRYPT_PAD_PKCS1));
  BCryptDestroyKey(handle);
  return ok;
}

std::string RandomBytes(size_t count) {
  std::string out(count, '\0');
  const bool ok = BCRYPT_SUCCESS(BCryptGenRandom(nullptr, Bytes(out), static_cast<ULONG>(count),
                                                 BCRYPT_USE_SYSTEM_PREFERRED_RNG));
  return ok ? out : std::string();
}

std::optional<std::string> Protect(std::string_view data) {
  DATA_BLOB in{static_cast<DWORD>(data.size()), Bytes(data)};
  DATA_BLOB out{};
  if (!CryptProtectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
    return std::nullopt;
  }
  std::string result(reinterpret_cast<const char*>(out.pbData), out.cbData);
  LocalFree(out.pbData);
  return result;
}

std::optional<std::string> Unprotect(std::string_view data) {
  DATA_BLOB in{static_cast<DWORD>(data.size()), Bytes(data)};
  DATA_BLOB out{};
  if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                          &out)) {
    return std::nullopt;
  }
  std::string result(reinterpret_cast<const char*>(out.pbData), out.cbData);
  SecureZeroMemory(out.pbData, out.cbData);
  LocalFree(out.pbData);
  return result;
}

}  // namespace sill
