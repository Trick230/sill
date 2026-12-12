#include "app/linux/browser.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "core/url_input.h"
#include "engine/cef/engine_controller.h"
#include "ui/linux/theme.h"
#include "ui/metrics.h"

namespace sill {
namespace {

constexpr TabId kTab = 1;
constexpr uint32_t kBlinkMs = 530;
constexpr int kMessageSize = 15;  // as the message on a blank page of Windows
constexpr wchar_t kEngineFailed[] = L"The engine could not start";

int Scale(int value, int dpi) { return (value * dpi + 48) / 96; }

}  // namespace

Browser::Browser(UiThread& ui, BrowserOptions options)
    : ui_(ui), options_(std::move(options)), field_(window_.painter()) {
  Environment::Config config;
  config.ui = &ui_;
  config.user_data_dir = options_.data_dir;
  environment_ = std::make_unique<Environment>(std::move(config));
}

Browser::~Browser() {
  // The page and the engine first: the engine's windows are children of ours.
  view_.reset();
  environment_.reset();
  window_.Destroy();
}

bool Browser::Start() {
  MainWindow::Callbacks callbacks;
  callbacks.on_paint = [this](Painter& painter) { Paint(painter); };
  callbacks.on_resize = [this] { Layout(); };
  callbacks.on_mouse_down = [this](Point point, bool shift, unsigned long time) {
    OnMouseDown(point, shift, time);
  };
  callbacks.on_mouse_drag = [this](Point point) { field_.OnMouseDrag(point); };
  callbacks.on_mouse_up = [this] { field_.OnMouseUp(); };
  callbacks.on_key = [this](unsigned long keysym, bool ctrl, bool shift) {
    return !page_wants_ && field_.OnKey(keysym, ctrl, shift);
  };
  callbacks.on_text = [this](std::wstring text) {
    if (!page_wants_) field_.OnText(text);
  };
  callbacks.on_paste = [this](std::wstring text) {
    if (!page_wants_) field_.OnText(text);
  };
  callbacks.on_focus = [this](bool focused) { OnFocus(focused); };
  callbacks.on_close = [this] { Close(); };
  if (!window_.Create(ui_, L"Sill", Point{1100, 760}, std::move(callbacks))) return false;

  AddressField::Callbacks field;
  field.on_submit = [this](std::wstring text) { Submit(text); };
  field.on_cancel = [this] {
    if (view_) FocusPage();
  };
  field.on_copy = [this](std::wstring text) { window_.SetClipboard(text); };
  field.on_paste = [this] { window_.AskClipboard(); };
  field.on_changed = [this] {
    RestartBlink();
    window_.Invalidate();
  };
  field_.SetCallbacks(std::move(field));
  field_.Show(window_.ClientRect(), window_.dpi(), false, L"");
  field_.SetFocused(true);
  // The window manager may not give the keys by itself, or there may be none (a bare X server).
  ui_.Post([this, alive = std::weak_ptr<int>(alive_)] {
    if (!alive.expired() && !closing_ && !page_wants_) window_.FocusSelf();
  });
  if (!options_.address.empty()) Submit(options_.address);
  return true;
}

void Browser::Paint(Painter& painter) {
  painter.Clear(kTheme.solid);
  if (rows_) {
    const int strip = Scale(metrics::kCaptionHeight, window_.dpi());
    painter.FillRoundF(0, static_cast<float>(strip - Scale(1, window_.dpi())),
                       static_cast<float>(window_.ClientRect().width()), static_cast<float>(strip),
                       0, kTheme.divider);
  }
  field_.Paint(painter);
}

// The strip on top, with the field in the middle of it.
Rect Browser::RowRect() const {
  const Rect client = window_.ClientRect();
  const int dpi = window_.dpi();
  const int strip = Scale(metrics::kCaptionHeight, dpi);
  const int height = Scale(metrics::kAddressHeight, dpi);
  const int width = std::max(0, std::min(Scale(metrics::kFieldMaxWidth, dpi),
                                         client.width() - 2 * Scale(metrics::kMargin, dpi)));
  const int x = (client.width() - width) / 2;
  const int y = (strip - height) / 2;
  return {x, y, x + width, y + height};
}

Rect Browser::PageRect() const {
  const Rect client = window_.ClientRect();
  const int strip = Scale(metrics::kCaptionHeight, window_.dpi());
  return {0, strip, client.width(), std::max(strip, client.height())};
}

void Browser::Layout() {
  if (rows_) {
    field_.Layout(RowRect(), window_.dpi());
    if (view_) view_->SetBounds(PageRect());
  } else {
    field_.Layout(window_.ClientRect(), window_.dpi());
  }
}

void Browser::OnMouseDown(Point point, bool shift, unsigned long time) {
  if (!field_.Contains(point)) return;
  page_wants_ = false;
  window_.FocusSelf();
  field_.OnMouseDown(point, shift, time);
}

void Browser::OnFocus(bool focused) {
  if (!focused) {
    field_.SetFocused(false);
  } else if (page_wants_ && view_) {
    view_->Focus();
  } else {
    page_wants_ = false;
    field_.SetFocused(true);
  }
}

void Browser::Submit(const std::wstring& input) {
  const std::optional<std::wstring> url = ResolveInput(input);
  if (!url || closing_) return;
  pending_url_ = *url;
  if (view_) {
    view_->Navigate(pending_url_);
    FocusPage();
    return;
  }
  // The view being made only takes the newest address.
  if (making_) return;
  making_ = true;
  field_.SetHint(L"");
  EnterRows();
  const std::weak_ptr<int> alive = alive_;
  environment_->MakeView(
      window_.id(), PageRect(),
      [this, alive](std::unique_ptr<EngineController> controller) {
        if (alive.expired()) return;
        making_ = false;
        if (controller) {
          TabViewDelegate* const delegate = this;  // a private base: only here may it be named
          view_ = std::make_unique<TabView>(kTab, std::move(controller), delegate);
          if (!view_->valid()) view_.reset();
        }
        if (!view_) {
          ShowFailure();
          return;
        }
        view_->Show(PageRect());
        view_->Navigate(pending_url_);
        FocusPage();
      },
      [this, alive] { return !alive.expired() && !closing_; });
}

// The blank page gives way to the row on top and the page under it.
void Browser::EnterRows() {
  rows_ = true;
  ShowAddress(std::wstring(field_.text()));  // a copy: Show replaces the text it is given
}

void Browser::ShowFailure() {
  rows_ = false;
  page_wants_ = false;
  url_.clear();
  field_.SetHint(kEngineFailed, kMessageSize);
  ShowAddress(L"");
  field_.SetFocused(true);
}

void Browser::FocusPage() {
  PageHasKeys();
  if (view_) view_->Focus();  // may tell OnViewFocused: the page has them already by then
}

// Typed text never stays above another page: the field goes back to the address of the page.
void Browser::PageHasKeys() {
  page_wants_ = true;
  field_.SetFocused(false);
  if (!url_.empty()) ShowAddress(url_);
}

void Browser::ShowAddress(const std::wstring& text) {
  field_.Show(rows_ ? RowRect() : window_.ClientRect(), window_.dpi(), rows_, text);
  window_.Invalidate();
}

void Browser::OnViewTitle(TabId, std::wstring title) {
  window_.SetTitle(title.empty() ? std::wstring(L"Sill") : title + L" - Sill");
}

void Browser::OnViewUrl(TabId, std::wstring url) {
  url_ = EditableUrl(url);
  // While the field has the keys, what is typed stays, also when the page moves on.
  if (page_wants_ && !closing_) ShowAddress(url_);
}

void Browser::OnViewFocused() {
  if (!page_wants_) PageHasKeys();
}

// The caret blinks for a few seconds after anything the user did, then stays lit: no timer runs
// while nothing happens.
void Browser::RestartBlink() {
  const unsigned generation = ++blink_generation_;
  if (field_.focused()) ScheduleBlink(generation);
}

void Browser::ScheduleBlink(unsigned generation) {
  ui_.PostDelayed(kBlinkMs, [this, alive = std::weak_ptr<int>(alive_), generation] {
    if (alive.expired() || generation != blink_generation_) return;
    const bool more = field_.Blink();
    window_.Invalidate();
    if (more) ScheduleBlink(generation);
  });
}

void Browser::Close() {
  if (closing_) return;
  closing_ = true;
  window_.Hide();
  view_.reset();
  // The window stays until the engine's browsers are gone: they are its children.
  environment_->Stop([ui = &ui_] { ui->Quit(); });
}

}  // namespace sill
