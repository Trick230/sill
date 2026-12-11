#include "platform/audio_label.h"

#include <audiopolicy.h>
#include <mmdeviceapi.h>

#include <algorithm>

#include "platform/com_ptr.h"

namespace sill {
namespace {

// Sessions with the same group share one slider. {9F0B5C1E-6D0D-4E4B-9C55-3B1C7B0F51A2}
constexpr GUID kSillGroup = {
    0x9f0b5c1e, 0x6d0d, 0x4e4b, {0x9c, 0x55, 0x3b, 0x1c, 0x7b, 0x0f, 0x51, 0xa2}};

bool LabelOnDevice(IMMDevice* device, std::span<const uint32_t> process_ids,
                   const std::wstring& name, const std::wstring& icon) {
  ComPtr<IAudioSessionManager2> manager;
  ComPtr<IAudioSessionEnumerator> sessions;
  int count = 0;
  if (FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_INPROC_SERVER, nullptr,
                              reinterpret_cast<void**>(manager.Out()))) ||
      FAILED(manager->GetSessionEnumerator(sessions.Out())) || FAILED(sessions->GetCount(&count))) {
    return false;
  }
  bool found = false;
  for (int i = 0; i < count; ++i) {
    ComPtr<IAudioSessionControl> session;
    DWORD process_id = 0;
    if (FAILED(sessions->GetSession(i, session.Out()))) continue;
    const auto details = session.As<IAudioSessionControl2>(__uuidof(IAudioSessionControl2));
    if (!details || FAILED(details->GetProcessId(&process_id)) ||
        std::ranges::find(process_ids, process_id) == process_ids.end()) {
      continue;
    }
    found = true;
    session->SetDisplayName(name.c_str(), nullptr);
    session->SetIconPath(icon.c_str(), nullptr);
    session->SetGroupingParam(&kSillGroup, nullptr);
  }
  return found;
}

}  // namespace

bool LabelAudioSessions(std::span<const uint32_t> process_ids, const std::wstring& name,
                        const std::wstring& icon) {
  ComPtr<IMMDeviceEnumerator> enumerator;
  ComPtr<IMMDeviceCollection> devices;
  UINT count = 0;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                              __uuidof(IMMDeviceEnumerator),
                              reinterpret_cast<void**>(enumerator.Out()))) ||
      FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, devices.Out())) ||
      FAILED(devices->GetCount(&count))) {
    return false;
  }
  bool found = false;
  for (UINT i = 0; i < count; ++i) {
    ComPtr<IMMDevice> device;
    if (SUCCEEDED(devices->Item(i, device.Out()))) {
      found |= LabelOnDevice(device.get(), process_ids, name, icon);
    }
  }
  return found;
}

}  // namespace sill
