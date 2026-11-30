#include "app/application.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "core/session_codec.h"
#include "core/url_input.h"
#include "platform/file.h"

namespace sill {
namespace {

enum Timer : UINT_PTR { kSaveTimer = 1, kMaintainTimer, kRearmLowMemoryTimer };
constexpr UINT kSaveDelayMs = 1'500;
constexpr UINT kMaintainPeriodMs = 15'000;
constexpr UINT kRearmLowMemoryMs = 5'000;
constexpr ULONG kTimerToleranceMs = 1'000;  // lets Windows batch wake-ups

// End-to-end tests only, see --test-hooks.
constexpr UINT kTestQuery = WM_APP + 100;
constexpr UINT kTestLowMemory = WM_APP + 101;
enum TestQuery : WPARAM {
  kTabs,
  kLive,
  kSuspended,
  kActiveIndex,
  kCommitMb,
  kFieldVisible,
  kStatus,
  kRulesInstalled
};

uint64_t Now() { return GetTickCount64(); }

DiscardLimits LimitsFrom(const Options& options) {
  DiscardLimits limits;
  if (options.budget_mb) limits.budget_mb = *options.budget_mb;
  if (options.suspend_after_ms) {
    limits.suspend_after_ms = std::max<uint64_t>(*options.suspend_after_ms, 1'000);
  }
  return limits;
}

TabHost::Config HostConfigFrom(const Options& options) {
  TabHost::Config config;
  config.user_data_dir = options.data_dir + L"\\WebView2";
  config.blocker_dir = options.data_dir + L"\\Blocker";
  config.limits = LimitsFrom(options);
  config.clock = Now;
  if (!options.filter_lists.empty()) {
    config.filter_lists = options.filter_lists;
  } else if (options.blocking) {
    config.filter_lists = {L"https://easylist.to/easylist/easylist.txt",
                           L"https://easylist.to/easylist/easyprivacy.txt",
                           L"https://pgl.yoyo.org/adservers/"
                           L"serverlist.php?hostformat=adblockplus&showintro=0&mimetype=plaintext",
                           L"https://ublockorigin.github.io/uAssets/filters/filters.min.txt",
                           L"https://ublockorigin.github.io/uAssets/filters/badware.min.txt",
                           L"https://ublockorigin.github.io/uAssets/filters/privacy.min.txt",
                           L"https://ublockorigin.github.io/uAssets/filters/quick-fixes.min.txt",
                           L"https://ublockorigin.github.io/uAssets/filters/unbreak.min.txt"};
  }
  return config;
}

std::optional<Session> LoadSession(const std::wstring& path) {
  const auto data = ReadWholeFile(path);
  return data ? DecodeSession(*data) : std::nullopt;
}

}  // namespace

Application::Application(Options options)
    : options_(std::move(options)),
      session_path_(options_.data_dir + L"\\session.txt"),
      instance_(options_.data_dir),
      model_(Now),
      host_(model_, ui_thread_, HostConfigFrom(options_)),
      window_(model_, host_, options_.data_dir + L"\\Icons") {}

int Application::Run(HINSTANCE instance, int show_command) {
  const std::wstring url =
      options_.url.empty() ? std::wstring() : ResolveInput(options_.url).value_or(L"");
  if (!instance_.Acquire()) {
    instance_.ForwardToOwner(url);
    return 0;
  }
  if (!EnsureDirectory(options_.data_dir) || !ui_thread_.Create(instance)) return 1;

  MainWindow::Callbacks callbacks;
  callbacks.on_command = [this](Command command) { OnCommand(command); };
  callbacks.on_input = [this](const std::wstring& text) { OnInput(text); };
  callbacks.on_remote_url = [this](std::wstring remote) { model_.Add(std::move(remote), true); };
  callbacks.on_closing = [this] { OnClosing(); };
  callbacks.on_message = [this](UINT message, WPARAM wparam, LPARAM, LRESULT* result) {
    return OnMessage(message, wparam, result);
  };
  if (!window_.Create(instance, std::move(callbacks))) return 1;
  instance_.Mark(window_.hwnd());

  // The host reacts first, so the window draws what the engine is already doing.
  model_.AddObserver(&host_);
  model_.AddObserver(&window_);
  model_.AddObserver(this);
  window_.Show(show_command);
  RestoreSession();
  if (!url.empty()) OnInput(url);
  running_ = true;
  ui_thread_.SetLowMemoryCallback([this] { OnLowMemory(); });
  ui_thread_.ArmLowMemory();

  MSG message;
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    // Shortcuts work wherever the focus is inside Sill's own windows.
    if (message.message == WM_KEYDOWN && window_.HandleKey(static_cast<UINT>(message.wParam))) {
      continue;
    }
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  return static_cast<int>(message.wParam);
}

void Application::RestoreSession() {
  auto session = LoadSession(session_path_);
  if (!session) {
    // Keep what could not be read: the next save must not destroy it.
    CopyFileW(session_path_.c_str(), (session_path_ + L".unreadable").c_str(), FALSE);
    session = LoadSession(session_path_ + L".bak");
  }
  if (!session) session.emplace();
  model_.Restore(std::move(session->tabs), session->active);
}

void Application::SaveSession() {
  if (save_pending_) KillTimer(window_.hwnd(), kSaveTimer);
  save_pending_ = false;
  WriteFileAtomic(session_path_, EncodeSession(model_.tabs(), model_.active_index()));
}

void Application::OnTabsChanged() {
  if (!running_) return;
  if (!save_pending_) {
    save_pending_ = true;
    SetCoalescableTimer(window_.hwnd(), kSaveTimer, kSaveDelayMs, nullptr, kTimerToleranceMs);
  }
  const auto pages =
      std::ranges::count_if(model_.tabs(), [](const Tab& t) { return !t.IsBlank(); });
  if (!maintaining_ && pages > 1) {
    maintaining_ = true;
    SetCoalescableTimer(window_.hwnd(), kMaintainTimer, kMaintainPeriodMs, nullptr,
                        kTimerToleranceMs);
  }
}

void Application::OnCommand(Command command) {
  switch (command) {
    case Command::kNewTab: {
      const Tab* active = model_.Find(model_.active_id());
      if (active && active->IsBlank()) {
        window_.ShowField();  // one blank tab is enough
      } else {
        model_.Add({}, true);
      }
      break;
    }
    case Command::kCloseTab:
      model_.Close(model_.active_id());
      break;
    case Command::kReopenTab:
      model_.ReopenClosed();
      break;
    case Command::kNextTab:
      model_.SelectOffset(1);
      break;
    case Command::kPreviousTab:
      model_.SelectOffset(-1);
      break;
    case Command::kFocusField:
      window_.ShowField();
      break;
    case Command::kToggleBlocking:
      host_.ToggleBlocking();
      break;
    case Command::kReload:
      host_.Reload();
      break;
    case Command::kBack:
      host_.GoBack();
      break;
    case Command::kForward:
      host_.GoForward();
      break;
    case Command::kSelectLastTab:
      model_.SelectIndex(model_.tabs().size() - 1);
      break;
    default:
      if (command >= Command::kSelectTab1) {
        model_.SelectIndex(static_cast<size_t>(command) -
                           static_cast<size_t>(Command::kSelectTab1));
      }
  }
}

void Application::OnInput(const std::wstring& text) {
  auto url = ResolveInput(text);
  if (!url) return;
  host_.Navigate(model_.active_id(), std::move(*url));
  window_.HideField();
}

void Application::OnClosing() {
  if (!running_) return;
  running_ = false;
  SaveSession();
  // A menu, move or resize in progress is a loop of its own that would keep the process alive.
  SendMessageW(window_.hwnd(), WM_CANCELMODE, 0, 0);
  ShowWindow(window_.hwnd(), SW_HIDE);
  host_.CloseAll();
  PostQuitMessage(0);
}

void Application::OnLowMemory() {
  host_.Maintain(true);
  SetTimer(window_.hwnd(), kRearmLowMemoryTimer, kRearmLowMemoryMs, nullptr);
}

bool Application::OnTimer(UINT_PTR timer) {
  switch (timer) {
    case kSaveTimer:
      SaveSession();
      return true;
    case kMaintainTimer:
      host_.Maintain(false);
      if (host_.live_count() < 2) {
        KillTimer(window_.hwnd(), kMaintainTimer);
        maintaining_ = false;
      }
      return true;
    case kRearmLowMemoryTimer:
      KillTimer(window_.hwnd(), kRearmLowMemoryTimer);
      ui_thread_.ArmLowMemory();
      return true;
    default:
      return false;
  }
}

bool Application::OnMessage(UINT message, WPARAM wparam, LRESULT* result) {
  if (message == WM_TIMER) return OnTimer(wparam);
  return options_.test_hooks && OnTestMessage(message, wparam, result);
}

bool Application::OnTestMessage(UINT message, WPARAM wparam, LRESULT* result) {
  if (message == kTestLowMemory) {
    host_.Maintain(true);
    return true;
  }
  if (message != kTestQuery) return false;
  switch (wparam) {
    case kTabs:
      *result = static_cast<LRESULT>(model_.tabs().size());
      break;
    case kLive:
      *result = static_cast<LRESULT>(host_.live_count());
      break;
    case kSuspended:
      *result = static_cast<LRESULT>(host_.suspended_count());
      break;
    case kActiveIndex:
      *result = static_cast<LRESULT>(model_.active_index());
      break;
    case kCommitMb:
      *result = static_cast<LRESULT>(host_.CommitMb());
      break;
    case kRulesInstalled:
      *result = host_.rules_installed();
      break;
    case kFieldVisible:
      *result = window_.field_visible();
      break;
    case kStatus:
      *result = static_cast<LRESULT>(host_.ActiveStatus());
      break;
    default:
      return false;
  }
  return true;
}

}  // namespace sill
