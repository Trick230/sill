#include "engine/engine.h"

#include <utility>

#include "core/path.h"
#include "engine/webview2/environment.h"

namespace sill {
namespace {

constexpr UINT kZoomSaveMs = 1'000;

}  // namespace

Engine::Engine(UiThread& ui_thread, Config config)
    : ui_thread_(ui_thread),
      zoom_(std::move(config.zoom)),
      on_zoom_(std::move(config.on_zoom)),
      on_gone_(std::move(config.on_gone)),
      environment_(std::make_unique<Environment>(config.user_data_dir)),
      blocker_(ui_thread,
               {.dir = std::move(config.blocker_dir),
                .marker_path = JoinPath(config.user_data_dir, L"sill-blocker.txt"),
                .lists = std::move(config.filter_lists),
                .trusted = std::move(config.trusted_lists),
                .user_filters = std::move(config.user_filters)},
               [this](const std::wstring& store) { return StoreOf(store); }),
      extensions_(ui_thread,
                  {.dir = std::move(config.extensions_dir),
                   .store_of = [this](const std::wstring& store) { return StoreOf(store); },
                   .on_changed = std::move(config.on_extensions)}) {
  blocker_.SetOnScripts([this] {
    for (EngineUser* user : users_) user->OnScriptsChanged();
  });
}

Engine::~Engine() = default;

StoreHandle Engine::StoreOf(const std::wstring& store) const {
  for (const EngineUser* user : users_) {
    if (StoreHandle handle = user->StoreIn(store)) return handle;
  }
  return nullptr;
}

void Engine::OnGone() {
  for (EngineUser* user : users_) user->OnEngineGone();
  environment_->Reset();
  blocker_.OnEngineGone();
  if (on_gone_) on_gone_();
}

void Engine::SaveZoom() {
  if (std::exchange(zoom_saving_, true)) return;
  ui_thread_.PostDelayed(kZoomSaveMs, [this, alive = std::weak_ptr<int>(alive_)] {
    if (!alive.expired()) FlushZoom();
  });
}

void Engine::FlushZoom() {
  if (std::exchange(zoom_saving_, false) && on_zoom_) on_zoom_(zoom_);
}

}  // namespace sill
