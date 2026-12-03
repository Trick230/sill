#include "app/updater.h"

#include <windows.h>

#include <algorithm>
#include <optional>
#include <thread>
#include <utility>

#include "core/lower_case.h"
#include "core/utf.h"
#include "platform/crypto.h"
#include "platform/file.h"
#include "platform/http.h"
#include "platform/shell.h"

namespace sill {
namespace {

// None yet: there are no releases.
constexpr wchar_t kUrl[] = L"";
constexpr char kKey[] = "";

constexpr size_t kMaxList = 1u << 16;
constexpr uint64_t kEveryMs = 24ull * 60 * 60 * 1'000;
constexpr wchar_t kList[] = L"update.txt";
constexpr wchar_t kSignature[] = L"update.sig";

std::wstring StagingOf(const InstallPlaces& places) { return places.programs + L"\\update"; }

std::wstring Beside(const std::wstring& folder, const std::string& name) {
  return folder + L'\\' + FromUtf8(name);
}

bool IsThisProgram(const std::wstring& path) {
  return lstrcmpiW(ExecutablePath().c_str(), path.c_str()) == 0;
}

// Of all that use one installed copy: one at a time brings or puts in place.
class Turn {
 public:
  explicit Turn(const InstallPlaces& places) {
    const std::string name = ToHex(Sha256(ToUtf8(LowerCase(places.programs))));
    mutex_ = CreateMutexW(nullptr, FALSE, (L"Local\\SillUpdate" + FromUtf8(name)).c_str());
    const DWORD waited = mutex_ ? WaitForSingleObject(mutex_, 0) : WAIT_FAILED;
    mine_ = waited == WAIT_OBJECT_0 || waited == WAIT_ABANDONED;
  }
  Turn(const Turn&) = delete;
  Turn& operator=(const Turn&) = delete;
  ~Turn() {
    if (mine_) ReleaseMutex(mutex_);
    if (mutex_) CloseHandle(mutex_);
  }
  bool mine() const { return mine_; }

 private:
  HANDLE mutex_ = nullptr;
  bool mine_ = false;
};

// Signed, and newer: never an older one, however well signed.
std::optional<UpdateList> Read(const std::optional<std::string>& text,
                               const std::optional<std::string>& signature,
                               const std::string& key) {
  if (!text || !signature || !IsSigned(key, *signature, *text, {})) return std::nullopt;
  auto list = ParseUpdate(*text);
  if (!list || !IsNewerVersion(list->version, kSillVersion)) return std::nullopt;
  return list;
}

bool IsAsListed(const std::optional<std::string>& data, const UpdateFile& file) {
  return data && data->size() == file.size && ToHex(Sha256(*data)) == file.hash;
}

bool IsWhole(const std::wstring& staging, const UpdateList& list) {
  return std::ranges::all_of(list.files, [&staging](const UpdateFile& file) {
    return IsAsListed(ReadWholeFile(Beside(staging, file.name)), file);
  });
}

struct Looked {
  bool done = false;  // the server was understood
  std::optional<UpdateList> list;
};

// Worker thread.
Looked Bring(const std::wstring& url, const std::string& key, const InstallPlaces& places) {
  const Turn turn(places);
  if (!turn.mine()) return {};
  const std::wstring staging = StagingOf(places);
  const auto text = Download(url + kList, kMaxList);
  const auto signature = Download(url + kSignature, kMaxList);
  if (!text || !signature) return {};
  const auto list = Read(text, signature, key);
  if (!list) return {.done = true, .list = {}};
  // It may be there since another time, when Windows ended before it went in.
  const auto kept = Read(ReadWholeFile(staging + L'\\' + kList),
                         ReadWholeFile(staging + L'\\' + kSignature), key);
  if (kept && kept->version == list->version && IsWhole(staging, *list)) {
    return {.done = true, .list = list};
  }
  EraseFolder(staging);
  if (!EnsureDirectory(staging)) return {};
  for (const UpdateFile& file : list->files) {
    const auto data =
        Download(url + FromUtf8(list->version) + L'/' + FromUtf8(file.name), file.size);
    if (!IsAsListed(data, file) || !WriteFileAtomic(Beside(staging, file.name), *data)) {
      EraseFolder(staging);
      return {};
    }
  }
  if (!WriteFileAtomic(staging + L'\\' + kSignature, *signature) ||
      !WriteFileAtomic(staging + L'\\' + kList, *text)) {
    EraseFolder(staging);
    return {};
  }
  return {.done = true, .list = list};
}

}  // namespace

std::wstring Updater::BuiltInUrl() { return kUrl; }
std::string Updater::BuiltInKey() { return kKey; }

void Updater::Start(Config config) {
  config_ = std::move(config);
  // Only the copy that is installed, and only where it is.
  if (config_.url.empty() || config_.key.empty() || config_.places.programs.empty() ||
      !IsThisProgram(config_.places.programs + L"\\sill.exe")) {
    return;
  }
  ui_thread_.PostDelayed(config_.delay_ms, [this, alive = std::weak_ptr<int>(alive_)] {
    if (!alive.expired()) Look();
  });
}

void Updater::Look() {
  // Again while it stays open.
  ui_thread_.PostDelayed(static_cast<UINT>(kEveryMs), [this, alive = std::weak_ptr<int>(alive_)] {
    if (!alive.expired()) Look();
  });
  std::thread([this, alive = std::weak_ptr<int>(alive_), post = ui_thread_.Poster(),
               url = config_.url, key = config_.key, places = config_.places, mark = config_.mark] {
    const std::wstring staging = StagingOf(places);
    const auto age = FileAgeMs(mark);
    Looked looked;
    if (age && *age < kEveryMs) {
      const auto kept = Read(ReadWholeFile(staging + L'\\' + kList),
                             ReadWholeFile(staging + L'\\' + kSignature), key);
      if (kept && IsWhole(staging, *kept)) looked.list = kept;
    } else {
      looked = Bring(url, key, places);
      if (looked.done) WriteCacheFile(mark, "looked");
    }
    // What went in, or was never whole.
    if (!looked.list && FileExists(staging)) {
      const Turn turn(places);
      if (turn.mine()) EraseFolder(staging);
    }
    if (!looked.list) return;
    post([this, alive, list = std::move(*looked.list)] {
      if (alive.expired()) return;
      list_ = list;
      if (config_.on_ready) config_.on_ready();
    });
  }).detach();
}

void Updater::Apply() {
  const std::wstring staging = StagingOf(config_.places);
  // As they were when they came.
  if (list_.version.empty() || !IsWhole(staging, list_)) return;
  const std::wstring program = staging + L"\\sill.exe";
  std::wstring line = L"\"" + program + L"\" --finish-update=" +
                      std::to_wstring(GetCurrentProcessId()) + L' ' + config_.arguments;
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr,
                     staging.c_str(), &startup, &process)) {
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
  }
}

bool FinishUpdate(const InstallPlaces& places, unsigned long before) {
  constexpr DWORD kEndMs = 30'000;
  const std::wstring staging = StagingOf(places);
  if (places.programs.empty() || !IsThisProgram(staging + L"\\sill.exe")) return false;
  if (const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, before)) {
    const DWORD ended = WaitForSingleObject(process, kEndMs);
    CloseHandle(process);
    if (ended != WAIT_OBJECT_0) return false;
  }
  const Turn turn(places);
  if (!turn.mine()) return false;
  // Each is the one before or the new one at every moment, whatever happens. The program goes last:
  // the one that is open in another process cannot be replaced, and then nothing is.
  constexpr int kTries = 10;
  constexpr DWORD kPauseMs = 500;  // an antivirus may have it
  const auto replace = [&](const std::wstring& name) {
    const std::wstring copy = places.programs + L'\\' + name + L".new";
    for (int i = 0; i < kTries; ++i) {
      if (i > 0) Sleep(kPauseMs);
      if (CopyFileW((staging + L'\\' + name).c_str(), copy.c_str(), FALSE) &&
          MoveFileExW(copy.c_str(), (places.programs + L'\\' + name).c_str(),
                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
      }
    }
    DeleteFileW(copy.c_str());
    return false;
  };
  for (const wchar_t* name : {L"WebView2Loader.dll", L"sill.exe"}) {
    if (!replace(name)) return false;
  }
  if (FileExists(staging + L"\\LICENSE")) replace(L"LICENSE");
  NoteVersion(places);
  // What is left goes the next time Sill looks: this program runs from there.
  return true;
}

}  // namespace sill
