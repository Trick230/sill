#include "engine/blocker.h"

#include <windows.h>

#include <optional>
#include <thread>
#include <utility>

#include "core/filter_rules.h"
#include "core/utf.h"
#include "platform/file.h"
#include "platform/http.h"

namespace sill {
namespace {

constexpr uint64_t kMaxAgeMs = 4ull * 24 * 60 * 60 * 1000;
constexpr uint64_t kRetryMs = 60ull * 60 * 1000;
constexpr size_t kMaxListBytes = 16 << 20;
constexpr wchar_t kRulesHashFile[] = L"\\rules.txt";
constexpr wchar_t kSitesFile[] = L"\\sites.txt";

constexpr char kManifest[] = R"({
  "manifest_version": 3,
  "name": "Sill content blocking",
  "version": "1.0",
  "permissions": ["declarativeNetRequest"],
  "host_permissions": ["<all_urls>"],
  "declarative_net_request": {
    "rule_resources": [
      { "id": "lists", "enabled": true, "path": "rules.json" },
      { "id": "sites", "enabled": true, "path": "sites.json" }
    ]
  }
}
)";

std::string Hash(std::string_view data) {
  uint64_t hash = 14695981039346656037ull;  // FNV-1a
  for (const char c : data) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ull;
  }
  return std::to_string(hash);
}

std::string JoinLines(const std::set<std::string, std::less<>>& lines) {
  std::string out;
  for (const std::string& line : lines) out += line + '\n';
  return out;
}

// Rules know hosts, not ports.
std::string SiteOf(std::wstring_view host) { return ToUtf8(host.substr(0, host.find(L':'))); }

// Milliseconds since the file was written, or nothing when it does not exist.
std::optional<uint64_t> AgeOf(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA data;
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return std::nullopt;
  FILETIME now_time;
  GetSystemTimeAsFileTime(&now_time);
  const auto ticks = [](FILETIME t) {
    return (static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
  };
  const uint64_t now = ticks(now_time);
  const uint64_t written = ticks(data.ftLastWriteTime);
  return now > written ? (now - written) / 10'000 : 0;
}

// Worker thread. Either every list is read and the rules are replaced, or nothing changes.
bool UpdateRules(const std::vector<std::wstring>& lists, const std::wstring& dir,
                 const std::wstring& extension_dir) {
  FilterRules rules;
  for (const std::wstring& url : lists) {
    const auto text = Download(url, kMaxListBytes);
    if (!text || !text->starts_with("[Adblock")) return false;
    rules.AddList(*text);
  }
  if (rules.rule_count() == 0) return false;
  const std::string json = rules.ToJson();
  return EnsureDirectory(extension_dir) &&
         WriteFileAtomic(extension_dir + L"\\manifest.json", kManifest) &&
         WriteFileAtomic(extension_dir + L"\\rules.json", json) &&
         WriteFileAtomic(dir + kRulesHashFile, Hash(json));
}

}  // namespace

Blocker::Blocker(UiThread& ui_thread, Config config, ViewProvider any_view)
    : ui_thread_(ui_thread),
      config_(std::move(config)),
      any_view_(std::move(any_view)),
      extension_dir_(config_.dir + L"\\extension") {
  if (!enabled()) return;
  installed_ = ReadWholeFile(config_.marker_path).value_or("");
  std::string sites = ReadWholeFile(config_.dir + kSitesFile).value_or("");
  std::string_view rest = sites;
  while (!rest.empty()) {
    const size_t end = rest.find('\n');
    const std::string_view host = rest.substr(0, end);
    if (IsRuleHost(host)) allowed_sites_.emplace(host);
    rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
  }
}

std::string Blocker::Generation() const {
  const auto hash = ReadWholeFile(config_.dir + kRulesHashFile);
  return hash ? *hash + "-" + Hash(JoinLines(allowed_sites_)) : std::string();
}

bool Blocker::ListsAreOld() const {
  const auto age = AgeOf(config_.dir + kRulesHashFile);
  return !age || *age > kMaxAgeMs;
}

void Blocker::OnViewCreated() {
  if (!enabled()) return;
  const std::string generation = Generation();
  if (!generation.empty() && generation != installed_) Install();
  if (ListsAreOld()) StartUpdate();
}

void Blocker::StartUpdate() {
  const uint64_t now = GetTickCount64();
  if (updating_ || (last_attempt_ms_ != 0 && now - last_attempt_ms_ < kRetryMs)) return;
  updating_ = true;
  last_attempt_ms_ = now;
  const std::weak_ptr<int> alive = alive_;
  std::thread([this, alive, post = ui_thread_.Poster(), lists = config_.lists, dir = config_.dir,
               extension_dir = extension_dir_] {
    const bool ok = UpdateRules(lists, dir, extension_dir);
    post([this, alive, ok] {
      if (alive.expired()) return;
      updating_ = false;
      if (ok && Generation() != installed_) Install();
    });
  }).detach();
}

void Blocker::Install() {
  ICoreWebView2* view = any_view_();
  if (installing_ || !view) return;
  const auto shared = ComPtr<ICoreWebView2>::Share(view);
  const auto view13 = SILL_AS(shared, ICoreWebView2_13);
  ComPtr<ICoreWebView2Profile> profile;
  if (!view13 || FAILED(view13->get_Profile(profile.Out()))) return;
  const auto profile7 = SILL_AS(profile, ICoreWebView2Profile7);
  const std::string generation = Generation();
  if (!profile7 || generation.empty() ||
      !WriteFileAtomic(extension_dir_ + L"\\sites.json", AllowedSitesJson(allowed_sites_))) {
    return;
  }
  installing_ = true;
  const HRESULT result = profile7->AddBrowserExtension(
      extension_dir_.c_str(), SILL_CALLBACK(ProfileAddBrowserExtensionCompletedHandler,
                                            [this, alive = std::weak_ptr<int>(alive_), generation](
                                                HRESULT status, ICoreWebView2BrowserExtension*) {
                                              if (!alive.expired())
                                                FinishInstall(generation, SUCCEEDED(status));
                                            })
                                  .get());
  if (FAILED(result)) installing_ = false;
}

void Blocker::FinishInstall(const std::string& generation, bool ok) {
  installing_ = false;
  if (!ok) {
    waiting_.clear();
    return;
  }
  installed_ = generation;
  WriteFileAtomic(config_.marker_path, generation);
  if (Generation() != generation) {
    Install();  // changed again meanwhile
    return;
  }
  const auto waiting = std::exchange(waiting_, {});
  for (const auto& callback : waiting) callback();
}

bool Blocker::IsSiteAllowed(std::wstring_view host) const {
  return !allowed_sites_.empty() && FindAllowed(SiteOf(host)) != allowed_sites_.end();
}

std::set<std::string, std::less<>>::const_iterator Blocker::FindAllowed(
    std::string_view host) const {
  while (true) {
    if (const auto it = allowed_sites_.find(host); it != allowed_sites_.end()) return it;
    const size_t dot = host.find('.');
    if (dot == std::string_view::npos) return allowed_sites_.end();
    host.remove_prefix(dot + 1);
  }
}

void Blocker::ToggleSite(std::wstring_view host, std::function<void()> done) {
  const std::string name = SiteOf(host);
  if (!enabled() || !IsRuleHost(name)) return;
  if (const auto it = FindAllowed(name); it != allowed_sites_.end()) {
    allowed_sites_.erase(it);
  } else {
    allowed_sites_.insert(name);
  }
  EnsureDirectory(config_.dir);
  WriteFileAtomic(config_.dir + kSitesFile, JoinLines(allowed_sites_));
  waiting_.push_back(std::move(done));
  Install();
}

}  // namespace sill
