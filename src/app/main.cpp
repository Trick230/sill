#include <windows.h>

#include <objbase.h>

#include <string>
#include <utility>

#include "app/application.h"
#include "app/install.h"
#include "app/options.h"
#include "app/updater.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command) {
  SetDllDirectoryW(L"");  // never load DLLs from the current directory
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
  int result = 0;
  {
    sill::Options options = sill::ParseCommandLine();
    if (options.finish_update != 0) {
      const bool done = sill::FinishUpdate(
          options.test_hooks ? sill::TestPlaces(options.data_dir) : sill::UserPlaces(),
          options.finish_update);
      result = done ? 0 : 1;
    } else if (options.install || options.uninstall) {
      const sill::InstallPlaces places =
          options.test_hooks ? sill::TestPlaces(options.data_dir) : sill::UserPlaces();
      const std::wstring error = options.install ? sill::Install(places) : sill::Uninstall(places);
      const std::wstring done =
          options.install ? L"Sill is installed."
                          : L"Sill was removed. Your data stays, in " + options.data_dir + L".";
      if (!options.test_hooks) {
        MessageBoxW(nullptr, error.empty() ? done.c_str() : error.c_str(), L"Sill",
                    error.empty() ? MB_ICONINFORMATION : MB_ICONWARNING);
      }
      result = error.empty() ? 0 : 1;
    } else {
      sill::Application application(std::move(options));
      result = application.Run(instance, show_command);
    }
  }
  CoUninitialize();
  return result;
}
