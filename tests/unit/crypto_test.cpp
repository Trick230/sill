#include "platform/crypto.h"

#include <string>

#include "test.h"

#ifndef _WIN32
#include "platform/linux/crypto_seam.h"
#endif

using namespace sill;

namespace {

std::string FromHex(std::string_view hex) {
  std::string out;
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    out += static_cast<char>(std::stoi(std::string(hex.substr(i, 2)), nullptr, 16));
  }
  return out;
}

std::string ToHex(std::string_view data) {
  std::string out;
  for (char ch : data) {
    const auto c = static_cast<unsigned char>(ch);
    out += "0123456789abcdef"[c >> 4];
    out += "0123456789abcdef"[c & 15];
  }
  return out;
}

// RSA-2048 key made once with openssl; the signature is SHA-256 PKCS#1 v1.5 over kFirst + kSecond.
constexpr std::string_view kFirst = "first part of the data|";
constexpr std::string_view kSecond = "second part";

constexpr std::string_view kKeyHex =
    "30820122300d06092a864886f70d01010105000382010f003082010a02820101"
    "00cf5993c81fde3d9931ca766589fe524329080bc19e5452d6efa83ce82af735"
    "48e5439f031caaebf97f9cbc23ebb14ad0707a8ac06c055e7e1037aac475351e"
    "39455de8b4e910fa661afc8dc0ad31869dca4646df79b20590393e70ee45fc8e"
    "10171012bb40087a9122f936f06b033d59e6c9eb5f5976708ec3a629bae242f9"
    "fb3f78dbe81f122371b6de5265f401d0d496e68c6e381414315cf6f28dd9f7fa"
    "78f23cd3897f98ef8598d09a47486bf4e9adc66a40e4972f0afba3e39e03220b"
    "5844825c615f1bb3c0ed4a59c06bff8330535b7b3dd24e975f90f7eeae52571c"
    "b7aec87ada156c1565cc0fe555ec37bdd3196d23b8085be1cc67b91c4df43b8b"
    "c90203010001";
constexpr std::string_view kSignatureHex =
    "641dc55dcac129f8c3348a64406b0a900e67899cc84378ab9ac43c3d3d736e49"
    "44518ac9a7207e1276cb4ae5f114b497e68826d0fd593a215ec6c982e499b443"
    "2b7b531f6c4581bf2adf5d88b9334f17e0a4675866da5d08f72b5048b984ff16"
    "407d423310c196d9a5541b675f32ea679fdd3fff28e23705bb79d33ed840c53e"
    "2103571b9ad2cbed07e394d557ec711ddef747b9cfa6521a25450eab81e7be50"
    "a0343c55669a1c89c25cb13863df061d73b5b85624bb94272d34373b724cf913"
    "7dbeef1e3f74ed8f8785cf237be13d833466799f9246175c8d8d994bad8cbf93"
    "2afc7fa1ab0cd65dd5b537c590701d4392bc0773ce1c20d161f1b2d7ec52c8b7";
}  // namespace

TEST(Sha256Vectors) {
  CHECK(ToHex(Sha256("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(ToHex(Sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(ToHex(Sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST(RandomBytesDiffer) {
  const std::string a = RandomBytes(32);
  const std::string b = RandomBytes(32);
  CHECK(a.size() == 32);
  CHECK(b.size() == 32);
  CHECK(a != b);
  CHECK(RandomBytes(0).empty());
}

TEST(IsSignedFixture) {
  const std::string key = FromHex(kKeyHex);
  const std::string signature = FromHex(kSignatureHex);
  CHECK(IsSigned(key, signature, kFirst, kSecond));
  // Only the concatenation is signed, wherever it is split.
  CHECK(IsSigned(key, signature, "", std::string(kFirst) + std::string(kSecond)));
  CHECK(IsSigned(key, signature, std::string(kFirst) + std::string(kSecond), ""));
  CHECK(IsSigned(key, signature, kFirst.substr(0, 5),
                 std::string(kFirst.substr(5)) + std::string(kSecond)));
  CHECK(!IsSigned(key, signature, kFirst, "second part!"));
  CHECK(!IsSigned(key, signature, kSecond, kFirst));
  CHECK(!IsSigned(key, signature, "", ""));
}

TEST(IsSignedRejectsBadInput) {
  const std::string key = FromHex(kKeyHex);
  std::string signature = FromHex(kSignatureHex);
  std::string bad = signature;
  bad[10] = static_cast<char>(bad[10] ^ 1);
  CHECK(!IsSigned(key, bad, kFirst, kSecond));
  CHECK(!IsSigned(key, signature.substr(0, 255), kFirst, kSecond));
  CHECK(!IsSigned(key, "", kFirst, kSecond));
  CHECK(!IsSigned("not a key", signature, kFirst, kSecond));
  CHECK(!IsSigned("", signature, kFirst, kSecond));
  CHECK(!IsSigned(key.substr(0, 100), signature, kFirst, kSecond));
}

#ifdef _WIN32

TEST(ProtectRoundTrip) {
  const auto blob = Protect("secret");
  CHECK(blob.has_value());
  CHECK(blob && *blob != "secret");
  CHECK(blob && Unprotect(*blob) == "secret");
  CHECK(!Unprotect("not protected"));
}

#else

namespace {

std::string TestKey() { return std::string(32, 'k'); }
std::string NoKey() { return {}; }

struct KeyScope {
  explicit KeyScope(std::string (*fn)()) { crypto_seam::data_key_fn = fn; }
  ~KeyScope() { crypto_seam::data_key_fn = nullptr; }
};

}  // namespace

TEST(ProtectRoundTrip) {
  KeyScope scope(TestKey);
  const auto blob = Protect("secret");
  CHECK(blob.has_value());
  CHECK(blob && blob->size() == 1 + 12 + 6 + 16);
  CHECK(blob && blob->find("secret") == std::string::npos);
  CHECK(blob && Unprotect(*blob) == "secret");
  const auto other = Protect("secret");
  CHECK(other && blob && *other != *blob);
  const auto empty = Protect("");
  CHECK(empty && Unprotect(*empty) == "");
}

TEST(UnprotectRejectsChanges) {
  KeyScope scope(TestKey);
  const auto blob = Protect("secret");
  CHECK(blob.has_value());
  if (!blob) return;
  for (size_t i = 0; i < blob->size(); ++i) {
    std::string tampered = *blob;
    tampered[i] = static_cast<char>(tampered[i] ^ 1);
    CHECK(!Unprotect(tampered));
  }
  CHECK(!Unprotect(blob->substr(0, blob->size() - 1)));
  CHECK(!Unprotect(*blob + "x"));
  CHECK(!Unprotect(blob->substr(0, 28)));
  CHECK(!Unprotect(""));
}

TEST(UnprotectWithOtherKeyFails) {
  std::string blob;
  {
    KeyScope scope(TestKey);
    blob = Protect("secret").value_or("");
  }
  CHECK(!blob.empty());
  KeyScope scope([]() -> std::string { return std::string(32, 'x'); });
  CHECK(!Unprotect(blob));
}

TEST(ProtectWithoutKeyFails) {
  std::string blob;
  {
    KeyScope scope(TestKey);
    blob = Protect("secret").value_or("");
  }
  KeyScope scope(NoKey);
  CHECK(!Protect("secret"));
  CHECK(!Unprotect(blob));
}

#endif
