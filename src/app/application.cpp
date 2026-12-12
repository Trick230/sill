#include "app/application.h"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <utility>

#include "app/browser_window.h"
#include "app/install.h"
#include "core/path.h"
#include "core/url_input.h"
#include "engine/environment.h"
#include "platform/file.h"
#include "platform/shell.h"

namespace sill {
namespace {

constexpr UINT kRearmLowMemoryMs = 5'000;

}  // namespace

Application::Shared::Shared(Options given, Application& app)
    : options(std::move(given)),
      settings_path(JoinPath(options.data_dir, L"settings.txt")),
      settings(DecodeSettings(ReadWholeFile(settings_path).value_or(""))),
      spaces_path(JoinPath(options.data_dir, L"spaces.txt")),
      next_path(JoinPath(options.data_dir, L"spaces-next.txt")),
      erase_path(JoinPath(options.data_dir, L"spaces-erase.txt")),
      instance(options.data_dir),
      downloads(ui_thread, JoinPath(options.data_dir, L"downloads.txt")),
      engine(ui_thread, app.EngineConfig(options, settings)),
      updater(ui_thread) {}

Application::Application(Options options) : shared_(std::move(options), *this) {}

Application::~Application() = default;

Engine::Config Application::EngineConfig(const Options& options, const Settings& settings) {
  Engine::Config config;
  config.user_data_dir = JoinPath(options.data_dir, L"WebView2");
  config.blocker_dir = JoinPath(options.data_dir, L"Blocker");
  config.extensions_dir = JoinPath(options.data_dir, L"Extensions");
  config.on_extensions = [this] {
    // Not inside the engine's own call.
    shared_.ui_thread.Post([this] {
      for (BrowserWindow* window : Open()) window->OnExtensionsChanged();
    });
  };
  config.on_gone = [this] { shared_.downloads.OnEngineGone(); };
  const std::wstring zoom_path = JoinPath(options.data_dir, L"zoom.txt");
  config.zoom = SiteZoom::Decode(ReadWholeFile(zoom_path).value_or(""));
  config.on_zoom = [zoom_path](const SiteZoom& zoom) { WriteFileAtomic(zoom_path, zoom.Encode()); };
  if (!options.filter_lists.empty()) {
    config.filter_lists = options.filter_lists;
    config.trusted_lists = options.trusted_lists;
  } else if (options.blocking && settings.blocking) {
    config.filter_lists = ListAddresses(settings);
  }
  config.user_filters = UserFiltersPath(options);
  return config;
}

void Application::LoadSpaces() {
  // A number that was used is never given again, so a file that cannot be read is not the end.
  const auto read = [](const std::wstring& path) {
    const auto data = ReadWholeFile(path);
    return data && data->starts_with("sill-spaces 1") ? data : std::nullopt;
  };
  const std::wstring& path = shared_.spaces_path;
  auto data = read(path);
  if (!data && FileExists(path)) {
    CopyFileW(path.c_str(), (path + L".unreadable").c_str(), FALSE);
  }
  if (!data) data = read(path + L".bak");
  if (data) shared_.spaces = Spaces::Decode(*data);
  const std::string highest = ReadWholeFile(shared_.next_path).value_or("");
  shared_.spaces.SkipTo(static_cast<uint32_t>(std::strtoul(highest.c_str(), nullptr, 10)));
}

void Application::StartUpdater() {
  constexpr unsigned kDelayMs = 60'000;  // not while Sill starts
  constexpr unsigned kTestDelayMs = 500;
  const Options& options = shared_.options;
  const bool test = options.test_hooks && options.data_dir != DefaultDataDir();
  const std::wstring url = test ? options.update_url : Updater::BuiltInUrl();
  if (url.empty()) return;
  shared_.updater.Start(
      {.url = url,
       .key = test ? ReadWholeFile(options.update_key).value_or("") : Updater::BuiltInKey(),
       .places = options.test_hooks ? TestPlaces(options.data_dir) : UserPlaces(),
       .mark = JoinPath(options.data_dir, L"update-checked.txt"),
       .delay_ms = test ? kTestDelayMs : kDelayMs,
       .arguments =
           test ? L"--test-hooks \"--data-dir=" + options.data_dir + L"\"" : std::wstring(),
       .on_ready = [this] {
         for (BrowserWindow* window : Open()) window->OnUpdateReady();
       }});
}

void Application::ConnectDownloads() {
  Downloads& downloads = shared_.downloads;
  downloads.SetEngineList([this](TabId id, Downloads::EngineList how) {
    BrowserWindow* window = WindowOfTab(id);
    return window && window->ShowEngineDownloads(id, how);
  });
  downloads.SetChanged([this] {
    for (BrowserWindow* window : Open()) window->OnDownloadsChanged();
  });
  downloads.SetStarted([this] {
    // So that it is seen to start, wherever the user is. Not inside the engine's call.
    shared_.ui_thread.Post([this] {
      if (BrowserWindow* window = FrontWindow()) window->OnDownloadStarted();
    });
  });
  downloads.Configure(shared_.settings.download_dir, shared_.settings.ask_where);
}

int Application::Run(HINSTANCE instance, int show_command) {
  instance_ = instance;
  const Options& options = shared_.options;
  const std::wstring url =
      options.url.empty()
          ? std::wstring()
          : ResolveInput(options.url, shared_.settings.Engine().prefix).value_or(L"");
  if (!shared_.instance.Acquire()) {
    shared_.instance.ForwardToOwner(url);
    return 0;
  }
  if (!EnsureDirectory(options.data_dir) || !shared_.ui_thread.Create()) return 1;
  LoadSpaces();
  ConnectDownloads();
  OpenWindow(shared_.spaces.active().id, show_command);
  BrowserWindow* first = FrontWindow();
  if (!first) return 1;
  first->TidyFiles();
  RestoreWindows();
  // The others came after it, and would be over it.
  SetWindowPos(first->hwnd(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  if (!url.empty()) first->OnInput(url);
  StartUpdater();
  shared_.ui_thread.SetLowMemoryCallback([this] { OnLowMemory(); });
  shared_.ui_thread.ArmLowMemory();

  MSG message;
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    // Shortcuts work wherever the focus is inside Sill's own windows.
    if (message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN) {
      BrowserWindow* window = WindowAt(message.hwnd);
      if (window && window->HandleKey(static_cast<UINT>(message.wParam),
                                      (HIWORD(message.lParam) & KF_REPEAT) != 0)) {
        continue;
      }
    }
    TranslateMessage(&message);
    for (const auto& window : windows_) window->SetDispatching(true);
    DispatchMessageW(&message);
    for (const auto& window : windows_) window->SetDispatching(false);
  }
  const int code = static_cast<int>(message.wParam);
  // Closed while the engine starts: what it answers is closed too, and it ends with Sill.
  constexpr uint64_t kMostMs = 5'000;
  const uint64_t from = GetTickCount64();
  while (IsEngineStarting() && GetTickCount64() - from < kMostMs) {
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
  }
  if (!shared_.ending) shared_.updater.Apply();
  return code;
}

void Application::OnLowMemory() {
  for (BrowserWindow* window : Open()) window->OnLowMemory();
  shared_.ui_thread.PostDelayed(kRearmLowMemoryMs, [this] { shared_.ui_thread.ArmLowMemory(); });
}

std::vector<BrowserWindow*> Application::Open() const {
  std::vector<BrowserWindow*> open;
  for (const auto& window : windows_) {
    if (window->running()) open.push_back(window.get());
  }
  return open;
}

BrowserWindow* Application::FrontWindow() const {
  if (front_) return front_;
  const std::vector<BrowserWindow*> open = Open();
  return open.empty() ? nullptr : open.back();
}

BrowserWindow* Application::WindowAt(HWND hwnd) const {
  const HWND root = GetAncestor(hwnd, GA_ROOTOWNER);
  for (BrowserWindow* window : Open()) {
    if (window->hwnd() == root) return window;
  }
  return FrontWindow();
}

BrowserWindow* Application::WindowOf(SpaceId space) const {
  for (BrowserWindow* window : Open()) {
    if (window->HasSpace(space)) return window;
  }
  return nullptr;
}

BrowserWindow* Application::WindowOfTab(TabId id) const {
  for (BrowserWindow* window : Open()) {
    if (window->HasTab(id)) return window;
  }
  return nullptr;
}

bool Application::IsLast(const BrowserWindow* window) const {
  const std::vector<BrowserWindow*> open = Open();
  return open.size() == 1 && open.front() == window;
}

void Application::OpenWindow(SpaceId space, int show_command) {
  // The window that shows it goes to another one first, and stays as it is when there is none.
  BrowserWindow* from = WindowOf(space);
  if (from && from->home_space() == space && !from->LeaveSpace()) return;
  auto made = std::make_unique<BrowserWindow>(*this);
  if (!made->Create(instance_)) return;
  BrowserWindow& window = *made;
  windows_.push_back(std::move(made));
  window.Start(space, show_command);
  if (show_command != SW_SHOWNOACTIVATE) OnWindowActivated(&window);
  SaveWindows();
}

void Application::RestoreWindows() {
  const std::string listed =
      shared_.settings.restore_session ? ReadWholeFile(WindowsPath()).value_or("") : "";
  for (size_t from = 0; from < listed.size();) {
    const auto space = static_cast<SpaceId>(std::strtoul(listed.c_str() + from, nullptr, 10));
    if (shared_.spaces.FindSpace(space) && !WindowOf(space)) OpenWindow(space, SW_SHOWNOACTIVATE);
    const size_t end = listed.find('\n', from);
    from = end == std::string::npos ? listed.size() : end + 1;
  }
  starting_ = false;
  SaveWindows();
}

void Application::SaveWindows() {
  // Windows ends Sill one window at a time, and they all come back.
  if (starting_ || shared_.ending) return;
  std::string open;
  for (const BrowserWindow* window : Open()) open += std::to_string(window->home_space()) + "\n";
  if (ReadWholeFile(WindowsPath()) != open) WriteFileAtomic(WindowsPath(), open);
}

void Application::OnWindowActivated(BrowserWindow* window) {
  front_ = window;
  shared_.downloads.Attach(window->hwnd());
  shared_.spaces.SetActive(window->home_space());
}

void Application::OnWindowClosed(BrowserWindow* window) {
  if (front_ == window) front_ = nullptr;
  BrowserWindow* next = FrontWindow();
  if (!next) {
    PostQuitMessage(0);
    return;
  }
  OnWindowActivated(next);
  SaveWindows();
  next->SaveSpaces();
}

}  // namespace sill
