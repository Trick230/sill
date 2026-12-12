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

// Linux: polkit, with the action io.github.trick230.sill.confirm of packaging/linux. Never kNoWay:
// anything but an explicit yes is kRefused, also when the policy file is not installed (a plain
// folder, an AppImage) or there is no agent to ask. `message` cannot be shown: polkit takes details
// only from trusted callers, so the dialog has the fixed text of the policy file. Root, or a local
// polkit rule that answers yes, gives kGiven without a dialog: the choice of the administrator.
//
// `done` runs once, on the UI thread. `message` says what it is for, in the dialog of Windows.
void AskConsent(UiThread& ui_thread, NativeWindow window, const std::wstring& message,
                std::function<void(Consent)> done);

}  // namespace sill
