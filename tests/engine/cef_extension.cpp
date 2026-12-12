// Asks whether an unpacked declarativeNetRequest extension blocks in CEF on Linux, and whether it
// also applies in other request contexts (another profile on disk, an in-memory one). Linux only;
// usage: cef_extension --load=switch|cdp [--log]. The extension comes on the command line
// (switch), or through the DevTools protocol of each browser once it is open (cdp). What each page
// saw is printed as a "result" line; only a broken setup or the default context failing is a
// failure. The command line gives no extension access to the in-memory context, so there only cdp,
// which asks for it, can answer.
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/utf.h"
#include "engine/cef/environment.h"
#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/cef_devtools_message_observer.h"
#include "include/cef_frame.h"
#include "include/cef_parser.h"
#include "include/cef_request_context.h"
#include "include/cef_request_context_handler.h"
#include "include/cef_values.h"
#include "platform/ui_thread.h"

// Last: Xlib defines macros with common names.
#include <X11/Xlib.h>

namespace sill {
namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kStepLimit = std::chrono::seconds(30);
constexpr auto kAnswerLimit = std::chrono::seconds(5);
constexpr auto kSettle = std::chrono::milliseconds(2000);
constexpr int kRawId = 100001;  // the id of the message that goes by SendDevToolsMessage
constexpr size_t kContextCount = 3;
constexpr const char* kContextNames[kContextCount] = {"default", "second", "private"};

std::string Format(const char* format, ...) __attribute__((format(printf, 1, 2)));

std::string Format(const char* format, ...) {
  va_list args;
  va_start(args, format);
  char buffer[1024];
  vsnprintf(buffer, sizeof buffer, format, args);
  va_end(args);
  return buffer;
}

std::string Clip(const std::string& text) {
  return text.size() > 600 ? text.substr(0, 600) + "..." : text;
}

std::string JsonEscape(const std::string& text) {
  std::string result;
  for (const char letter : text) {
    if (letter == '"' || letter == '\\') result.push_back('\\');
    result.push_back(letter);
  }
  return result;
}

struct Process {
  int pid = 0;
  int parent = 0;
  char state = '?';
  std::string name;
};

std::map<int, Process> ReadProcesses() {
  std::map<int, Process> all;
  std::error_code error;
  std::filesystem::directory_iterator iterator("/proc", error);
  for (; !error && iterator != std::filesystem::directory_iterator(); iterator.increment(error)) {
    const std::filesystem::directory_entry& entry = *iterator;
    const std::string name = entry.path().filename().string();
    if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos) continue;
    std::ifstream stat(entry.path() / "stat");
    std::string line;
    std::getline(stat, line);
    // "pid (name) state ppid ...", the name may hold spaces and brackets.
    const size_t open = line.find('(');
    const size_t close = line.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close + 4 > line.size()) {
      continue;
    }
    Process process;
    process.pid = std::atoi(name.c_str());
    process.name = line.substr(open + 1, close - open - 1);
    process.state = line[close + 2];
    process.parent = std::atoi(line.c_str() + close + 4);
    all[process.pid] = process;
  }
  return all;
}

// Every process below this one, whoever is the parent now: this one is the reaper of orphans.
std::vector<Process> Descendants() {
  const std::map<int, Process> all = ReadProcesses();
  std::vector<Process> found;
  std::vector<int> queue = {static_cast<int>(getpid())};
  for (size_t i = 0; i < queue.size(); ++i) {
    for (const auto& [pid, process] : all) {
      if (process.parent == queue[i]) {
        queue.push_back(pid);
        found.push_back(process);
      }
    }
  }
  return found;
}

std::string Describe(const std::vector<Process>& processes) {
  std::string text;
  for (const Process& process : processes) {
    text += Format("%s%d %s (%c)", text.empty() ? "" : ", ", process.pid, process.name.c_str(),
                   process.state);
  }
  return text.empty() ? "none" : text;
}

double Seconds() {
  static const Clock::time_point start = Clock::now();
  return std::chrono::duration<double>(Clock::now() - start).count();
}

// Serves the page and two scripts on 127.0.0.1, and remembers what was asked for.
class Server {
 public:
  ~Server() { Stop(); }

  bool Start() {
    listen_ = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_ < 0) return false;
    const int on = 1;
    setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    socklen_t length = sizeof address;
    if (bind(listen_, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0 ||
        getsockname(listen_, reinterpret_cast<sockaddr*>(&address), &length) != 0 ||
        listen(listen_, 16) != 0) {
      close(listen_);
      listen_ = -1;
      return false;
    }
    port_ = ntohs(address.sin_port);
    fcntl(listen_, F_SETFL, fcntl(listen_, F_GETFL) | O_NONBLOCK);
    thread_ = std::thread([this] { Loop(); });
    return true;
  }

  void Stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    if (listen_ >= 0) close(listen_);
    listen_ = -1;
  }

  int port() const { return port_; }

  // `target` is the path and query, as asked for.
  bool Saw(const std::string& target) {
    const std::lock_guard<std::mutex> lock(mutex_);
    for (const std::string& seen : seen_) {
      if (seen == target) return true;
    }
    return false;
  }

 private:
  struct Connection {
    int fd;
    std::string data;
  };

  void Loop() {
    std::vector<Connection> connections;
    while (!stop_) {
      std::vector<pollfd> fds;
      fds.push_back(pollfd{listen_, POLLIN, 0});
      for (const Connection& connection : connections) {
        fds.push_back(pollfd{connection.fd, POLLIN, 0});
      }
      if (poll(fds.data(), fds.size(), 100) <= 0) continue;
      std::vector<Connection> keep;
      for (size_t i = 0; i < connections.size(); ++i) {
        Connection& connection = connections[i];
        bool done = false;
        if (fds[i + 1].revents != 0) {
          char buffer[2048];
          const ssize_t count = recv(connection.fd, buffer, sizeof buffer, 0);
          if (count <= 0) {
            done = true;
          } else {
            connection.data.append(buffer, static_cast<size_t>(count));
            if (connection.data.find("\r\n\r\n") != std::string::npos) {
              Reply(connection);
              done = true;
            }
          }
        }
        if (done) {
          close(connection.fd);
        } else {
          keep.push_back(std::move(connection));
        }
      }
      connections = std::move(keep);
      if (fds[0].revents & POLLIN) {
        for (;;) {
          const int fd = accept(listen_, nullptr, nullptr);
          if (fd < 0) break;
          connections.push_back(Connection{fd, {}});
        }
      }
    }
    for (const Connection& connection : connections) close(connection.fd);
  }

  void Reply(const Connection& connection) {
    // "GET target HTTP/1.1"
    const size_t first = connection.data.find(' ');
    const size_t second = first == std::string::npos ? first : connection.data.find(' ', first + 1);
    std::string target;
    if (second != std::string::npos) target = connection.data.substr(first + 1, second - first - 1);
    {
      const std::lock_guard<std::mutex> lock(mutex_);
      seen_.push_back(target);
    }
    const std::string path = target.substr(0, target.find('?'));
    const char* status = "200 OK";
    const char* type = "text/javascript";
    std::string body = "// a script\n";
    if (path == "/") {
      type = "text/html; charset=utf-8";
      body = Page();
    } else if (path != "/ads.js" && path != "/ok.js") {
      status = "404 Not Found";
      type = "text/plain";
      body = "not found\n";
    }
    const std::string reply = Format(
                                  "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                                  "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                                  status, type, body.size()) +
                              body;
    size_t sent = 0;
    while (sent < reply.size()) {
      const ssize_t count =
          send(connection.fd, reply.data() + sent, reply.size() - sent, MSG_NOSIGNAL);
      if (count <= 0) break;
      sent += static_cast<size_t>(count);
    }
  }

  static std::string Page() {
    return R"(<!doctype html>
<html><head><meta charset="utf-8"><title>wait</title></head>
<body><div class="advert">an advert</div>
<script>
const name = location.search.slice(1);
const load = (path) => new Promise((resolve) => {
  const script = document.createElement('script');
  script.onload = () => resolve('loaded');
  script.onerror = () => resolve('blocked');
  script.src = path + '?' + name;
  document.head.appendChild(script);
});
Promise.all([load('/ads.js'), load('/ok.js')]).then(([ads, ok]) => {
  const display = getComputedStyle(document.querySelector('.advert')).display;
  document.title = name + ' ads=' + ads + ' ok=' + ok + ' css=' + (display === 'none' ? 'none' : 'block');
});
</script></body></html>
)";
  }

  int listen_ = -1;
  int port_ = 0;
  std::atomic<bool> stop_{false};
  std::thread thread_;
  std::mutex mutex_;
  std::vector<std::string> seen_;
};

// What the engine says about one browser and its context. Owned by Test, which outlives every
// handler that points here.
struct Answer {
  bool success = false;
  std::string text;
};

struct Slot {
  CefRefPtr<CefRequestContext> context;  // null for the default one
  bool context_ready = false;
  CefRefPtr<CefClient> client;
  CefRefPtr<CefBrowser> browser;
  CefRefPtr<CefRegistration> registration;
  bool closed = false;
  std::string title;
  std::string error;
  std::map<int, Answer> answers;  // by message id
  bool raw_seen = false;
  std::string raw_answer;
};

class ContextHandler final : public CefRequestContextHandler {
 public:
  explicit ContextHandler(Slot* slot) : slot_(slot) {}

  void OnRequestContextInitialized(CefRefPtr<CefRequestContext>) override {
    slot_->context_ready = true;
  }

 private:
  Slot* slot_;

  IMPLEMENT_REFCOUNTING(ContextHandler);
};

class TestClient final : public CefClient,
                         public CefLifeSpanHandler,
                         public CefDisplayHandler,
                         public CefLoadHandler {
 public:
  explicit TestClient(Slot* slot) : slot_(slot) {}

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }

  bool OnBeforePopup(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, int, const CefString&,
                     const CefString&, cef_window_open_disposition_t, bool, const CefPopupFeatures&,
                     CefWindowInfo&, CefRefPtr<CefClient>&, CefBrowserSettings&,
                     CefRefPtr<CefDictionaryValue>&, bool*) override {
    return true;
  }
  // There is no DoClose: CEF closes the browser's own window, as the engine does.
  void OnBeforeClose(CefRefPtr<CefBrowser>) override { slot_->closed = true; }

  void OnTitleChange(CefRefPtr<CefBrowser>, const CefString& title) override {
    slot_->title = title.ToString();
  }

  void OnLoadError(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame, ErrorCode code,
                   const CefString& text, const CefString& url) override {
    if (!frame->IsMain()) return;
    slot_->error = Format("load error %d %s for %s", static_cast<int>(code),
                          text.ToString().c_str(), url.ToString().c_str());
  }

 private:
  Slot* slot_;

  IMPLEMENT_REFCOUNTING(TestClient);
};

class Observer final : public CefDevToolsMessageObserver {
 public:
  explicit Observer(Slot* slot) : slot_(slot) {}

  // The answer to the raw message comes here, which is told to say no for the others.
  bool OnDevToolsMessage(CefRefPtr<CefBrowser>, const void* message, size_t size) override {
    const CefRefPtr<CefValue> value = CefParseJSON(message, size, JSON_PARSER_RFC);
    if (!value || value->GetType() != VTYPE_DICTIONARY) return false;
    const CefRefPtr<CefDictionaryValue> dictionary = value->GetDictionary();
    if (!dictionary->HasKey("id") || dictionary->GetType("id") != VTYPE_INT ||
        dictionary->GetInt("id") != kRawId) {
      return false;
    }
    slot_->raw_answer.assign(static_cast<const char*>(message), size);
    slot_->raw_seen = true;
    return true;
  }

  void OnDevToolsMethodResult(CefRefPtr<CefBrowser>, int message_id, bool success,
                              const void* result, size_t size) override {
    Answer& answer = slot_->answers[message_id];
    answer.success = success;
    if (result) answer.text.assign(static_cast<const char*>(result), size);
  }

 private:
  Slot* slot_;

  IMPLEMENT_REFCOUNTING(Observer);
};

enum class Verdict { kWaiting, kOk, kFail };
enum class Expect { kNothing, kBlocked, kNotBlocked };
enum class Stage { kContexts, kSteps, kClosing };

class Test {
 public:
  Test(bool cdp, bool log) : cdp_(cdp), log_(log) {}

  int Run();

 private:
  struct Step {
    std::string name;
    std::function<void()> begin;
    std::function<Verdict()> poll;
  };

  bool OpenDisplay();
  bool WriteFiles();
  void BuildSteps();
  void AddPage(size_t context, const char* label, const std::string& query, Expect expect);
  std::string PageUrl(const std::string& query) const;
  void Navigate(size_t context, const std::string& query);
  std::string Installed(size_t context) const;
  Verdict PollPage(size_t context, const char* label, const std::string& query, Expect expect);
  void BeginLoad(size_t context);
  void StartAttach(size_t context);
  Verdict PollLoad(size_t context);

  void Setup();
  Verdict PollContexts();
  bool CreateBrowsers();
  void Tick();
  void BeginStep();
  void BeginClosing();
  void CloseTick();

  bool cdp_;
  bool log_;
  UiThread ui_;
  Display* display_ = nullptr;
  Window top_ = 0;
  std::filesystem::path root_;
  Server server_;
  std::unique_ptr<Environment> environment_;
  std::array<Slot, kContextCount> slots_;
  std::vector<Step> steps_;
  size_t index_ = 0;
  Stage stage_ = Stage::kContexts;
  Clock::time_point step_start_;
  Clock::time_point closing_start_;
  std::string detail_;
  bool all_ok_ = true;
  // The loading of the extension through DevTools.
  int load_phase_ = 0;
  int wait_id_ = 0;
  Clock::time_point load_deadline_;
};

bool Test::OpenDisplay() {
  display_ = XOpenDisplay(nullptr);
  if (!display_) {
    const char* name = std::getenv("DISPLAY");
    std::printf("FAIL setup: cannot open the X display (DISPLAY=%s)\n", name ? name : "unset");
    return false;
  }
  top_ = XCreateSimpleWindow(display_, DefaultRootWindow(display_), 0, 0, 1500, 520, 0, 0,
                             WhitePixel(display_, DefaultScreen(display_)));
  XStoreName(display_, top_, "cef_extension");
  XMapWindow(display_, top_);
  XSync(display_, False);
  return true;
}

bool Test::WriteFiles() {
  char pattern[] = "/tmp/sill-cef-extension-XXXXXX";
  if (!mkdtemp(pattern)) {
    std::printf("FAIL setup: cannot make a folder in /tmp: %s\n", std::strerror(errno));
    return false;
  }
  root_ = pattern;
  std::error_code error;
  std::filesystem::create_directories(root_ / "ext", error);
  const struct {
    const char* file;
    const char* text;
  } files[] = {
      {"manifest.json",
       R"({"manifest_version":3,"name":"Sill test blocking","version":"1.0",)"
       R"("permissions":["declarativeNetRequest"],"host_permissions":["<all_urls>"],)"
       R"("content_scripts":[{"matches":["<all_urls>"],"css":["hide.css"],"all_frames":true}],)"
       R"("declarative_net_request":{"rule_resources":[{"id":"rules","enabled":true,)"
       R"("path":"rules.json"}]}})"},
      {"rules.json", R"([{"id":1,"priority":1,"action":{"type":"block"},)"
                     R"("condition":{"urlFilter":"/ads.js","resourceTypes":["script"]}}])"},
      {"hide.css", ".advert { display: none !important }\n"},
  };
  for (const auto& file : files) {
    std::ofstream out(root_ / "ext" / file.file);
    out << file.text;
    if (!out) {
      std::printf("FAIL setup: cannot write %s\n", (root_ / "ext" / file.file).c_str());
      return false;
    }
  }
  return true;
}

std::string Test::PageUrl(const std::string& query) const {
  return Format("http://127.0.0.1:%d/?%s", server_.port(), query.c_str());
}

void Test::Navigate(size_t context, const std::string& query) {
  Slot& slot = slots_[context];
  slot.title.clear();
  slot.error.clear();
  slot.browser->GetMainFrame()->LoadURL(PageUrl(query));
}

std::string Field(const std::string& title, const std::string& key) {
  const size_t at = title.find(key);
  if (at == std::string::npos) return "?";
  const size_t start = at + key.size();
  return title.substr(start, title.find(' ', start) - start);
}

// What the profile of the context knows of the extension, so a page that was not blocked says why.
std::string Test::Installed(size_t context) const {
  const CefRefPtr<CefRequestContext> profile =
      slots_[context].context ? slots_[context].context : CefRequestContext::GetGlobalContext();
  const CefRefPtr<CefValue> value = profile->GetPreference("extensions.settings");
  if (!value || value->GetType() != VTYPE_DICTIONARY) return "no extension settings";
  const CefRefPtr<CefDictionaryValue> all = value->GetDictionary();
  CefDictionaryValue::KeyList ids;
  all->GetKeys(ids);
  for (const CefString& id : ids) {
    if (all->GetType(id) != VTYPE_DICTIONARY) continue;
    const CefRefPtr<CefDictionaryValue> entry = all->GetDictionary(id);
    if (entry->GetType("path") != VTYPE_STRING ||
        entry->GetString("path").ToString() != (root_ / "ext").string()) {
      continue;
    }
    std::string text = "installed, " + id.ToString();
    for (const char* key : {"location", "disable_reasons", "incognito"}) {
      if (!entry->HasKey(key)) continue;
      const CefString json = CefWriteJSON(entry->GetValue(key), JSON_WRITER_DEFAULT);
      text += Format(" %s=%s", key, json.ToString().c_str());
    }
    return text;
  }
  return "not installed";
}

Verdict Test::PollPage(size_t context, const char* label, const std::string& query, Expect expect) {
  const Slot& slot = slots_[context];
  if (!slot.title.starts_with(query + " ads=")) {
    detail_ = Format("no report yet, title \"%s\"%s%s", slot.title.c_str(),
                     slot.error.empty() ? "" : ", ", slot.error.c_str());
    return Verdict::kWaiting;
  }
  const std::string ads = Field(slot.title, "ads=");
  const std::string ok = Field(slot.title, "ok=");
  const std::string css = Field(slot.title, "css=");
  const bool saw = server_.Saw("/ads.js?" + query);
  std::printf("result %s %s: ads=%s ok=%s css=%s (server saw ads.js: %s)\n", label,
              kContextNames[context], ads.c_str(), ok.c_str(), css.c_str(), saw ? "yes" : "no");
  std::printf("  extension in this context: %s\n", Installed(context).c_str());
  detail_ = Format("title \"%s\"", slot.title.c_str());
  if (ok != "loaded") {
    detail_ += ", ok.js did not load";
    return Verdict::kFail;
  }
  if ((ads == "loaded") != saw) {
    detail_ += ", the title and the server disagree about ads.js";
    return Verdict::kFail;
  }
  if (expect == Expect::kBlocked && (ads != "blocked" || css != "none")) {
    detail_ += ", the default context should block ads.js and hide the advert";
    return Verdict::kFail;
  }
  if (expect == Expect::kNotBlocked && ads != "loaded") {
    detail_ += ", the control should not block ads.js";
    return Verdict::kFail;
  }
  return Verdict::kOk;
}

void Test::AddPage(size_t context, const char* label, const std::string& query, Expect expect) {
  steps_.push_back(
      {Format("%s, %s context", label, kContextNames[context]),
       [this, context, query] { Navigate(context, query); },
       [this, context, label, query, expect] { return PollPage(context, label, query, expect); }});
}

// Asks for the extension in the context of the browser, through its own DevTools host.
void Test::BeginLoad(size_t context) {
  Slot& slot = slots_[context];
  slot.answers.clear();
  slot.raw_seen = false;
  slot.raw_answer.clear();
  const CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  params->SetString("path", CefString((root_ / "ext").string()));
  params->SetBool("enableInIncognito", true);
  load_phase_ = 0;
  wait_id_ = slot.browser->GetHost()->ExecuteDevToolsMethod(0, "Extensions.loadUnpacked", params);
  load_deadline_ = Clock::now() + kAnswerLimit;
  std::printf("  [%6.2fs] Extensions.loadUnpacked asked, message id %d\n", Seconds(), wait_id_);
}

void Test::StartAttach(size_t context) {
  Slot& slot = slots_[context];
  load_phase_ = 1;
  wait_id_ = slot.browser->GetHost()->ExecuteDevToolsMethod(0, "Target.attachToBrowserTarget",
                                                            CefDictionaryValue::Create());
  load_deadline_ = Clock::now() + kAnswerLimit;
  std::printf("  [%6.2fs] refused, Target.attachToBrowserTarget asked, message id %d\n", Seconds(),
              wait_id_);
}

Verdict Test::PollLoad(size_t context) {
  Slot& slot = slots_[context];
  detail_ = "the extension was asked for";
  if (load_phase_ == 3) {
    // The rules and the style sheet reach the pages a moment after the answer.
    return Clock::now() >= load_deadline_ ? Verdict::kOk : Verdict::kWaiting;
  }
  const bool timeout = Clock::now() >= load_deadline_;
  if (load_phase_ == 0) {
    if (wait_id_ == 0) {
      std::printf("  ExecuteDevToolsMethod gave 0 for Extensions.loadUnpacked\n");
      StartAttach(context);
      return Verdict::kWaiting;
    }
    const auto answer = slot.answers.find(wait_id_);
    if (answer != slot.answers.end()) {
      std::printf("  Extensions.loadUnpacked: success=%d answer=%s\n", answer->second.success,
                  Clip(answer->second.text).c_str());
      if (answer->second.success) {
        load_phase_ = 3;
        load_deadline_ = Clock::now() + kSettle;
      } else {
        StartAttach(context);
      }
    } else if (timeout) {
      std::printf("  Extensions.loadUnpacked: no answer in 5 s\n");
      return Verdict::kOk;
    }
    return Verdict::kWaiting;
  }
  if (load_phase_ == 1) {
    if (wait_id_ == 0) {
      std::printf("  ExecuteDevToolsMethod gave 0 for Target.attachToBrowserTarget\n");
      return Verdict::kOk;
    }
    const auto answer = slot.answers.find(wait_id_);
    if (answer == slot.answers.end()) {
      if (!timeout) return Verdict::kWaiting;
      std::printf("  Target.attachToBrowserTarget: no answer in 5 s\n");
      return Verdict::kOk;
    }
    std::printf("  Target.attachToBrowserTarget: success=%d answer=%s\n", answer->second.success,
                Clip(answer->second.text).c_str());
    std::string session;
    const CefRefPtr<CefValue> value =
        CefParseJSON(answer->second.text.data(), answer->second.text.size(), JSON_PARSER_RFC);
    if (value && value->GetType() == VTYPE_DICTIONARY) {
      session = value->GetDictionary()->GetString("sessionId").ToString();
    }
    if (session.empty()) {
      std::printf("  no sessionId, the extension was not asked for\n");
      return Verdict::kOk;
    }
    const std::string message = Format(
        "{\"id\":%d,\"sessionId\":\"%s\",\"method\":\"Extensions.loadUnpacked\","
        "\"params\":{\"path\":\"%s\",\"enableInIncognito\":true}}",
        kRawId, JsonEscape(session).c_str(), JsonEscape((root_ / "ext").string()).c_str());
    const bool sent = slot.browser->GetHost()->SendDevToolsMessage(message.data(), message.size());
    std::printf("  raw Extensions.loadUnpacked with the session sent: %s\n", sent ? "yes" : "no");
    if (!sent) return Verdict::kOk;
    load_phase_ = 2;
    load_deadline_ = Clock::now() + kAnswerLimit;
    return Verdict::kWaiting;
  }
  if (slot.raw_seen) {
    std::printf("  raw Extensions.loadUnpacked answer: %s\n", Clip(slot.raw_answer).c_str());
    load_phase_ = 3;
    load_deadline_ = Clock::now() + kSettle;
  } else if (timeout) {
    std::printf("  raw Extensions.loadUnpacked: no answer in 5 s\n");
    return Verdict::kOk;
  }
  return Verdict::kWaiting;
}

void Test::BuildSteps() {
  if (!cdp_) {
    // The engine reads the rules from disk after its profiles are ready, and tells nobody.
    steps_.push_back({"the extension settles", [] {},
                      [this] {
                        return Clock::now() - step_start_ >= kSettle ? Verdict::kOk
                                                                     : Verdict::kWaiting;
                      }});
  }
  for (size_t context = 0; context < kContextCount; ++context) {
    const std::string name = kContextNames[context];
    if (!cdp_) {
      AddPage(context, "switch", "switch-" + name,
              context == 0 ? Expect::kBlocked : Expect::kNothing);
      continue;
    }
    AddPage(context, "cdp-before", "cdp-" + name + "-before",
            context == 0 ? Expect::kNotBlocked : Expect::kNothing);
    steps_.push_back({Format("extension through DevTools, %s context", name.c_str()),
                      [this, context] { BeginLoad(context); },
                      [this, context] { return PollLoad(context); }});
    AddPage(context, "cdp-after", "cdp-" + name + "-after", Expect::kNothing);
  }
}

// The default context is the global one; the others are made here and tell when they can be used.
void Test::Setup() {
  const std::filesystem::path second = root_ / "data" / "engine" / "Second";
  for (size_t context = 1; context < kContextCount; ++context) {
    Slot& slot = slots_[context];
    CefRequestContextSettings settings;
    // An empty path is the in-memory context.
    if (context == 1) CefString(&settings.cache_path) = CefString(second.string());
    slot.context = CefRequestContext::CreateContext(settings, new ContextHandler(&slot));
    if (!slot.context) {
      std::printf("FAIL setup: the %s context cannot be made\n", kContextNames[context]);
      all_ok_ = false;
      BeginClosing();
      return;
    }
  }
  slots_[0].context_ready = true;
  stage_ = Stage::kContexts;
  step_start_ = Clock::now();
  Tick();
}

Verdict Test::PollContexts() {
  detail_ = "contexts ready:";
  bool all = true;
  for (size_t context = 0; context < kContextCount; ++context) {
    detail_ +=
        Format(" %s %s", kContextNames[context], slots_[context].context_ready ? "yes" : "no");
    all = all && slots_[context].context_ready;
  }
  return all ? Verdict::kOk : Verdict::kWaiting;
}

bool Test::CreateBrowsers() {
  for (size_t context = 0; context < kContextCount; ++context) {
    Slot& slot = slots_[context];
    slot.client = new TestClient(&slot);
    CefWindowInfo info;
    info.SetAsChild(top_, CefRect(10 + static_cast<int>(context) * 490, 10, 480, 500));
    info.runtime_style = CEF_RUNTIME_STYLE_CHROME;
    CefBrowserSettings settings;
    slot.browser = CefBrowserHost::CreateBrowserSync(info, slot.client, CefString(), settings,
                                                     nullptr, slot.context);
    if (!slot.browser) {
      std::printf("FAIL setup: no browser in the %s context\n", kContextNames[context]);
      return false;
    }
    if (cdp_)
      slot.registration = slot.browser->GetHost()->AddDevToolsMessageObserver(new Observer(&slot));
  }
  return true;
}

void Test::BeginStep() {
  step_start_ = Clock::now();
  detail_.clear();
  std::printf("step %zu: %s\n", index_ + 1, steps_[index_].name.c_str());
  steps_[index_].begin();
}

void Test::Tick() {
  if (stage_ == Stage::kClosing) {
    CloseTick();
    return;
  }
  const bool contexts = stage_ == Stage::kContexts;
  Verdict verdict = contexts ? PollContexts() : steps_[index_].poll();
  if (verdict == Verdict::kWaiting && Clock::now() - step_start_ > kStepLimit) {
    detail_ += " (gave up after 30 s)";
    verdict = Verdict::kFail;
  }
  if (verdict == Verdict::kWaiting) {
    ui_.PostDelayed(20, [this] { Tick(); });
    return;
  }
  const char* name = contexts ? "contexts" : steps_[index_].name.c_str();
  std::printf("%s %zu %s: %s\n", verdict == Verdict::kOk ? "ok  " : "FAIL",
              contexts ? 0 : index_ + 1, name, detail_.c_str());
  if (verdict == Verdict::kFail) {
    all_ok_ = false;
    BeginClosing();
    return;
  }
  if (contexts) {
    if (!CreateBrowsers()) {
      all_ok_ = false;
      BeginClosing();
      return;
    }
    stage_ = Stage::kSteps;
    index_ = 0;
  } else if (++index_ == steps_.size()) {
    BeginClosing();
    return;
  }
  BeginStep();
  ui_.Post([this] { Tick(); });
}

// The browsers go first, with nothing left that points at them; then the engine is stopped.
void Test::BeginClosing() {
  stage_ = Stage::kClosing;
  closing_start_ = Clock::now();
  for (Slot& slot : slots_) {
    slot.registration = nullptr;
    if (slot.browser) slot.browser->GetHost()->CloseBrowser(true);
  }
  ui_.Post([this] { CloseTick(); });
}

void Test::CloseTick() {
  bool open = false;
  for (const Slot& slot : slots_) open = open || (slot.browser && !slot.closed);
  if (open && Clock::now() - closing_start_ < std::chrono::seconds(15)) {
    ui_.PostDelayed(20, [this] { CloseTick(); });
    return;
  }
  if (open) {
    std::printf("FAIL closing: a browser did not reach OnBeforeClose in 15 s\n");
    all_ok_ = false;
  }
  for (Slot& slot : slots_) {
    slot.browser = nullptr;
    slot.client = nullptr;
    slot.context = nullptr;
  }
  environment_->Stop([this] { ui_.Quit(); });
  ui_.PostDelayed(10000, [this] { ui_.Quit(); });
}

int Test::Run() {
  if (!ui_.Create()) {
    std::printf("FAIL setup: UiThread::Create failed\n");
    return 1;
  }
  if (!OpenDisplay() || !WriteFiles()) return 1;
  if (!server_.Start()) {
    std::printf("FAIL setup: the server cannot listen: %s\n", std::strerror(errno));
    return 1;
  }
  std::printf("load: %s, folder %s, server port %d\n", cdp_ ? "cdp" : "switch", root_.c_str(),
              server_.port());
  Environment::Config config;
  config.ui = &ui_;
  config.user_data_dir = FromUtf8((root_ / "data").string());
  config.switches = {"password-store=basic"};  // no keyring in CI
  config.switches.push_back(cdp_ ? "enable-unsafe-extension-debugging"
                                 : "load-extension=" + (root_ / "ext").string());
  config.log = log_;
  environment_ = std::make_unique<Environment>(std::move(config));
  BuildSteps();
  ui_.Post([this] {
    environment_->Get([this](bool ok) {
      if (!ok) {
        std::printf("FAIL setup: the engine did not start\n");
        all_ok_ = false;
        ui_.Quit();
        return;
      }
      ui_.Post([this] { Setup(); });
    });
  });
  ui_.Run();

  // Nothing of the engine is held by now: every browser, context, client and registration was
  // dropped before Stop, and Stop called back after the last browser was gone.
  std::printf("Run returned, Shutdown\n");
  environment_.reset();
  std::printf("ok   Shutdown returned\n");
  server_.Stop();
  if (display_) XCloseDisplay(display_);
  std::error_code error;
  if (!root_.empty()) std::filesystem::remove_all(root_, error);
  return all_ok_ ? 0 : 1;
}

// Waits for the process that runs the steps, then checks that it left none behind. From outside, as
// the engine's zygotes only end with the process that started them.
int Supervise(pid_t child) {
  int status = 0;
  while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
  }
  bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
  if (WIFSIGNALED(status)) std::printf("FAIL killed by signal %d\n", WTERMSIG(status));
  const auto deadline = Clock::now() + std::chrono::seconds(5);
  std::vector<Process> left;
  for (;;) {
    while (waitpid(-1, nullptr, WNOHANG) > 0) {
    }
    left = Descendants();
    if (left.empty() || Clock::now() >= deadline) break;
    usleep(50 * 1000);
  }
  if (left.empty()) {
    std::printf("ok   no process left\n");
  } else {
    std::printf("FAIL processes still there 5 s after the end: %s\n", Describe(left).c_str());
    ok = false;
  }
  std::printf(ok ? "cef_extension: all ok\n" : "cef_extension: FAILED\n");
  return ok ? 0 : 1;
}

bool IsEngineChild(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], "--type=", 7) == 0) return true;
  }
  return false;
}

}  // namespace
}  // namespace sill

int main(int argc, char** argv) {
  if (!sill::IsEngineChild(argc, argv)) {
    setvbuf(stdout, nullptr, _IONBF, 0);  // a crash must not take the lines before it
    // Processes whose parent ends come to this one, so the check at the end sees them.
    if (prctl(PR_SET_CHILD_SUBREAPER, 1) != 0) {
      std::printf("note: PR_SET_CHILD_SUBREAPER failed: %s\n", std::strerror(errno));
    }
    const pid_t child = fork();
    if (child < 0) {
      std::printf("FAIL setup: fork: %s\n", std::strerror(errno));
      return 1;
    }
    if (child > 0) return sill::Supervise(child);
    prctl(PR_SET_PDEATHSIG, SIGKILL);  // nothing stays if the caller gives up on the supervisor
  }
  const int code = sill::RunEngineProcess(argc, argv);
  if (code >= 0) return code;
  int cdp = -1;
  bool log = false;
  for (int i = 1; i < argc; ++i) {
    const std::string argument = argv[i];
    if (argument == "--load=switch") {
      cdp = 0;
    } else if (argument == "--load=cdp") {
      cdp = 1;
    } else if (argument == "--log") {
      log = true;
    } else {
      std::printf("usage: cef_extension --load=switch|cdp [--log], not \"%s\"\n", argv[i]);
      return 2;
    }
  }
  if (cdp < 0) {
    std::printf("usage: cef_extension --load=switch|cdp [--log]\n");
    return 2;
  }
  sill::Test test(cdp == 1, log);
  return test.Run();
}
