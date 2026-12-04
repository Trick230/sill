#include "ui/notices.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cwctype>
#include <utility>

#include "core/url_input.h"
#include "ui/back_buffer.h"
#include "ui/frame_clock.h"
#include "ui/motion_allowed.h"

namespace sill {
namespace {

constexpr wchar_t kClass[] = L"SillNotice";
constexpr DWORD kCornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
constexpr DWORD kBorderColor = 34;       // DWMWA_BORDER_COLOR
constexpr int kRoundCorners = 2;         // DWMWCP_ROUND
constexpr size_t kMost = 3;
constexpr size_t kMaxText = 400;

// Device-independent pixels.
constexpr int kWidth = 360;
constexpr int kHeight = 96;
constexpr int kGap = 12;
constexpr int kPad = 14;
constexpr int kClose = 26;

constexpr UINT_PTR kLeaveTimer = 1;
constexpr UINT_PTR kFadeTimer = 2;
constexpr UINT kChosen = WM_APP + 1;  // by a screen reader, as a click would
constexpr UINT_PTR kHoverTimer = 3;
constexpr UINT kLeaveMs = 8'000;
constexpr UINT kAgainMs = 2'000;
constexpr float kFadeSeconds = 0.1f;
constexpr uint64_t kCloseKey = 1;

constexpr wchar_t kGlyphClose[] = L"\uE711";

}  // namespace

Notices::~Notices() { Clear(); }

bool Notices::Create(HINSTANCE instance) {
  instance_ = instance;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  return RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

uint32_t Notices::Show(Notice notice, UINT dpi, const Theme& theme) {
  QUERY_USER_NOTIFICATION_STATE state{};
  if (!always_ && SUCCEEDED(SHQueryUserNotificationState(&state)) &&
      state != QUNS_ACCEPTS_NOTIFICATIONS && state != QUNS_APP) {
    return 0;
  }
  dpi_ = dpi;
  theme_ = theme;
  if (notice.title.size() > kMaxText) notice.title.resize(kMaxText);
  if (notice.body.size() > kMaxText) notice.body.resize(kMaxText);
  while (cards_.size() >= kMost) End(cards_.front().hwnd, false);
  motion_ = MotionAllowed();
  const HWND hwnd =
      CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED, kClass,
                      L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance_, this);
  if (!hwnd) return 0;
  const int alpha = motion_ ? 0 : 255;
  SetLayeredWindowAttributes(hwnd, 0, static_cast<BYTE>(alpha), LWA_ALPHA);
  if (motion_) FrameClock::Start(hwnd, kFadeTimer);
  DwmSetWindowAttribute(hwnd, kCornerPreference, &kRoundCorners, sizeof(kRoundCorners));
  DwmSetWindowAttribute(hwnd, kBorderColor, &theme_.field_border, sizeof(theme_.field_border));
  const uint32_t number = next_++;
  if (!notice.stays) SetTimer(hwnd, kLeaveTimer, kLeaveMs, nullptr);
  cards_.push_back(
      {.number = number, .hwnd = hwnd, .notice = std::move(notice), .alpha = alpha, .fades = {}});
  MakeAccessible(cards_.back());
  Arrange();
  return number;
}

// Read as a title with what it says, and a button to close it; said as soon as it comes. A screen
// reader's invoke is posted, as ending the card ends this too.
void Notices::MakeAccessible(Card& card) {
  const HWND hwnd = card.hwnd;
  card.accessible = std::make_unique<Accessible>(
      hwnd, 0,
      Accessible::Source{.items =
                             [this, hwnd] {
                               std::vector<AccessibleItem> out;
                               const Card* one = Find(hwnd);
                               if (!one) return out;
                               RECT all{};
                               GetClientRect(hwnd, &all);
                               std::wstring help = one->notice.body;
                               if (!one->notice.site.empty()) {
                                 help += (help.empty() ? L"" : L", ") + one->notice.site;
                               }
                               out.push_back({.kind = 0,
                                              .which = 0,
                                              .role = AccessibleRole::kButton,
                                              .name = one->notice.title,
                                              .help = std::move(help),
                                              .rect = all});
                               out.push_back({.kind = 0,
                                              .which = 1,
                                              .role = AccessibleRole::kButton,
                                              .name = L"Close",
                                              .help = one->notice.title,
                                              .rect = CloseRect()});
                               return out;
                             },
                         .invoke =
                             [hwnd](const AccessibleItem& item) {
                               PostMessageW(hwnd, item.which == 0 ? kChosen : WM_CLOSE, 0, 0);
                             },
                         .focus = nullptr});
  card.accessible->Announce(
      card.notice.title + (card.notice.body.empty() ? L"" : L". " + card.notice.body), true);
}

void Notices::Remove(uint32_t number) {
  const auto it = std::ranges::find(cards_, number, &Card::number);
  if (it != cards_.end()) End(it->hwnd, false);
}

void Notices::Clear() {
  while (!cards_.empty()) End(cards_.back().hwnd, false);
}

Notices::Card* Notices::Find(HWND hwnd) {
  const auto it = std::ranges::find(cards_, hwnd, &Card::hwnd);
  return it == cards_.end() ? nullptr : &*it;
}

void Notices::End(HWND hwnd, bool clicked) {
  const auto it = std::ranges::find(cards_, hwnd, &Card::hwnd);
  if (it == cards_.end()) return;
  const Notice notice = std::move(it->notice);
  cards_.erase(it);
  DestroyWindow(hwnd);
  Arrange();
  const auto& told = clicked ? notice.clicked : notice.closed;
  if (told) told();
}

void Notices::Arrange() {
  RECT work{};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  int bottom = static_cast<int>(work.bottom) - S(kGap);
  for (auto it = cards_.rbegin(); it != cards_.rend(); ++it) {
    SetWindowPos(it->hwnd, HWND_TOPMOST, static_cast<int>(work.right) - S(kGap + kWidth),
                 bottom - S(kHeight), S(kWidth), S(kHeight), SWP_NOACTIVATE | SWP_SHOWWINDOW);
    bottom -= S(kHeight + kGap);
  }
}

RECT Notices::CloseRect() const {
  return {S(kWidth - 8 - kClose), S(8), S(kWidth - 8), S(8 + kClose)};
}

void Notices::AimClose(HWND hwnd, Card& card) {
  card.fades.Aim(card.on_close ? kCloseKey : 0, motion_);
  if (motion_) {
    card.tick = 0;
    SecondsSince(card.tick);
    FrameClock::Start(hwnd, kHoverTimer);
  }
  InvalidateRect(hwnd, nullptr, FALSE);
}

void Notices::Paint(HWND hwnd, const Card& card) {
  PAINTSTRUCT ps;
  const HDC dc = BeginPaint(hwnd, &ps);
  RECT area{};
  GetClientRect(hwnd, &area);
  if (area.right > 0 && area.bottom > 0) {
    const BackBuffer buffer(dc, area);
    if (buffer && painter_.Begin(buffer.dc(), area, dpi_)) {
      painter_.Clear(Color(theme_.field));
      const int left = S(kPad);
      const int size = S(metrics::kIcon);
      const RECT icon{left, S(kPad), left + size, S(kPad) + size};
      const std::wstring host = DisplayHost(card.notice.site);
      if (const IconImage* image = icons_.Get(card.notice.site, size)) {
        painter_.Image(image->pixels.data(), image->size, icon);
      } else {
        const wchar_t letter = static_cast<wchar_t>(std::towupper(host.empty() ? L'?' : host[0]));
        const IconImage& tile = icons_.Tile(theme_.dark ? RGB(255, 255, 255) : RGB(0, 0, 0), size);
        painter_.Image(tile.pixels.data(), tile.size, icon, 0.09f);
        painter_.Text(std::wstring_view(&letter, 1), icon, TextStyle::kTile, theme_.text_muted,
                      TextAlign::kCenter);
      }
      const RECT close = CloseRect();
      painter_.Text(host, {left + size + S(8), S(kPad) - S(2), close.left, S(kPad) + size + S(2)},
                    TextStyle::kSmall, theme_.text_muted, TextAlign::kLeft);
      if (const float shown = card.fades.Of(kCloseKey); shown > 0) {
        painter_.FillRound(close, static_cast<float>(S(metrics::kButtonRadius)),
                           Faded(theme_.hover, shown));
      }
      painter_.Text(kGlyphClose, close, TextStyle::kIcon,
                    card.on_close ? theme_.text : theme_.text_muted, TextAlign::kCenter);
      const int end = static_cast<int>(area.right) - S(kPad);
      painter_.Text(card.notice.title, {left, S(38), end, S(60)}, TextStyle::kStrong, theme_.text,
                    TextAlign::kLeft);
      painter_.Text(card.notice.body, {left, S(60), end, S(82)}, TextStyle::kBody,
                    theme_.text_muted, TextAlign::kLeft);
      painter_.End();
      GdiFlush();
      buffer.Present();
    }
  }
  EndPaint(hwnd, &ps);
}

LRESULT Notices::OnMessage(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  Card* card = Find(hwnd);
  if (!card) return DefWindowProcW(hwnd, message, wparam, lparam);
  if (LRESULT result = 0;
      card->accessible && card->accessible->OnMessage(message, wparam, lparam, &result)) {
    return result;
  }
  const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
  const RECT close = CloseRect();
  switch (message) {
    case WM_PAINT:
      Paint(hwnd, *card);
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_TIMER:
      if (wparam == kFadeTimer) {
        card->alpha = FadedIn(card->alpha, kFadeSeconds);
        SetLayeredWindowAttributes(hwnd, 0, static_cast<BYTE>(card->alpha), LWA_ALPHA);
        if (card->alpha == 255) FrameClock::Stop(hwnd, kFadeTimer);
        return 0;
      }
      if (wparam == kHoverTimer) {
        if (!card->fades.Step(SecondsSince(card->tick))) FrameClock::Stop(hwnd, kHoverTimer);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      if (card->tracking) {
        SetTimer(hwnd, kLeaveTimer, kAgainMs, nullptr);
      } else {
        End(hwnd, false);
      }
      return 0;
    case WM_MOUSEMOVE:
      if (!card->tracking) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
        card->tracking = TrackMouseEvent(&track) != FALSE;
      }
      if (const bool on = PtInRect(&close, point) != FALSE; on != card->on_close) {
        card->on_close = on;
        AimClose(hwnd, *card);
      }
      return 0;
    case WM_MOUSELEAVE:
      card->tracking = false;
      if (card->on_close) {
        card->on_close = false;
        AimClose(hwnd, *card);
      }
      return 0;
    case WM_LBUTTONUP:
      End(hwnd, !PtInRect(&close, point));
      return 0;
    case WM_CLOSE:
      End(hwnd, false);
      return 0;
    case kChosen:
      End(hwnd, true);
      return 0;
    default:
      return DefWindowProcW(hwnd, message, wparam, lparam);
  }
}

LRESULT CALLBACK Notices::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_NCCREATE) {
    SetWindowLongPtrW(
        hwnd, GWLP_USERDATA,
        reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams));
  }
  auto* self = reinterpret_cast<Notices*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return self ? self->OnMessage(hwnd, message, wparam, lparam)
              : DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace sill
