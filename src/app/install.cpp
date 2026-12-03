#include "app/install.h"

#include <windows.h>

#include <propsys.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <vector>

#include "core/update.h"
#include "core/utf.h"
#include "platform/com_ptr.h"
#include "platform/file.h"

namespace sill {
namespace {

constexpr wchar_t kProgId[] = L"SillURL";
// PKEY_AppUserModel_ID, without the header that defines every key.
constexpr PROPERTYKEY kTaskbarIdKey{
    {0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};
constexpr wchar_t kName[] = L"Sill";

constexpr wchar_t kTaskbarId[] = L"Trick230.Sill.Browser";  // as the window has it
constexpr const wchar_t* kFiles[] = {L"sill.exe", L"WebView2Loader.dll", L"LICENSE"};
constexpr const wchar_t* kNeeded[] = {L"sill.exe", L"WebView2Loader.dll"};

std::wstring KnownFolder(const KNOWNFOLDERID& id) {
  PWSTR path = nullptr;
  std::wstring out;
  if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &path))) out = path;
  CoTaskMemFree(path);
  return out;
}

std::wstring FolderOf(const std::wstring& path) { return path.substr(0, path.rfind(L'\\')); }

bool SetText(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
  return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(),
                         static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool SetNumber(const std::wstring& key, const wchar_t* name, DWORD value) {
  return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_DWORD, &value, sizeof(value)) ==
         ERROR_SUCCESS;
}

std::wstring GetText(const std::wstring& key, const wchar_t* name) {
  wchar_t value[1'024]{};
  DWORD size = sizeof(value);
  return RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, value, &size) ==
                 ERROR_SUCCESS
             ? value
             : std::wstring();
}

std::wstring UninstallKey(const InstallPlaces& places) {
  return places.registry + L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Sill";
}

std::wstring BrowserKey(const InstallPlaces& places) {
  return places.registry + L"Software\\Clients\\StartMenuInternet\\Sill";
}

bool MakeShortcut(const std::wstring& path, const std::wstring& target) {
  ComPtr<IShellLinkW> link;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(link.Out()))) ||
      FAILED(link->SetPath(target.c_str())) ||
      FAILED(link->SetWorkingDirectory(FolderOf(target).c_str()))) {
    return false;
  }
  // So that the window and the shortcut are one thing in the taskbar.
  if (const auto store = link.As<IPropertyStore>(IID_IPropertyStore)) {
    PROPVARIANT value{};
    value.vt = VT_LPWSTR;
    value.pwszVal = const_cast<wchar_t*>(kTaskbarId);  // copied by SetValue
    if (SUCCEEDED(store->SetValue(kTaskbarIdKey, value))) store->Commit();
  }
  const auto file = link.As<IPersistFile>(IID_IPersistFile);
  return file && SUCCEEDED(file->Save(path.c_str(), TRUE));
}

std::wstring ShortcutPath(const InstallPlaces& places) { return places.start_menu + L"\\Sill.lnk"; }

// The one that runs can only go once it has ended.
bool EraseLater(const std::wstring& file, const std::wstring& folder) {
  wchar_t system[MAX_PATH]{};
  if (GetSystemDirectoryW(system, MAX_PATH) == 0) return false;
  const std::wstring tool = std::wstring(system) + L"\\cmd.exe";
  // Waits a little, several times: an antivirus may still have it.
  const std::wstring wait = L"\"" + std::wstring(system) + L"\\ping.exe\" -n 2 127.0.0.1 >nul";
  std::wstring line = L"\"" + tool + L"\" /d /q /c \"for /l %i in (1,1,10) do (if exist \"" + file +
                      L"\" (" + wait + L" & del /q \"" + file + L"\")) & rmdir \"" + folder +
                      L"\"\"";
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(tool.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                      system, &startup, &process)) {
    return false;
  }
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return true;
}

bool SamePath(const std::wstring& a, const std::wstring& b) {
  return lstrcmpiW(a.c_str(), b.c_str()) == 0;
}

}  // namespace

InstallPlaces UserPlaces() {
  InstallPlaces places{.programs = KnownFolder(FOLDERID_UserProgramFiles),
                       .start_menu = KnownFolder(FOLDERID_Programs),
                       .registry = {}};
  if (!places.programs.empty()) places.programs += L"\\Sill";
  return places;
}

InstallPlaces TestPlaces(const std::wstring& folder) {
  return {.programs = folder + L"\\Programs",
          .start_menu = folder + L"\\Start",
          .registry = L"Software\\SillTest\\"};
}

std::wstring Install(const InstallPlaces& places) {
  if (places.programs.empty() || places.start_menu.empty()) {
    return L"Windows did not say where programs go.";
  }
  const std::wstring from = FolderOf(ExecutablePath());
  const std::wstring target = places.programs + L"\\sill.exe";
  for (const wchar_t* needed : kNeeded) {
    if (GetFileAttributesW((from + L'\\' + needed).c_str()) == INVALID_FILE_ATTRIBUTES) {
      return std::wstring(needed) + L" is missing beside this program.";
    }
  }
  if (SHCreateDirectoryExW(nullptr, places.programs.c_str(), nullptr) != ERROR_SUCCESS &&
      GetFileAttributesW(places.programs.c_str()) == INVALID_FILE_ATTRIBUTES) {
    return L"The folder for it could not be made.";
  }
  if (!SamePath(from, places.programs)) {
    for (const wchar_t* name : kFiles) {
      const std::wstring source = from + L'\\' + name;
      if (GetFileAttributesW(source.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
      // In place of the one before at once: half a program would not start.
      const std::wstring copy = places.programs + L'\\' + name + L".new";
      if (!CopyFileW(source.c_str(), copy.c_str(), FALSE) ||
          !MoveFileExW(copy.c_str(), (places.programs + L'\\' + name).c_str(),
                       MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(copy.c_str());
        return L"The files could not be copied. If Sill is open, close it and try again.";
      }
    }
  }
  SHCreateDirectoryExW(nullptr, places.start_menu.c_str(), nullptr);
  const std::wstring key = UninstallKey(places);
  const bool ok = MakeShortcut(ShortcutPath(places), target) &&
                  SetText(key, L"DisplayName", kName) &&
                  SetText(key, L"DisplayVersion", FromUtf8(kSillVersion)) &&
                  SetText(key, L"Publisher", L"Trick230") && SetText(key, L"DisplayIcon", target) &&
                  SetText(key, L"InstallLocation", places.programs) &&
                  SetText(key, L"UninstallString", L"\"" + target + L"\" --uninstall") &&
                  SetNumber(key, L"NoModify", 1) && SetNumber(key, L"NoRepair", 1) &&
                  RegisterBrowser(places, target);
  return ok ? std::wstring() : std::wstring(L"Windows did not take all of it.");
}

bool IsInstalled(const InstallPlaces& places) {
  const std::wstring location = GetText(UninstallKey(places), L"InstallLocation");
  return !location.empty() &&
         GetFileAttributesW((location + L"\\sill.exe").c_str()) != INVALID_FILE_ATTRIBUTES;
}

void NoteVersion(const InstallPlaces& places) {
  const std::wstring version = FromUtf8(kSillVersion);
  const std::wstring key = UninstallKey(places);
  const std::wstring now = GetText(key, L"DisplayVersion");
  if (!now.empty() && now != version) SetText(key, L"DisplayVersion", version);
}

std::wstring Uninstall(const InstallPlaces& places) {
  // Only what was put there, whatever else the folder may have.
  const std::wstring kept = GetText(UninstallKey(places), L"InstallLocation");
  const std::wstring programs = kept.empty() ? places.programs : kept;
  if (programs.empty()) return L"Sill is not installed.";
  RegDeleteTreeW(HKEY_CURRENT_USER, BrowserKey(places).c_str());
  RegDeleteTreeW(HKEY_CURRENT_USER, (places.registry + L"Software\\Classes\\" + kProgId).c_str());
  RegDeleteKeyValueW(HKEY_CURRENT_USER,
                     (places.registry + L"Software\\RegisteredApplications").c_str(), kName);
  DeleteFileW(ShortcutPath(places).c_str());
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
  bool left = false;
  std::wstring running;
  EraseFolder(programs + L"\\update");
  for (const wchar_t* name : kFiles) {
    const std::wstring path = programs + L'\\' + name;
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES || DeleteFileW(path.c_str())) {
      continue;
    }
    if (SamePath(path, ExecutablePath())) {
      running = path;
    } else {
      left = true;
    }
  }
  if (left) return L"Some files could not be removed. If Sill is open, close it and try again.";
  if (!running.empty() && !EraseLater(running, programs)) {
    return L"This program could not be removed: " + running;
  }
  RemoveDirectoryW(programs.c_str());
  RegDeleteTreeW(HKEY_CURRENT_USER, UninstallKey(places).c_str());
  return {};
}

bool RegisterBrowser(const InstallPlaces& places, const std::wstring& executable) {
  const std::wstring quoted = L"\"" + executable + L"\"";
  const std::wstring icon = executable + L",0";
  const std::wstring browser = BrowserKey(places);
  const std::wstring capabilities = browser + L"\\Capabilities";
  const std::wstring type = places.registry + L"Software\\Classes\\" + kProgId;
  const bool ok =
      SetText(browser, nullptr, kName) && SetText(browser + L"\\DefaultIcon", nullptr, icon) &&
      SetText(browser + L"\\shell\\open\\command", nullptr, quoted) &&
      SetText(capabilities, L"ApplicationName", kName) &&
      SetText(capabilities, L"ApplicationIcon", icon) &&
      SetText(capabilities, L"ApplicationDescription", L"A browser that uses little memory") &&
      SetText(capabilities + L"\\URLAssociations", L"http", kProgId) &&
      SetText(capabilities + L"\\URLAssociations", L"https", kProgId) &&
      SetText(capabilities + L"\\StartMenu", L"StartMenuInternet", kName) &&
      SetText(type, nullptr, L"Sill address") && SetText(type, L"URL Protocol", {}) &&
      SetText(type + L"\\DefaultIcon", nullptr, icon) &&
      SetText(type + L"\\Application", L"ApplicationName", kName) &&
      SetText(type + L"\\Application", L"AppUserModelID", kTaskbarId) &&
      SetText(type + L"\\shell\\open\\command", nullptr, quoted + L" --url \"%1\"") &&
      SetText(places.registry + L"Software\\RegisteredApplications", kName, capabilities);
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
  return ok;
}

bool IsDefaultBrowser() {
  wchar_t id[128]{};
  DWORD size = ARRAYSIZE(id);
  return SUCCEEDED(AssocQueryStringW(ASSOCF_IS_PROTOCOL, ASSOCSTR_PROGID, L"https", nullptr, id,
                                     &size)) &&
         lstrcmpiW(id, kProgId) == 0;
}

void OpenDefaultSettings() {
  ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps?registeredAppUser=Sill", nullptr,
                nullptr, SW_SHOWNORMAL);
}

}  // namespace sill
