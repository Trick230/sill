// What the rest of Sill knows of the engine's process group.
#pragma once

namespace sill {

// The store of the pages that are private: nothing of it is kept.
inline constexpr wchar_t kPrivateStore[] = L"private";

// Whether the engine, or a page in it, is being started. A process that ends then leaves one of the
// engine behind that never starts nor ends.
bool IsEngineStarting();

}  // namespace sill
