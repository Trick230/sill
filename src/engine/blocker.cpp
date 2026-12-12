#include "engine/blocker.h"

#include <windows.h>

#include <algorithm>
#include <optional>
#include <thread>
#include <utility>

#include "core/base64.h"
#include "core/cosmetic_rules.h"
#include "core/filter_rules.h"
#include "core/path.h"
#include "core/scriptlets.h"
#include "core/url_input.h"
#include "core/url_skip.h"
#include "core/utf.h"
#include "engine/environment.h"
#include "engine/stand_ins.h"
#include "engine/webview2/engine_store.h"
#include "platform/file.h"
#include "platform/http.h"
#include "platform/mapped_file.h"

namespace sill {
namespace {

constexpr uint64_t kMaxAgeMs = 4ull * 24 * 60 * 60 * 1000;
constexpr uint64_t kMinAgeMs = kMaxAgeMs / 2;
constexpr uint64_t kRetryMs = 60ull * 60 * 1000;
constexpr size_t kMaxListBytes = 16 << 20;
constexpr wchar_t kRulesHashFile[] = L"rules.txt";
constexpr wchar_t kListsFile[] = L"lists.txt";
// Global Privacy Control: asks sites not to sell or share what they learn.
constexpr char kPrivacyRules[] =
    R"([{"id":1,"priority":1,"action":{"type":"modifyHeaders","requestHeaders":[)"
    R"({"header":"sec-gpc","operation":"set","value":"1"}]},"condition":{"resourceTypes":[)"
    R"("main_frame","sub_frame","script","xmlhttprequest"]}}])";
constexpr char kManifestVersion[] = "5";  // raised when Manifest() writes something else
constexpr wchar_t kGenericExceptionsFile[] = L"generic-exceptions.txt";
constexpr wchar_t kSiteIndexFile[] = L"cosmetic.txt";
constexpr wchar_t kScriptsFile[] = L"scripts.txt";
constexpr wchar_t kUrlSkipsFile[] = L"url-skips.txt";
constexpr wchar_t kPopupsFile[] = L"popups.txt";
constexpr wchar_t kGenericCssFile[] = L"generic.css";
constexpr wchar_t kRegexesFile[] = L"regexes.json";
constexpr wchar_t kSitesFile[] = L"sites.txt";

// Left out of the rules: YouTube serves its ads from the same addresses as its videos. The player
// is asked for without ads, and told that there are none.
constexpr char kYouTubeScript[] = R"js((() => {
  // Renamed in the text, so that the fields never exist.
  const fields = /"(?:adPlacements|adSlots|playerAds|adBreakHeartbeatParams)"/g;
  // Videos asked for as 'eAFgAQ', which also makes them start without sound.
  const silenced = new Set();
  const rename = (text) => {
    text = text.replace(fields, '"no_ads"');
    if (text.includes('"muteOnStart"') &&
        [...silenced].some((id) => text.includes('"videoId":"' + id + '"'))) {
      text = text.replace(/"muteOnStart"/g, '"no_mute"');
    }
    return text;
  };
  const isAd = (e) => e?.command?.reelWatchEndpoint?.adClientParams?.isAd;
  const clean = (value) => {
    if (Array.isArray(value?.entries)) value.entries = value.entries.filter((e) => !isAd(e));
    return value;
  };
  const wrap = (owner, name, apply) => { owner[name] = new Proxy(owner[name], { apply }); };
  wrap(JSON, 'parse', (target, self, args) => {
    const text = args[0];
    if (typeof text === 'string' && text.length > 1000 && text.includes('"ad')) {
      args[0] = rename(text);
    }
    return clean(Reflect.apply(target, self, args));
  });
  const parse = JSON.parse;
  wrap(Response.prototype, 'json', (target, self, args) =>
      /\/youtubei\/v1\/(player|get_watch|reel)/.test(self.url) ? self.text().then((s) => parse(s))
                                                               : Reflect.apply(target, self, args));

  // The server makes a player that asks for ads wait for them, shown or not. So it is asked as a page
  // that has none. The next way is tried when the video does not start.
  const ways = [(request) => {
    const { videoId, params } = request;
    if (params === 'eAFgAQ') return;
    request.params = 'eAFgAQ';
    // A preview in a list is meant to be silent.
    const open = new URLSearchParams(location.search).get('v') === videoId;
    if (params?.startsWith('YAHI') && !open) silenced.delete(videoId);
    else if (videoId) silenced.add(videoId);
  }, () => {}];
  let way = 0;
  wrap(JSON, 'stringify', (target, self, args) => {
    const request = args[0];
    if (request && typeof request === 'object' && (request.context || request.playerRequest)) {
      for (const part of [request, request.playerRequest]) {
        const player = part?.attestationRequest || part?.playbackContext;
        const client = part?.context?.client ?? request.context?.client;
        if (player && client?.clientName === 'WEB') ways[way](part);
      }
    }
    return Reflect.apply(target, self, args);
  });
  wrap(window, 'setTimeout', (target, self, args) => {
    if (args[1] === 17000 && String(args[0]).includes('[native code]')) args[1] = 17;
    return Reflect.apply(target, self, args);
  });

  // The answer inside the document was made with ads, so the player has to ask again.
  let initial;
  let stale = '';
  Object.defineProperty(window, 'ytInitialPlayerResponse', {
    configurable: true,
    get: () => initial,
    set: (value) => {
      if (value && (value.adPlacements || value.adSlots || value.playerAds)) {
        stale = value.videoDetails?.videoId || '';
        value.adPlacements = value.adSlots = value.playerAds = value.adBreakHeartbeatParams =
            undefined;
      }
      initial = value;
    },
  });

  if (window !== top) return;
  // Asks for the video again when its answer was stale, and when it has no data after some seconds. Runs
  // only until the video starts.
  let timer = 0;
  const watch = () => {
    clearInterval(timer);
    if (location.pathname !== '/watch') return;
    const query = new URLSearchParams(location.search);
    const id = query.get('v');
    let tick = 0, empty = 0, tries = 0;
    way = 0;
    timer = setInterval(() => {
      const player = document.getElementById('movie_player');
      const video = player?.querySelector('video');
      if (stale === id && player?.loadVideoById) {
        stale = '';
        player.loadVideoById(id, parseInt(query.get('t')) || 0);
        return;
      }
      if (++tick % 10) return;
      // "Experiencing interruptions?", in the languages that share the word.
      for (const toast of document.querySelectorAll(
               '.ytSnackbarContainerHost, tp-yt-paper-toast, yt-notification-action-renderer')) {
        if (/interrup/i.test(toast.textContent)) toast.style.display = 'none';
      }
      if (tick > 600) return clearInterval(timer);
      if (video?.currentTime > 1) return;
      const state = player?.getPlayerState?.();
      empty = video && video.readyState < 2 && (state === 3 || state === -1) ? empty + 1 : 0;
      if (empty < 3 || tries === ways.length - 1) return;
      empty = 0;
      way = ++tries;
      player.loadVideoById(id, player.getCurrentTime?.() ?? 0);
    }, 100);
  };
  document.addEventListener('yt-navigate-finish', watch);
  watch();
})();
)js";

std::string Hash(std::string_view data) {
  uint64_t hash = 14695981039346656037ull;  // FNV-1a
  for (const char c : data) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ull;
  }
  return std::to_string(hash);
}

// Leaves alone what is there: the engine may be reading it.
bool EnsureFile(const std::wstring& path, std::string_view data) {
  return ReadWholeFile(path) == std::string(data) || WriteCacheFile(path, data);
}

bool WriteStandIns(const std::wstring& dir) {
  constexpr unsigned char kGif[] = {
      0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00, 0x01, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00,
      0x00, 0xff, 0xff, 0xff, 0x21, 0xf9, 0x04, 0x01, 0x00, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00,
      0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x02, 0x02, 0x44, 0x01, 0x00, 0x3b};
  constexpr unsigned char kFrame[] = {0xff, 0xfb, 0x90,
                                      0xc4};  // MPEG 1 layer 3, 128 kb/s, 44.1 kHz
  constexpr size_t kFrameBytes = 417;
  std::string sound;
  for (int i = 0; i < 4; ++i) {
    std::string frame(reinterpret_cast<const char*>(kFrame), sizeof(kFrame));
    frame.resize(kFrameBytes, '\0');
    sound += frame;
  }
  const std::string_view gif(reinterpret_cast<const char*>(kGif), sizeof(kGif));
  const std::string video = DecodeBase64(kVideoStandIn).value_or("");
  return EnsureDirectory(dir) &&
         EnsureFile(JoinPath(dir, L"adsbygoogle.js"), kAdsByGoogleStandIn) &&
         EnsureFile(JoinPath(dir, L"gpt.js"), kGptStandIn) &&
         EnsureFile(JoinPath(dir, L"gtm.js"), kGtmStandIn) &&
         EnsureFile(JoinPath(dir, L"analytics.js"), kAnalyticsStandIn) &&
         EnsureFile(JoinPath(dir, L"apstag.js"), kApstagStandIn) &&
         EnsureFile(JoinPath(dir, L"ads.js"), kAdsStandIn) &&
         EnsureFile(JoinPath(dir, L"noop.json"), "{}") &&
         EnsureFile(JoinPath(dir, L"vast2.xml"), "<VAST version='2.0'></VAST>") &&
         EnsureFile(JoinPath(dir, L"vast3.xml"), "<VAST version='3.0'></VAST>") &&
         EnsureFile(JoinPath(dir, L"vmap.xml"),
                    "<vmap:VMAP xmlns:vmap='http://www.iab.net/videosuite/vmap' "
                    "version='1.0'></vmap:VMAP>") &&
         EnsureFile(JoinPath(dir, L"noop.mp4"), video) &&
         EnsureFile(JoinPath(dir, L"google-ima.js"), kImaStandIn) &&
         EnsureFile(JoinPath(dir, L"fingerprint2.js"), kFingerprintStandIn) &&
         EnsureFile(JoinPath(dir, L"noop.js"), "(() => {})();\n") &&
         EnsureFile(JoinPath(dir, L"noop.txt"), "\n") &&
         EnsureFile(JoinPath(dir, L"noop.css"), "\n") &&
         EnsureFile(JoinPath(dir, L"noop.html"), "<!doctype html><title></title>\n") &&
         EnsureFile(JoinPath(dir, L"1x1.gif"), gif) &&
         EnsureFile(JoinPath(dir, L"noop.mp3"), sound);
}

// One host per line.
std::set<std::string, std::less<>> ReadHosts(const std::wstring& path) {
  std::set<std::string, std::less<>> hosts;
  const std::string data = ReadWholeFile(path).value_or("");
  std::string_view rest = data;
  while (!rest.empty()) {
    const size_t end = rest.find('\n');
    const std::string_view host = rest.substr(0, end);
    if (IsRuleHost(host)) hosts.emplace(host);
    rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
  }
  return hosts;
}

std::string JoinLines(const std::set<std::string, std::less<>>& lines) {
  std::string out;
  for (const std::string& line : lines) out += line + '\n';
  return out;
}

// What the files on disk were made from. A trusted list has a "+" before it: it gives other files.
std::string JoinLists(const std::vector<std::wstring>& lists, const std::vector<bool>& trusted,
                      std::string_view user_filters) {
  std::string out = "10\n";  // raised when the same lists give other files
  for (size_t i = 0; i < lists.size(); ++i) {
    out += (trusted[i] ? "+" : "") + ToUtf8(lists[i]) + '\n';
  }
  if (!user_filters.empty()) out += "user " + Hash(user_filters) + '\n';
  return out;
}

struct List {
  std::optional<std::string> text;
  bool fresh = false;
};

// The list as it is now, or as it was when it last answered.
List FetchList(const std::wstring& url, const std::wstring& dir) {
  const std::string name = Hash(ToUtf8(url));
  const std::wstring copy =
      JoinPath(dir, L"list-" + std::wstring(name.begin(), name.end()) + L".txt");
  // Read again by an attempt that another list made fail.
  if (const auto age = FileAgeMs(copy); age && *age < kMinAgeMs) {
    if (auto text = ReadWholeFile(copy)) return {std::move(text), true};
  }
  auto text = Download(url, kMaxListBytes);
  // A list starts with a comment or a header, and a page of an error with neither.
  const auto is_list = [](std::string_view s) {
    if (s.starts_with("\xEF\xBB\xBF")) s.remove_prefix(3);  // a mark of UTF-8
    return s.starts_with('[') || s.starts_with('!');
  };
  if (text && is_list(*text)) {
    WriteFileAtomic(copy, *text);
    DeleteOneFile(copy + L".bak");
    return {std::move(text), true};
  }
  return {ReadWholeFile(copy), false};
}

// The lists of uBlock Origin itself (not the copies of others it keeps beside them), which it
// trusts with every kind of script filter.
constexpr std::wstring_view kTrustedPrefix = L"https://ublockorigin.github.io/uAssets/filters/";

// Rules know hosts, not ports.
std::string SiteOf(std::wstring_view host) { return ToUtf8(host.substr(0, host.find(L':'))); }

// Worker thread. Lists that do not answer are left out, or used as they were. The first one is the
// base: without it nothing changes.
bool UpdateRules(const std::vector<std::wstring>& lists, const std::vector<bool>& trusted,
                 const std::string& user_filters, const std::wstring& dir,
                 const std::wstring& extension_dir) {
  if (!EnsureDirectory(dir)) return false;
  std::vector<std::string> texts;
  std::vector<bool> texts_trusted;
  bool all_fresh = true;
  for (size_t i = 0; i < lists.size(); ++i) {
    List list = FetchList(lists[i], dir);
    all_fresh &= list.fresh;
    if (list.text) {
      texts.push_back(std::move(*list.text));
      texts_trusted.push_back(trusted[i]);
    } else if (i == 0) {
      return false;
    }
  }
  if (!user_filters.empty()) {
    texts.push_back(user_filters);
    texts_trusted.push_back(false);
  }
  FilterRules rules;
  for (const std::string& text : texts) rules.AddBadFilters(text);
  for (const std::string& text : texts) rules.AddList(text);
  if (rules.rule_count() == 0) return false;
  CosmeticRules cosmetic;
  for (const std::string& text : texts) cosmetic.AddList(text);
  Scriptlets scripts;
  for (size_t i = 0; i < texts.size(); ++i) scripts.AddList(texts[i], texts_trusted[i]);
  const std::string json = rules.ToJson();
  const std::string regexes = rules.RegexJson();
  const std::string css = cosmetic.GenericCss();
  const std::string exceptions = cosmetic.GenericExceptions();
  return EnsureDirectory(extension_dir) &&
         WriteFileAtomic(JoinPath(extension_dir, L"rules.json"), json) &&
         WriteFileAtomic(JoinPath(extension_dir, kRegexesFile), regexes) &&
         WriteFileAtomic(JoinPath(extension_dir, kGenericCssFile), css) &&
         WriteFileAtomic(JoinPath(dir, kGenericExceptionsFile), exceptions) &&
         WriteFileAtomic(JoinPath(dir, kSiteIndexFile), cosmetic.SiteIndex()) &&
         WriteFileAtomic(JoinPath(dir, kScriptsFile), scripts.Index()) &&
         WriteFileAtomic(JoinPath(dir, kUrlSkipsFile), rules.UrlSkipIndex()) &&
         WriteFileAtomic(JoinPath(dir, kPopupsFile), rules.PopupIndex()) &&
         WriteFileAtomic(JoinPath(dir, kRulesHashFile), Hash(json + regexes + css + exceptions)) &&
         // Its age is that of the lists, so it stays as it is when one of them is missing.
         (!all_fresh ||
          WriteFileAtomic(JoinPath(dir, kListsFile), JoinLists(lists, trusted, user_filters)));
}

}  // namespace

Blocker::Blocker(UiThread& ui_thread, Config config, StoreProvider store_of)
    : ui_thread_(ui_thread),
      config_(std::move(config)),
      store_of_(std::move(store_of)),
      extension_dir_(JoinPath(config_.dir, L"extension")) {
  if (!enabled()) return;
  allowed_sites_ = ReadHosts(JoinPath(config_.dir, kSitesFile));
  user_hash_ = Hash(UserFilters());
}

std::string Blocker::Manifest() const {
  std::string allowed;
  for (const std::string& host : allowed_sites_) allowed += ",\"*://*." + host + "/*\"";
  std::string exceptions = allowed;
  for (const std::string& host : ReadHosts(JoinPath(config_.dir, kGenericExceptionsFile))) {
    exceptions += ",\"*://*." + host + "/*\"";
  }
  const auto excluded = [](const std::string& list) {
    return list.empty() ? std::string() : ",\"exclude_matches\":[" + list.substr(1) + "]";
  };
  std::string out =
      "{\"manifest_version\":3,\"name\":\"Sill content blocking\",\"version\":\"1.0\","
      "\"permissions\":[\"declarativeNetRequest\"],\"host_permissions\":[\"<all_urls>\"],"
      "\"web_accessible_resources\":[{\"resources\":[\"stand-ins/*\"],"
      "\"matches\":[\"<all_urls>\"],\"use_dynamic_url\":true}],"
      "\"declarative_net_request\":{\"rule_resources\":["
      "{\"id\":\"lists\",\"enabled\":true,\"path\":\"rules.json\"},"
      "{\"id\":\"privacy\",\"enabled\":true,\"path\":\"privacy.json\"},"
      "{\"id\":\"sites\",\"enabled\":true,\"path\":\"sites.json\"}" +
      // Made by rules of an older version, there is none until the lists are read again.
      std::string(FileAgeMs(JoinPath(extension_dir_, kRegexesFile))
                      ? ",{\"id\":\"regexes\",\"enabled\":true,\"path\":\"regexes.json\"}"
                      : "") +
      "]},\"content_scripts\":["
      "{\"matches\":[\"*://*.youtube.com/*\",\"*://*.youtube-nocookie.com/*\"],"
      "\"js\":[\"youtube.js\"],\"world\":\"MAIN\",\"all_frames\":true,"
      "\"run_at\":\"document_start\"" +
      excluded(allowed) + "}";
  // The page only: in every frame it made a page with 12 of them 46 ms slower to load.
  if (!ReadWholeFile(JoinPath(extension_dir_, kGenericCssFile)).value_or("").empty()) {
    out +=
        ",{\"matches\":[\"http://*/*\",\"https://*/*\"],\"css\":[\"generic.css\"],"
        "\"run_at\":\"document_start\"" +
        excluded(exceptions) + "}";
  }
  return out + "]}";
}

std::string Blocker::Generation() const {
  const auto hash = ReadWholeFile(JoinPath(config_.dir, kRulesHashFile));
  return hash ? *hash + "-" + Hash(kManifestVersion + JoinLines(allowed_sites_) + kYouTubeScript)
              : std::string();
}

std::vector<bool> Blocker::Trust() const {
  std::vector<bool> out;
  for (const std::wstring& list : config_.lists) {
    out.push_back(list.starts_with(kTrustedPrefix) ||
                  std::ranges::find(config_.trusted, list) != config_.trusted.end());
  }
  return out;
}

std::string Blocker::UserFilters() const {
  return config_.user_filters.empty() ? std::string()
                                      : ReadWholeFile(config_.user_filters).value_or(std::string());
}

void Blocker::CheckUserFilters() {
  if (!enabled() || stores_.empty() || updating_) return;
  // Only when they changed: a list that does not answer is not asked for again each time.
  if (Hash(UserFilters()) == user_hash_) return;
  last_attempt_ms_ = 0;
  StartUpdate();
}

bool Blocker::ListsAreOld() const {
  const auto age = FileAgeMs(JoinPath(config_.dir, kListsFile));
  return !age || *age > kMaxAgeMs ||
         ReadWholeFile(JoinPath(config_.dir, kListsFile)) !=
             JoinLists(config_.lists, Trust(), UserFilters());
}

void Blocker::SetLists(std::vector<std::wstring> lists) {
  if (!enabled() || lists.empty() || lists == config_.lists) return;
  config_.lists = std::move(lists);
  last_attempt_ms_ = 0;  // not a retry
  if (!stores_.empty()) StartUpdate();
}

void Blocker::SetStrict(bool strict) {
  if (strict_ == strict) return;
  strict_ = strict;
  for (auto& [store, state] : stores_) {
    state.is_protected = false;
    Protect(store);
  }
}

std::wstring Blocker::MarkerPath(const std::wstring& store) const {
  return store.empty() ? config_.marker_path : config_.marker_path + L'-' + store;
}

Blocker::Store& Blocker::Of(const std::wstring& store) {
  const auto [it, added] = stores_.try_emplace(store);
  if (added && enabled() && store != kPrivateStore) {
    it->second.installed = ReadWholeFile(MarkerPath(store)).value_or("");
  }
  return it->second;
}

bool Blocker::rules_installed() const {
  const auto it = stores_.find(L"");
  return it != stores_.end() && !it->second.installed.empty();
}

void Blocker::OnEngineGone() {
  for (auto& [store, state] : stores_) state.installing = state.is_protected = false;
  stores_.erase(kPrivateStore);
}

void Blocker::Forget(const std::wstring& store) {
  if (store.empty()) return;
  stores_.erase(store);
  if (store != kPrivateStore) DeleteOneFile(MarkerPath(store));
}

void Blocker::Protect(const std::wstring& store) {
  const StoreHandle handle = store_of_(store);
  Store& state = Of(store);
  if (state.is_protected || !handle) return;
  if (const auto profile3 = SILL_AS(handle->profile, ICoreWebView2Profile3)) {
    state.is_protected = SUCCEEDED(profile3->put_PreferredTrackingPreventionLevel(
        enabled() && strict_ ? COREWEBVIEW2_TRACKING_PREVENTION_LEVEL_STRICT
                             : COREWEBVIEW2_TRACKING_PREVENTION_LEVEL_BALANCED));
  }
}

void Blocker::OnViewCreated(const std::wstring& store) {
  Protect(store);  // also back to the default, which the profile does not do by itself
  if (!enabled()) return;
  const std::string generation = Generation();
  if (!generation.empty() && generation != Of(store).installed) Install(store);
  if (ListsAreOld()) StartUpdate();
}

void Blocker::StartUpdate() {
  const uint64_t now = GetTickCount64();
  if (updating_ || (last_attempt_ms_ != 0 && now - last_attempt_ms_ < kRetryMs)) return;
  updating_ = true;
  last_attempt_ms_ = now;
  const std::weak_ptr<int> alive = alive_;
  user_hash_ = Hash(UserFilters());
  std::thread([this, alive, post = ui_thread_.Poster(), lists = config_.lists, trusted = Trust(),
               user = UserFilters(), dir = config_.dir, extension_dir = extension_dir_] {
    const bool ok = UpdateRules(lists, trusted, user, dir, extension_dir);
    post([this, alive, ok] {
      if (alive.expired()) return;
      updating_ = false;
      if (!ok) return;
      ForgetScript();
      for (auto& [store, state] : stores_) {
        if (Generation() != state.installed) Install(store);
      }
    });
  }).detach();
}

void Blocker::Install(const std::wstring& store) {
  const StoreHandle handle = store_of_(store);
  Store& state = Of(store);
  if (state.installing || !handle) return;
  const auto profile7 = SILL_AS(handle->profile, ICoreWebView2Profile7);
  const std::string generation = Generation();
  if (!profile7 || generation.empty() ||
      !WriteFileAtomic(JoinPath(extension_dir_, L"manifest.json"), Manifest()) ||
      !WriteStandIns(JoinPath(extension_dir_, L"stand-ins")) ||
      !WriteFileAtomic(JoinPath(extension_dir_, L"privacy.json"), kPrivacyRules) ||
      !WriteFileAtomic(JoinPath(extension_dir_, L"youtube.js"), kYouTubeScript) ||
      !WriteFileAtomic(JoinPath(extension_dir_, L"sites.json"), AllowedSitesJson(allowed_sites_))) {
    return;
  }
  state.installing = true;
  const HRESULT result = profile7->AddBrowserExtension(
      extension_dir_.c_str(),
      SILL_CALLBACK(ProfileAddBrowserExtensionCompletedHandler,
                    [this, alive = std::weak_ptr<int>(alive_), store, generation](
                        HRESULT status, ICoreWebView2BrowserExtension*) {
                      if (!alive.expired()) FinishInstall(store, generation, SUCCEEDED(status));
                    })
          .get());
  if (FAILED(result)) state.installing = false;
}

void Blocker::FinishInstall(const std::wstring& store, const std::string& generation, bool ok) {
  const auto found = stores_.find(store);
  if (found != stores_.end()) found->second.installing = false;
  if (ok && found != stores_.end()) {
    found->second.installed = generation;
    if (store != kPrivateStore) WriteFileAtomic(MarkerPath(store), generation);
    if (Generation() != generation) {
      Install(store);  // changed again meanwhile
      return;
    }
  }
  for (const auto& [name, state] : stores_) {
    if (state.installing) return;
  }
  const auto waiting = std::exchange(waiting_, {});
  for (const auto& callback : waiting) callback();
}

std::wstring Blocker::SkipTarget(const std::wstring& url) const {
  if (!enabled() || url.find(L'?') == std::wstring::npos || IsSiteAllowed(Host(url))) return {};
  const MappedFile index(JoinPath(config_.dir, kUrlSkipsFile));
  return FromUtf8(SkipTo(index.view(), ToUtf8(url)));
}

std::wstring Blocker::PageScript(std::wstring_view host) const {
  if (!enabled() || host.empty()) return {};
  const std::string name = SiteOf(host);
  const std::string site(SiteOfHost(name));
  if (site != script_site_) {
    const MappedFile index(JoinPath(config_.dir, kScriptsFile));
    script_ = FromUtf8(ScriptFor(index.view(), name, allowed_sites_));
    script_site_ = site;
  }
  return script_;
}

void Blocker::ForgetScript() {
  script_site_.clear();
  if (!on_scripts_) return;
  // Once what changes them is done.
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_)] {
    if (!alive.expired() && on_scripts_) on_scripts_();
  });
}

std::wstring Blocker::HideScript(std::wstring_view host) const {
  if (!enabled() || host.empty() || IsSiteAllowed(host)) return {};
  const MappedFile index(JoinPath(config_.dir, kSiteIndexFile));
  const std::string site = SiteOf(host);
  const std::string css = SiteCss(index.view(), site);
  std::string script = css.empty() ? std::string() : StyleScript(css) + ';';
  script += ProceduralScript(SiteProcedures(index.view(), site));
  return FromUtf8(script);
}

bool Blocker::IsPopupBlocked(std::wstring_view opener_host, std::wstring_view host) const {
  if (!enabled() || host.empty() || IsSiteAllowed(opener_host)) return false;
  const MappedFile index(JoinPath(config_.dir, kPopupsFile));
  std::string opener = SiteOf(opener_host);
  if (opener.starts_with("www.")) opener.erase(0, 4);
  const std::string name = SiteOf(host);
  std::string_view rest = name;
  while (!rest.empty()) {
    const std::string_view line = FindHost(index.view(), rest);
    if (!line.empty()) {
      const std::string listed(rest);
      const bool same_site =
          opener == listed || opener.ends_with('.' + listed) || listed.ends_with('.' + opener);
      return line == "1" || (line == "3" && !same_site);
    }
    const size_t dot = rest.find('.');
    if (dot == std::string_view::npos) return false;
    rest.remove_prefix(dot + 1);
  }
  return false;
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
  ForgetScript();
  const std::string name = SiteOf(host);
  if (!enabled() || !IsRuleHost(name)) return;
  if (const auto it = FindAllowed(name); it != allowed_sites_.end()) {
    allowed_sites_.erase(it);
  } else {
    allowed_sites_.insert(name);
  }
  EnsureDirectory(config_.dir);
  WriteFileAtomic(JoinPath(config_.dir, kSitesFile), JoinLines(allowed_sites_));
  waiting_.push_back(std::move(done));
  for (const auto& [store, state] : stores_) Install(store);
}

}  // namespace sill
