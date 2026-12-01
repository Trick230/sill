// Reads a field of Windows as a screen reader does, through the native UI Automation client, which
// the one of .NET is not: it has no providers for the controls of Windows.
// Usage: uia_field HWND   Prints "name|value" and returns 0, or returns 1.
#include <windows.h>

#include <ole2.h>
#include <uiautomation.h>

#include <cstdio>
#include <cwchar>

int wmain(int argc, wchar_t** argv) {
  if (argc < 2 || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  const auto field = reinterpret_cast<HWND>(static_cast<intptr_t>(_wtoi64(argv[1])));
  IUIAutomation* automation = nullptr;
  if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                              __uuidof(IUIAutomation), reinterpret_cast<void**>(&automation)))) {
    return 1;
  }
  IUIAutomationElement* element = nullptr;
  if (FAILED(automation->ElementFromHandle(field, &element)) || !element) return 1;
  BSTR name = nullptr;
  element->get_CurrentName(&name);
  BSTR value = nullptr;
  IUIAutomationValuePattern* pattern = nullptr;
  if (SUCCEEDED(element->GetCurrentPatternAs(UIA_ValuePatternId,
                                             __uuidof(IUIAutomationValuePattern),
                                             reinterpret_cast<void**>(&pattern))) &&
      pattern) {
    pattern->get_CurrentValue(&value);
    pattern->Release();
  }
  std::wprintf(L"%ls|%ls\n", name ? name : L"", value ? value : L"");
  SysFreeString(name);
  SysFreeString(value);
  element->Release();
  automation->Release();
  CoUninitialize();
  return 0;
}
