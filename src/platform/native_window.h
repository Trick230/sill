// The type of a window of the system, without including its headers.
#pragma once

#if defined(_WIN32)
struct HWND__;
namespace sill {
using NativeWindow = HWND__*;
}  // namespace sill
#else
namespace sill {
using NativeWindow = unsigned long;
}  // namespace sill
#endif
