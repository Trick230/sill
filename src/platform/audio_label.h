// Gives the engine's sound its own entry in the Windows volume mixer. Every app that uses the
// engine plays through the same executable, so by default they all look alike.
#pragma once

#include <windows.h>

#include <span>
#include <string>

namespace sill {

// Names the audio sessions of these processes. False when they have none yet.
bool LabelAudioSessions(std::span<const DWORD> process_ids, const std::wstring& name,
                        const std::wstring& icon);

}  // namespace sill
