// Asks Windows whether the one at the keyboard is the user, with Windows Hello: a PIN, a face or a
// finger. For what must not be given to anyone who finds the PC unlocked, such as passwords.
#pragma once

#include <functional>
#include <string>

#include "platform/native_window.h"
#include "platform/ui_thread.h"

namespace sill {

enum class Consent {
  kGiven,
  kRefused,  // cancelled, or the wrong PIN too often
  kNoWay,    // Windows Hello is not set up, or not allowed here
};

// `done` runs once, on the UI thread. `message` says what it is for, in the dialog of Windows.
void AskConsent(UiThread& ui_thread, NativeWindow window, const std::wstring& message,
                std::function<void(Consent)> done);

}  // namespace sill
