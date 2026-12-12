#include "engine/webview2/environment.h"

#include <windows.h>

#include <psapi.h>

#include "engine/webview2/engine_controller.h"
#include "engine/webview2/environment_options.h"
#include "platform/handle.h"

namespace sill {
namespace {

int starting = 0;  // what the engine was asked to make and did not answer about yet

}  // namespace

void Environment::Get(ReadyCallback callback) {
  if (environment_) {
    callback(environment_.get());
    return;
  }
  waiting_.push_back(std::move(callback));
  if (waiting_.size() > 1) return;  // already starting
  auto handler = SILL_CALLBACK(CreateCoreWebView2EnvironmentCompletedHandler,
                               [this](HRESULT result, ICoreWebView2Environment* environment) {
                                 --starting;
                                 Finish(SUCCEEDED(result) ? environment : nullptr);
                               });
  const auto options = MakeEnvironmentOptions();
  ++starting;
  const HRESULT result = CreateCoreWebView2EnvironmentWithOptions(nullptr, user_data_dir_.c_str(),
                                                                  options.get(), handler.get());
  if (FAILED(result)) {
    --starting;
    Finish(nullptr);
  }
}

bool IsEngineStarting() { return starting > 0; }

std::wstring EngineVersion() {
  CoString version;
  if (FAILED(GetAvailableCoreWebView2BrowserVersionString(nullptr, version.Out()))) return {};
  const std::wstring text = version.c_str();
  return text.substr(0, text.find(L' '));
}

HRESULT CreateController(ICoreWebView2Environment* environment, HWND parent,
                         const std::wstring& store,
                         ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* asked) {
  const auto done = ComPtr<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>::Share(asked);
  const auto counted = SILL_CALLBACK(CreateCoreWebView2ControllerCompletedHandler,
                                     [done](HRESULT status, ICoreWebView2Controller* controller) {
                                       --starting;
                                       done->Invoke(status, controller);
                                     });
  ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* const handler = counted.get();
  const auto start = [](HRESULT result) {
    if (SUCCEEDED(result)) ++starting;
    return result;
  };
  const auto environment10 =
      SILL_AS(ComPtr<ICoreWebView2Environment>::Share(environment), ICoreWebView2Environment10);
  ComPtr<ICoreWebView2ControllerOptions> options;
  wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
  if (environment10 &&
      SUCCEEDED(environment10->CreateCoreWebView2ControllerOptions(options.Out()))) {
    // Never in the store of others.
    if (store == kPrivateStore) {
      if (FAILED(options->put_IsInPrivateModeEnabled(TRUE))) return E_FAIL;
    } else if (!store.empty() && FAILED(options->put_ProfileName(store.c_str()))) {
      return E_FAIL;
    }
    GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH);
    if (const auto options2 = SILL_AS(options, ICoreWebView2ControllerOptions2)) {
      if (*locale) options2->put_ScriptLocale(locale);
    }
    return start(
        environment10->CreateCoreWebView2ControllerWithOptions(parent, options.get(), handler));
  }
  if (!store.empty()) return E_NOINTERFACE;
  return start(environment->CreateCoreWebView2Controller(parent, handler));
}

namespace {

std::unique_ptr<EngineController> ControllerOf(HRESULT status,
                                               ICoreWebView2Controller* controller) {
  if (FAILED(status) || !controller) return nullptr;
  return std::make_unique<EngineController>(ComPtr<ICoreWebView2Controller>::Share(controller));
}

}  // namespace

void Environment::MakeView(NativeWindow parent, const std::wstring& store,
                           std::function<void(std::unique_ptr<EngineController>)> made,
                           std::function<bool()> wanted) {
  Get([parent, store, made, wanted = std::move(wanted)](ICoreWebView2Environment* environment) {
    if (wanted && !wanted()) return;
    if (!environment) {
      made(nullptr);
      return;
    }
    const HRESULT result =
        CreateController(environment, parent, store,
                         SILL_CALLBACK(CreateCoreWebView2ControllerCompletedHandler,
                                       [made](HRESULT status, ICoreWebView2Controller* controller) {
                                         made(ControllerOf(status, controller));
                                       })
                             .get());
    if (FAILED(result)) made(nullptr);
  });
}

void Environment::MakeToolsView(NativeWindow parent,
                                std::function<void(std::unique_ptr<EngineController>)> made,
                                std::function<bool()> wanted) {
  Get([parent, made, wanted = std::move(wanted)](ICoreWebView2Environment* environment) {
    if (wanted && !wanted()) return;
    if (!environment) {
      made(nullptr);
      return;
    }
    const HRESULT result = environment->CreateCoreWebView2Controller(
        parent, SILL_CALLBACK(CreateCoreWebView2ControllerCompletedHandler,
                              [made](HRESULT status, ICoreWebView2Controller* controller) {
                                made(ControllerOf(status, controller));
                              })
                    .get());
    if (FAILED(result)) made(nullptr);
  });
}

void Environment::DeleteStore(NativeWindow parent, const std::wstring& store,
                              std::function<void()> deleted, std::function<bool()> wanted) {
  Get([parent, store, deleted = std::move(deleted),
       wanted = std::move(wanted)](ICoreWebView2Environment* environment) {
    if ((wanted && !wanted()) || !environment) return;
    CreateController(environment, parent, store,
                     SILL_CALLBACK(CreateCoreWebView2ControllerCompletedHandler,
                                   [deleted](HRESULT status, ICoreWebView2Controller* controller) {
                                     ComPtr<ICoreWebView2> view;
                                     ComPtr<ICoreWebView2Profile> profile;
                                     if (FAILED(status) || !controller) return;
                                     if (SUCCEEDED(controller->get_CoreWebView2(view.Out()))) {
                                       const auto view13 = SILL_AS(view, ICoreWebView2_13);
                                       if (view13) view13->get_Profile(profile.Out());
                                     }
                                     const auto profile8 =
                                         profile ? SILL_AS(profile, ICoreWebView2Profile8)
                                                 : ComPtr<ICoreWebView2Profile8>();
                                     // Closes the view too, once the engine is done.
                                     if (!profile8 || FAILED(profile8->Delete())) {
                                       controller->Close();
                                     } else {
                                       deleted();
                                     }
                                   })
                         .get());
  });
}

void Environment::Finish(ICoreWebView2Environment* environment) {
  environment_ = ComPtr<ICoreWebView2Environment>::Share(environment);
  const std::vector<ReadyCallback> waiting = std::exchange(waiting_, {});
  for (const ReadyCallback& callback : waiting) callback(environment);
}

void Environment::Reset() { environment_.Reset(); }

std::vector<uint32_t> Environment::ProcessIds() const {
  std::vector<uint32_t> ids;
  const auto environment8 = SILL_AS(environment_, ICoreWebView2Environment8);
  ComPtr<ICoreWebView2ProcessInfoCollection> processes;
  if (!environment8 || FAILED(environment8->GetProcessInfos(processes.Out()))) return ids;
  UINT count = 0;
  processes->get_Count(&count);
  for (UINT i = 0; i < count; ++i) {
    ComPtr<ICoreWebView2ProcessInfo> info;
    INT32 id = 0;
    if (SUCCEEDED(processes->GetValueAtIndex(i, info.Out())) &&
        SUCCEEDED(info->get_ProcessId(&id))) {
      ids.push_back(static_cast<uint32_t>(id));
    }
  }
  return ids;
}

uint64_t Environment::CommitMb() const {
  uint64_t bytes = 0;
  for (const uint32_t id : ProcessIds()) {
    const UniqueHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id));
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (process && K32GetProcessMemoryInfo(process.get(),
                                           reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                           sizeof(counters))) {
      bytes += counters.PrivateUsage;
    }
  }
  return bytes >> 20;
}
}  // namespace sill
