#include "app/application.h"

#include <cstdlib>
#include <optional>
#include <utility>

#include "app/browser_window.h"
#include "app/install.h"
#include "core/url_input.h"
#include "engine/environment.h"
#include "platform/file.h"
#include "platform/shell.h"

namespace sill {

Application::Shared::Shared(Options given, Application& app)
    : options(std::move(given)),
      settings_path(options.data_dir + L"\\settings.txt"),
      settings(DecodeSettings(ReadWholeFile(settings_path).value_or(""))),
      spaces_path(options.data_dir + L"\\spaces.txt"),
      next_path(options.data_dir + L"\\spaces-next.txt"),
      erase_path(options.data_dir + L"\\spaces-erase.txt"),
      instance(options.data_dir),
      downloads(ui_thread, options.data_dir + L"\\downloads.txt"),
      engine(ui_thread, app.EngineConfig(options, settings)),
      updater(ui_thread) {}

Application::Application(Options options) : shared_(std::move(options), *this) {}

Application::~Application() = default;

Engine::Config Application::EngineConfig(const Options& options, const Settings& settings) {
  Engine::Config config;
  config.user_data_dir = options.data_dir + L"\\WebView2";
  config.blocker_dir = options.data_dir + L"\\Blocker";
  config.extensions_dir = options.data_dir + L"\\Extensions";
  config.on_extensions = [this] {
    // Not inside the engine's own call.
    shared_.ui_thread.Post([this] {
      if (window_) window_->OnExtensionsChanged();
    });
  };
  const std::wstring zoom_path = options.data_dir + L"\\zoom.txt";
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
       .mark = options.data_dir + L"\\update-checked.txt",
       .delay_ms = test ? kTestDelayMs : kDelayMs,
       .arguments =
           test ? L"--test-hooks \"--data-dir=" + options.data_dir + L"\"" : std::wstring(),
       .on_ready = [this] { window_->OnUpdateReady(); }});
}

void Application::ConnectDownloads() {
  Downloads& downloads = shared_.downloads;
  downloads.Attach(window_->hwnd());
  downloads.SetEngineList([this](TabId id, Downloads::EngineList how) {
    return window_->running() && window_->ShowEngineDownloads(id, how);
  });
  downloads.SetChanged([this] { window_->OnDownloadsChanged(); });
  downloads.SetStarted([this] {
    // So that it is seen to start, wherever the user is. Not inside the engine's call.
    shared_.ui_thread.Post([this] { window_->OnDownloadStarted(); });
  });
  downloads.Configure(shared_.settings.download_dir, shared_.settings.ask_where);
}

int Application::Run(HINSTANCE instance, int show_command) {
  const Options& options = shared_.options;
  const std::wstring url =
      options.url.empty()
          ? std::wstring()
          : ResolveInput(options.url, shared_.settings.Engine().prefix).value_or(L"");
  if (!shared_.instance.Acquire()) {
    shared_.instance.ForwardToOwner(url);
    return 0;
  }
  if (!EnsureDirectory(options.data_dir) || !shared_.ui_thread.Create(instance)) return 1;
  LoadSpaces();
  window_ = std::make_unique<BrowserWindow>(*this);
  if (!window_->Create(instance)) return 1;
  ConnectDownloads();
  window_->Start(show_command, url);
  StartUpdater();
  shared_.ui_thread.SetLowMemoryCallback([this] { window_->OnLowMemory(); });
  shared_.ui_thread.ArmLowMemory();

  MSG message;
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    // Shortcuts work wherever the focus is inside Sill's own windows.
    if ((message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN) &&
        window_->HandleKey(static_cast<UINT>(message.wParam),
                           (HIWORD(message.lParam) & KF_REPEAT) != 0)) {
      continue;
    }
    TranslateMessage(&message);
    window_->SetDispatching(true);
    DispatchMessageW(&message);
    window_->SetDispatching(false);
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

}  // namespace sill
