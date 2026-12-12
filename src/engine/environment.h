// What the rest of Sill knows of the engine's process group.
#pragma once

#include <string>

namespace sill {

// The store of the pages that are private: nothing of it is kept.
inline constexpr wchar_t kPrivateStore[] = L"private";

// Whether the engine, or a page in it, is being started. A process that ends then leaves one of the
// engine behind that never starts nor ends.
bool IsEngineStarting();

// The version of the engine in numbers and dots, "" when it is not known. From any thread.
std::wstring EngineVersion();

}  // namespace sill
