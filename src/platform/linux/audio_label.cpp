#include "platform/audio_label.h"

namespace sill {

// Nothing to retry here. The name and icon are meant to come from the environment of the engine's
// sound process (PULSE_PROP_*), set before the engine starts: still to do in step 4.
bool LabelAudioSessions(std::span<const uint32_t>, const std::wstring&, const std::wstring&) {
  return true;
}

}  // namespace sill
