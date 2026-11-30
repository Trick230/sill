#include "engine/environment.h"

#include <psapi.h>

#include "engine/environment_options.h"
#include "platform/handle.h"

namespace sill {

void Environment::Get(ReadyCallback callback) {
  if (environment_) {
    callback(environment_.get());
    return;
  }
  waiting_.push_back(std::move(callback));
  if (waiting_.size() > 1) return;  // already starting
  auto handler = SILL_CALLBACK(CreateCoreWebView2EnvironmentCompletedHandler,
                               [this](HRESULT result, ICoreWebView2Environment* environment) {
                                 Finish(SUCCEEDED(result) ? environment : nullptr);
                               });
  const auto options = MakeEnvironmentOptions(extensions_);
  const HRESULT result = CreateCoreWebView2EnvironmentWithOptions(nullptr, user_data_dir_.c_str(),
                                                                  options.get(), handler.get());
  if (FAILED(result)) Finish(nullptr);
}

void Environment::Finish(ICoreWebView2Environment* environment) {
  environment_ = ComPtr<ICoreWebView2Environment>::Share(environment);
  const std::vector<ReadyCallback> waiting = std::exchange(waiting_, {});
  for (const ReadyCallback& callback : waiting) callback(environment);
}

void Environment::Reset() { environment_.Reset(); }

uint64_t Environment::CommitMb() const {
  const auto environment8 = SILL_AS(environment_, ICoreWebView2Environment8);
  ComPtr<ICoreWebView2ProcessInfoCollection> processes;
  if (!environment8 || FAILED(environment8->GetProcessInfos(processes.Out()))) return 0;
  UINT count = 0;
  processes->get_Count(&count);
  uint64_t bytes = 0;
  for (UINT i = 0; i < count; ++i) {
    ComPtr<ICoreWebView2ProcessInfo> info;
    INT32 pid = 0;
    if (FAILED(processes->GetValueAtIndex(i, info.Out())) || FAILED(info->get_ProcessId(&pid))) {
      continue;
    }
    const UniqueHandle process(
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid)));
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
