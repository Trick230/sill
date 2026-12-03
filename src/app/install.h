// Sill as a program of Windows, for the user that asks: copied to their programs, in the start
// menu, in the list of what can be removed, and among the browsers that can be the default one.
#pragma once

#include <string>

namespace sill {

// Where all of it goes. Tests have one of their own, so that nothing of the user is touched.
struct InstallPlaces {
  std::wstring programs;    // the folder that Sill is copied to
  std::wstring start_menu;  // the folder of the shortcut
  std::wstring registry;    // before each key, under HKEY_CURRENT_USER
};
InstallPlaces UserPlaces();
InstallPlaces TestPlaces(const std::wstring& folder);

// Empty when it went well, or why it did not.
std::wstring Install(const InstallPlaces& places);
// The data of the user stays.
std::wstring Uninstall(const InstallPlaces& places);
bool IsInstalled(const InstallPlaces& places);
// In the list of programs, where another version may be.
void NoteVersion(const InstallPlaces& places);

// This copy of Sill becomes one of the browsers that Windows lists. The user chooses which one is
// the default, in the settings of Windows.
bool RegisterBrowser(const InstallPlaces& places, const std::wstring& executable);
bool IsDefaultBrowser();
void OpenDefaultSettings();

}  // namespace sill
