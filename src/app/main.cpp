#include <windows.h>

#include "app/application.h"
#include "app/options.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command) {
  SetDllDirectoryW(L"");  // never load DLLs from the current directory
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
  int result = 0;
  {
    sill::Application application(sill::ParseCommandLine());
    result = application.Run(instance, show_command);
  }
  CoUninitialize();
  return result;
}
