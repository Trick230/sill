#include "ui/main_window.h"

#include <dwmapi.h>
#include <propsys.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <utility>

#include "core/url_input.h"
#include "platform/win/geometry.h"
#include "ui/back_buffer.h"
#include "ui/frame_clock.h"
#include "ui/motion_allowed.h"

namespace sill {
namespace {

using Kind = SidebarHit::Kind;

// What a button of the column does, for those that only give a command.
std::optional<Command> CommandOf(Kind kind) {
  switch (kind) {
    case Kind::kBack:
      return Command::kBack;
    case Kind::kForward:
      return Command::kForward;
    case Kind::kReload:
      return Command::kReload;
    case Kind::kNewTab:
      return Command::kNewTab;
    case Kind::kHistory:
      return Command::kShowHistory;
    case Kind::kDownloads:
      return Command::kShowDownloads;
    case Kind::kBookmarks:
      return Command::kShowBookmarks;
    case Kind::kExtensions:
      return Command::kShowExtensions;
    case Kind::kSettings:
      return Command::kSettings;
    case Kind::kStar:
      return Command::kToggleBookmark;
    default:
      return std::nullopt;
  }
}

constexpr DWORD kStyle = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
constexpr int kDefaultWidth = 1280;
constexpr int kDefaultHeight = 820;
constexpr int kMinWidth = 560;
constexpr int kMinHeight = 360;
// DWMWA_SYSTEMBACKDROP_TYPE and DWMSBT_TRANSIENTWINDOW, Windows 11 22H2.
constexpr DWORD kSystemBackdropType = 38;
constexpr int kAcrylicBackdrop = 3;
constexpr UINT_PTR kMotionTimer = 100;  // below are the timers of BrowserWindow
constexpr UINT_PTR kCaretTimer = 101;
constexpr int kDragThreshold = 6;
constexpr UINT kZoomMs = 1'500;
constexpr UINT kRemoveNotice = WM_APP + 10;
constexpr UINT kCloseMenu = WM_APP + 11;
constexpr int kAppIcon = 1;  // resources/sill.rc
constexpr size_t kMaxRemoteUrl = 8'192;
constexpr wchar_t kTaskbarId[] = L"Trick230.Sill.Browser";
// PKEY_AppUserModel_ID, without the header that defines every key.
constexpr PROPERTYKEY kTaskbarIdKey{
    {0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};

// Makes the taskbar use the window icon: it draws the logo of a package identity on a plate, and an
// ID for the process does not replace that of the package. Null removes it, as Windows asks before
// the window goes.
void SetTaskbarId(HWND hwnd, const wchar_t* id) {
  ComPtr<IPropertyStore> store;
  if (FAILED(SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(store.Out())))) return;
  PROPVARIANT value{};
  if (id) {
    value.vt = VT_LPWSTR;
    value.pwszVal = const_cast<wchar_t*>(id);  // copied by SetValue
  }
  if (SUCCEEDED(store->SetValue(kTaskbarIdKey, value))) store->Commit();
}

RECT ClientRect(HWND hwnd) {
  RECT rect;
  GetClientRect(hwnd, &rect);
  return rect;
}

LONGLONG Ticks() {
  LARGE_INTEGER ticks;
  QueryPerformanceCounter(&ticks);
  return ticks.QuadPart;
}

POINT PointFrom(LPARAM lparam) { return {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)}; }

Kind KindFromHitCode(WPARAM code) {
  switch (code) {
    case HTMINBUTTON:
      return Kind::kMinimize;
    case HTMAXBUTTON:
      return Kind::kMaximize;
    case HTCLOSE:
      return Kind::kClose;
    default:
      return Kind::kNone;
  }
}

void CopyText(HWND owner, const std::wstring& text) {
  const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
  if (!OpenClipboard(owner)) return;
  if (const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
    void* target = GlobalLock(memory);
    if (target) {
      std::memcpy(target, text.c_str(), bytes);
      GlobalUnlock(memory);
    }
    EmptyClipboard();
    if (!target || !SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
  }
  CloseClipboard();
}

}  // namespace

MainWindow::~MainWindow() {
  accessible_.reset();
  if (hwnd_) {
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    SetTaskbarId(hwnd_, nullptr);
    DestroyWindow(hwnd_);
  }
}

bool MainWindow::Create(HINSTANCE instance, Callbacks callbacks) {
  callbacks_ = std::move(callbacks);
  if (!painter_.Create(instance)) return false;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_DBLCLKS;
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(kAppIcon));
  wc.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(kAppIcon), IMAGE_ICON,
                                             GetSystemMetrics(SM_CXSMICON),
                                             GetSystemMetrics(SM_CYSMICON), LR_SHARED));
  wc.lpszClassName = kMainWindowClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  const UINT dpi = GetDpiForSystem();
  hwnd_ = CreateWindowExW(0, kMainWindowClass, L"Sill", kStyle, CW_USEDEFAULT, CW_USEDEFAULT,
                          Scale(kDefaultWidth, dpi), Scale(kDefaultHeight, dpi), nullptr, nullptr,
                          instance, this);
  if (!hwnd_) return false;
  SetTaskbarId(hwnd_, kTaskbarId);
  dpi_ = UiDpi(GetDpiForWindow(hwnd_), look_.scale);
  AddressField::Callbacks field;
  field.on_text = [this](const std::wstring& text) {
    if (!callbacks_.on_suggest) return;
    suggestions_.Set(callbacks_.on_suggest(text));
    LayoutSuggestions();
    InvalidateSuggestions();
    // Told, not moved to: the keyboard stays in the field.
    if (accessible_ && suggestions_.count() > 0) {
      const size_t n = suggestions_.count();
      accessible_->Announce(std::to_wstring(n) + (n == 1 ? L" suggestion" : L" suggestions"),
                            false);
    }
  };
  field.on_key = [this](UINT key) {
    if (!suggestions_.Move(key == VK_DOWN ? 1 : -1)) return false;
    InvalidateSuggestions();
    if (accessible_) accessible_->Announce(suggestions_.SelectedSaid(), false);
    return true;
  };
  field.on_submit = [this](std::wstring text) {
    if (const auto chosen = suggestions_.Selected()) text = *chosen;
    if (callbacks_.on_input) callbacks_.on_input(std::move(text));
  };
  field.on_cancel = [this] {
    if (field_.in_column()) HideField();
  };
  field.on_typed = [this] { host_.Warm(); };
  field.on_changed = [this] {
    // Infinite when the user turned blinking off.
    if (const UINT blink = GetCaretBlinkTime(); blink != INFINITE) {
      SetTimer(hwnd_, kCaretTimer, blink, nullptr);
    }
    Animate();
    if (!field_.in_column()) InvalidateRect(hwnd_, nullptr, FALSE);
  };
  if (!field_.Create(hwnd_, instance, painter_, std::move(field))) return false;
  Panel::Callbacks panel = callbacks_.panel;
  panel.on_changed = [this] { AnimatePanel(); };
  panel.on_focus = [this] {
    if (accessible_) accessible_->FocusChanged();
  };
  panel_.SetCallbacks(std::move(panel));
  sidebar_.SetAddressNote([this](const Tab& tab) {
    if (host_.IsCertificateIgnored(tab.url)) return std::wstring(L" (not safe)");
    return host_.IsBlockingOff(tab.url) ? std::wstring(L" (ads allowed)") : std::wstring();
  });
  FindBar::Callbacks find;
  find.on_text = [this](const std::wstring& text) {
    find_texts_[model_.active_id()] = {FindPage(), text};
    host_.Find(text, true);
  };
  find.on_step = [this](bool forward) { StepFind(forward); };
  find.on_close = [this] { HideFind(); };
  if (!find_.Create(hwnd_, instance, std::move(find))) return false;
  SuggestionWindow::Callbacks rows;
  rows.paint = [this](Painter& painter) { suggestions_.Paint(painter, theme_); };
  rows.moved = [this](POINT point) {
    if (!suggestions_.OnMouseMove(point, HasMotion())) return;
    rows_moved_ = true;
    Animate();
    InvalidateSuggestions();
  };
  rows.clicked = [this](POINT point, bool middle) { OnClick(point, middle); };
  if (!suggestion_window_.Create(hwnd_, instance, std::move(rows))) return false;
  sidebar_.SetMeasure([this](const std::wstring& text) {
    return static_cast<int>(std::ceil(painter_.Line(text, TextStyle::kBody, dpi_).width));
  });
  if (!menu_.Create(hwnd_, instance)) return false;
  if (!popover_.Create(hwnd_, instance)) return false;
  if (!dialog_.Create(hwnd_, instance) || !link_.Create(hwnd_, instance) ||
      !page_button_.Create(hwnd_, instance,
                           [this] { callbacks_.on_command(Command::kAddExtension); }) ||
      !CreateSidePanel(instance) || !extension_.Create(hwnd_, instance, callbacks_.extension) ||
      !zoom_.Create(hwnd_, instance) || !values_.Create(hwnd_, instance) ||
      !notices_.Create(instance)) {
    return false;
  }
  popover_.SetClicked(callbacks_.on_popover);
  popover_.SetMoved(callbacks_.on_popover_moved);
  popover_.SetMenu(callbacks_.on_popover_menu);
  sidebar_.SetBookmarks(callbacks_.bookmarks);
  sidebar_.SetNavigation([this] {
    return Sidebar::Navigation{.back = host_.CanGoBack(),
                               .forward = host_.CanGoForward(),
                               .reload = host_.ActiveStatus() != PageStatus::kBlank};
  });
  accessible_ = std::make_unique<Accessible>(
      hwnd_, 0,
      Accessible::Source{.items = [this] { return AccessibleItems(); },
                         .invoke = [this](const AccessibleItem& item) { InvokeAccessible(item); },
                         .focus = [this] { return AccessibleFocus(); }});
  host_.Attach(hwnd_, this);
  OnThemeChanged();
  SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
               SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  Layout();
  return true;
}

void MainWindow::Show(int show_command) {
  // A program that hides the windows of what it starts may open a link.
  ShowWindow(hwnd_, show_command == SW_HIDE ? SW_SHOWNORMAL : show_command);
  // The first call may be given the same way by Windows, whatever it asks for.
  if (!IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_SHOWNORMAL);
  UpdateWindow(hwnd_);
}

RECT MainWindow::PageRect() const {
  RECT rect = ClientRect(hwnd_);
  if (fullscreen_) return rect;
  if (sidebar_.is_bar()) {
    rect.top = std::min(sidebar_.Bounds().bottom, rect.bottom);
    if (look_.card) {
      // Under the bar there is already room.
      const int gap = Scale(metrics::kCardGap, dpi_);
      rect.left += gap;
      rect.right = std::max(rect.left, rect.right - gap);
      rect.bottom = std::max(rect.top, rect.bottom - gap);
    }
    return rect;
  }
  (look_.column_right ? rect.right : rect.left) +=
      look_.column_right ? -sidebar_.width() : sidebar_.width();
  if (look_.card) {
    // Beside the column there is already room.
    const int gap = Scale(metrics::kCardGap, dpi_);
    rect.top += gap;
    rect.bottom -= gap;
    if (look_.column_right) {
      rect.left += gap;
    } else {
      rect.right -= gap;
    }
  }
  if (rect.right < rect.left) rect.right = rect.left;
  if (rect.bottom < rect.top) rect.bottom = rect.top;
  return rect;
}

void MainWindow::SetAppearance(const Appearance& look) {
  const bool same = look == look_;
  look_ = look;
  motion_wanted = look.motion;
  if (!hwnd_ || same) return;
  dpi_ = UiDpi(GetDpiForWindow(hwnd_), look_.scale);
  OnThemeChanged();
  Layout();
}

bool MainWindow::HasMotion() const {
  return MotionAllowed() && IsWindowVisible(hwnd_) && !IsIconic(hwnd_);
}

void MainWindow::AnimatePanel() {
  if (!HasMotion()) {
    panel_.SnapMotion();
  } else if (!in_motion_) {
    panel_moved_ = true;
    in_motion_ = true;
    last_frame_ = Ticks();
    FrameClock::Start(hwnd_, kMotionTimer);
  }
  const RECT page = PageRect();
  InvalidateRect(hwnd_, &page, FALSE);
}

void MainWindow::ExtendBackdrop() {
  // From the left across the whole window. A top margin would bring back the system buttons.
  const MARGINS margins{fullscreen_ ? 0 : static_cast<int>(ClientRect(hwnd_).right), 0, 0, 0};
  DwmExtendFrameIntoClientArea(hwnd_, &margins);
}

void MainWindow::Layout() {
  ExtendBackdrop();
  const bool was_bar = sidebar_.is_bar();
  const int width = Scale(look_.column_width, dpi_);
  if (look_.tabs_top) {
    sidebar_.SetBar(std::max(1, static_cast<int>(ClientRect(hwnd_).right)));
  } else {
    sidebar_.SetPlace(look_.column_right ? static_cast<int>(ClientRect(hwnd_).right) - width : 0,
                      look_.column_width, look_.column_right);
  }
  sidebar_.SetDivider(!look_.card);
  sidebar_.SetShown(look_.bookmarks);
  const int corners = IsCard() ? Scale(metrics::kRadius, dpi_) : 0;
  host_.SetCorners(corners);
  panel_.SetCorners(corners);
  sidebar_.SetLayout(static_cast<int>(ClientRect(hwnd_).bottom), dpi_);
  const RECT page = PageRect();
  host_.SetBounds(ToRect(page));
  side_.MoveDocked(ToRECT(host_.SideBounds()));
  host_.SetToolsAllowed(!fullscreen_);
  find_.MoveTo(FindCorner(), dpi_);
  dialog_.MoveTo(PageOnScreen(), dpi_);
  PlacePageButton();
  link_.Hide();
  problem_.SetLayout(PageBesideTools(), dpi_);
  field_.Layout(FieldArea(), dpi_);
  LayoutSuggestions();
  panel_.SetLayout(page, dpi_);
  if (sidebar_.is_bar() || was_bar) sidebar_.RevealActive();
  if (SuggestsOverPage()) InvalidateSuggestions();
  sidebar_.Sync(false);  // sizes changed: nothing to animate
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::Animate() {
  const bool motion = HasMotion();
  sidebar_.Sync(motion);
  if (!motion) field_.SnapMotion();
  column_moved_ = field_moved_ = motion;
  if (motion && !in_motion_) {
    in_motion_ = true;
    last_frame_ = Ticks();
    FrameClock::Start(hwnd_, kMotionTimer);
  }
  InvalidateSidebar();
}

void MainWindow::OnMotionTimer() {
  LARGE_INTEGER frequency;
  QueryPerformanceFrequency(&frequency);
  const LONGLONG now = Ticks();
  const float seconds =
      static_cast<float>(now - last_frame_) / static_cast<float>(frequency.QuadPart);
  // A ring turns for as long as a page loads: 60 times a second is enough for it.
  if (sidebar_.only_rings() && seconds < 0.012f && !field_moved_ && !panel_moved_ && !rows_moved_ &&
      !problem_moved_) {
    return;
  }
  last_frame_ = now;
  const bool column = sidebar_.Step(seconds);
  const bool field = field_.Step(seconds);
  const bool panel = panel_.Step(seconds);
  const bool rows = suggestions_.Step(seconds);
  const bool problem = problem_.Step(seconds);
  if (rows || rows_moved_) InvalidateSuggestions();
  rows_moved_ = rows;
  if ((problem || problem_moved_) && host_.ActiveStatus() == PageStatus::kProblem) {
    const RECT page = PageRect();
    InvalidateRect(hwnd_, &page, FALSE);
  }
  problem_moved_ = problem;
  if (!column && !field && !panel && !rows && !problem) {
    FrameClock::Stop(hwnd_, kMotionTimer);
    in_motion_ = false;
  }
  const bool draw_field = field || field_moved_;
  if (column || column_moved_ || (draw_field && field_.in_column())) InvalidateSidebar();
  if (draw_field && !field_.in_column()) InvalidateRect(hwnd_, nullptr, FALSE);
  if ((panel || panel_moved_) && panel_visible()) {
    const RECT page = PageRect();
    InvalidateRect(hwnd_, &page, FALSE);
  }
  column_moved_ = column;
  field_moved_ = field;
  panel_moved_ = panel;
}

void MainWindow::InvalidateSidebar() {
  const RECT rect = sidebar_.Bounds();
  InvalidateRect(hwnd_, &rect, FALSE);
}

RECT MainWindow::FieldArea() const {
  return field_.in_column() ? sidebar_.AddressRect() : PageRect();
}

void MainWindow::ShowField() {
  const Tab* tab = model_.Find(model_.active_id());
  const bool blank = !tab || tab->IsBlank();
  if (fullscreen_) OnHostFullscreen(false);
  AddressField::Content content;
  if (!blank) content = {EditableUrl(tab->url), tab->url, DisplayHost(tab->url)};
  sidebar_.SetEditing(!blank);
  field_.Show(blank ? PageRect() : sidebar_.AddressRect(), dpi_, !blank, std::move(content));
  suggestions_.Clear();  // what stands there was not typed
  InvalidateSuggestions();
  Animate();
  InvalidateRect(hwnd_, nullptr, FALSE);
}
void MainWindow::SetDownloading(float progress) {
  sidebar_.SetDownloading(progress);
  InvalidateSidebar();
}

void MainWindow::OnBookmarksChanged() {
  if (tile_press_.dragging) EndTilePress(false);  // the tiles are others now
  const LONG before = sidebar_.Bounds().bottom;
  sidebar_.SetLayout(static_cast<int>(ClientRect(hwnd_).bottom), dpi_);
  if (sidebar_.Bounds().bottom != before) Layout();  // the bar has their row, or no longer
  Animate();
}

void MainWindow::SetSpaces(SpaceStrip spaces, Color wash) {
  sidebar_.SetSpaces(std::move(spaces));
  wash_ = wash;
  if (!hwnd_) return;
  sidebar_.SetLayout(static_cast<int>(ClientRect(hwnd_).bottom), dpi_);
  Animate();
}

void MainWindow::ShowPopover(InternalPage page, PopoverPage content, bool brief) {
  if (fullscreen_ && !brief) OnHostFullscreen(false);
  if (fullscreen_ || IsIconic(hwnd_) || !IsWindowVisible(hwnd_)) return;
  popover_.Show(std::move(content), CardPlace(page), theme_, brief, HasMotion());
}

void MainWindow::ShowSiteCard(PopoverPage content) {
  if (fullscreen_ || IsIconic(hwnd_) || !IsWindowVisible(hwnd_)) return;
  popover_.Show(std::move(content), PlaceUnder(sidebar_.SiteRect()), theme_, false, HasMotion());
}

void MainWindow::ShowFolderCard(const std::wstring& folder, PopoverPage content) {
  if (fullscreen_) OnHostFullscreen(false);
  if (fullscreen_ || IsIconic(hwnd_) || !IsWindowVisible(hwnd_)) return;
  const RECT tile = sidebar_.FolderRect(folder);
  popover_.Show(std::move(content),
                IsRectEmpty(&tile) ? CardPlace(InternalPage::kBookmarks) : PlaceUnder(tile), theme_,
                false, HasMotion());
}

Popover::Place MainWindow::PlaceUnder(const RECT& button) const {
  Popover::Place place;
  place.below = true;
  place.corner = {button.left, button.bottom + Scale(metrics::kGap / 2, dpi_)};
  POINT bottom{button.left, ClientRect(hwnd_).bottom};
  ClientToScreen(hwnd_, &place.corner);
  ClientToScreen(hwnd_, &bottom);
  // The window can go on below the screen.
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  if (GetMonitorInfoW(MonitorFromPoint(place.corner, MONITOR_DEFAULTTONEAREST), &monitor)) {
    bottom.y = std::min(bottom.y, monitor.rcWork.bottom);
  }
  place.room = static_cast<int>(bottom.y - place.corner.y) - Scale(metrics::kGap, dpi_);
  place.dpi = dpi_;
  return place;
}

bool MainWindow::CreateSidePanel(HINSTANCE instance) {
  ExtensionPopup::Callbacks side = callbacks_.extension;
  side.on_hidden = [this] { host_.SetSideRoom(0); };
  return side_.CreateDocked(hwnd_, instance, std::move(side));
}

void MainWindow::HideExtensionViews() {
  extension_.Hide();
  side_.Hide();
  host_.extension_events().Clear();
}

void MainWindow::ShowSidePanel(const std::wstring& url) {
  constexpr int kSideWidth = 360;  // as other browsers have it
  const bool again = side_.visible() && side_.url() == url;
  side_.Hide();
  if (again) return;
  if (fullscreen_) OnHostFullscreen(false);
  host_.SetSideRoom(Scale(kSideWidth, dpi_));
  side_.ShowDocked(url, ToRECT(host_.SideBounds()));
}

void MainWindow::ShowExtension(const std::wstring& url) {
  if (fullscreen_) OnHostFullscreen(false);
  const Popover::Place place = CardPlace(InternalPage::kExtensions);
  extension_.Show(url, place.corner, place.at_right, place.below, place.room, dpi_, theme_);
}

void MainWindow::CopySecret(const std::wstring& text) {
  if (!OpenClipboard(hwnd_)) return;
  EmptyClipboard();
  for (const wchar_t* name : {L"ExcludeClipboardContentFromMonitorProcessing",
                              L"CanIncludeInClipboardHistory", L"CanUploadToCloudClipboard"}) {
    const HGLOBAL no = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
    if (no && !SetClipboardData(RegisterClipboardFormatW(name), no)) GlobalFree(no);
  }
  const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
  if (const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
    if (void* to = GlobalLock(memory)) {
      std::memcpy(to, text.c_str(), bytes);
      GlobalUnlock(memory);
    }
    if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
  }
  CloseClipboard();
}

void MainWindow::ForgetSecret(const std::wstring& text) {
  bool open = false;
  for (int i = 0; i < 10 && !open; ++i) {
    open = OpenClipboard(hwnd_) != FALSE;  // another program may have it for a moment
    if (!open) Sleep(20);
  }
  if (!open) return;
  bool same = false;
  if (const HANDLE memory = GetClipboardData(CF_UNICODETEXT)) {
    if (const auto* data = static_cast<const wchar_t*>(GlobalLock(memory))) {
      same = text == data;
      GlobalUnlock(memory);
    }
  }
  if (same) EmptyClipboard();
  CloseClipboard();
}

void MainWindow::SetPageButton(std::wstring text) {
  page_button_text_ = std::move(text);
  PlacePageButton();
}

void MainWindow::PlacePageButton() {
  if (page_button_text_.empty() || fullscreen_ || IsIconic(hwnd_) || !IsWindowVisible(hwnd_)) {
    page_button_.Hide();
    return;
  }
  const RECT page = PageOnScreen();
  const int gap = Scale(metrics::kGap, dpi_);
  page_button_.Show(page_button_text_, {page.right - 3 * gap, page.top + gap}, true,
                    static_cast<int>(page.right - page.left), dpi_, theme_, 0);
}

Popover::Place MainWindow::CardPlace(InternalPage page) const {
  RECT button = sidebar_.FooterRect(page == InternalPage::kHistory      ? 0
                                    : page == InternalPage::kDownloads  ? 1
                                    : page == InternalPage::kExtensions ? 3
                                                                        : 2);
  if (IsRectEmpty(&button)) button = sidebar_.MoreRect();  // its button is in the menu of the bar
  Popover::Place place;
  if (sidebar_.is_bar()) {
    place.at_right = place.below = true;
    place.corner = {button.right, button.bottom + Scale(metrics::kGap, dpi_)};
    place.room =
        static_cast<int>(ClientRect(hwnd_).bottom - place.corner.y) - Scale(metrics::kGap, dpi_);
    place.dpi = dpi_;
    ClientToScreen(hwnd_, &place.corner);
    return place;
  }
  place.at_right = look_.column_right;
  place.corner = {place.at_right ? sidebar_.AddressRect().right : button.left,
                  button.top - Scale(metrics::kGap, dpi_)};
  place.room = static_cast<int>(place.corner.y) - Scale(metrics::kGap, dpi_);
  place.dpi = dpi_;
  ClientToScreen(hwnd_, &place.corner);
  return place;
}

RECT MainWindow::PageBesideTools() const {
  RECT page = PageRect();
  const RECT tools = ToRECT(host_.ToolsGap());
  if (tools.right > tools.left) page.right = tools.left;
  return page;
}

RECT MainWindow::PageOnScreen() const {
  RECT page = PageBesideTools();
  MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&page), 2);
  return page;
}

void MainWindow::End() {
  ended_ = true;
  // Windows of their own, which stay when this one is hidden.
  HideFind();
  page_button_.Hide();
  zoom_.Hide();
}

void MainWindow::Ask(Question question, QuestionDone done) {
  if (ended_) {
    done(std::nullopt);
    return;
  }
  asks_.push_back({std::move(question), std::move(done)});
  if (!asking_) NextAsk();
}

void MainWindow::NextAsk() {
  if (ended_) {
    for (Asked& asked : std::exchange(asks_, {})) asked.done(std::nullopt);
    return;
  }
  if (asks_.empty()) {
    ShowQuestion();
    return;
  }
  Asked asked = std::move(asks_.front());
  asks_.pop_front();
  menu_.Hide();
  popover_.Hide();
  dialog_.Hide();
  question_ = 0;
  asking_ = true;
  // Not while something else is written, nor over another program.
  const HWND front = GetForegroundWindow();
  const bool focus = !field_.HasFocus() && (front == hwnd_ || GetWindow(front, GW_OWNER) == hwnd_);
  dialog_.Show(std::move(asked.question), PageOnScreen(), dpi_, theme_, HasMotion(), focus,
               [this, done = std::move(asked.done)](std::optional<Answer> answer) {
                 asking_ = false;
                 done(std::move(answer));
                 if (!asking_) NextAsk();
               });
}

void MainWindow::OnHostPick(const PickRequest& request, const Rect& host_place) {
  const RECT place = ToRECT(host_place);
  RECT control = place;
  MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&control), 2);
  popover_.Hide();
  const bool form =
      request.kind == PickRequest::Kind::kAddress || request.kind == PickRequest::Kind::kCard;
  if (form || request.kind == PickRequest::Kind::kLogin) {
    std::vector<MenuItem> logins;
    for (const std::wstring& name : form
                                        ? callbacks_.forms(request.kind == PickRequest::Kind::kCard)
                                        : callbacks_.logins(request.value, request.min == L"new")) {
      MenuItem item;
      item.id = static_cast<int>(logins.size()) + 1;
      item.text = name;
      logins.push_back(std::move(item));
    }
    if (logins.empty()) {
      host_.Choose(std::nullopt);
      return;
    }
    menu_.ShowList(std::move(logins), control, dpi_, theme_, HasMotion(),
                   [this, form](std::optional<int> chosen) {
                     login_list_ = false;
                     if (std::exchange(login_held_, false)) host_.HoldKeys(false);
                     if (chosen && form) {
                       callbacks_.on_form_chosen(static_cast<size_t>(*chosen - 1));
                     } else if (chosen) {
                       callbacks_.on_login_chosen(static_cast<size_t>(*chosen - 1));
                     } else {
                       host_.Choose(std::nullopt);
                     }
                   });
    menu_.ArmLater();
    login_list_ = true;
    return;
  }
  if (request.kind != PickRequest::Kind::kList) {
    values_.Show(request, control, dpi_, theme_,
                 [this](const std::optional<std::wstring>& value, bool last) {
                   if (value) {
                     host_.PutValue(*value, last);
                   } else {
                     host_.Choose(std::nullopt);
                   }
                 });
    return;
  }
  std::vector<MenuItem> items;
  for (const PickOption& option : request.options) {
    MenuItem item;
    item.id = option.index + 1;
    if (option.index < 0) item.id = -1;  // the name of a group
    item.text = option.text;
    item.enabled = option.enabled;
    item.checked = option.index >= 0 && option.index == request.selected;
    items.push_back(std::move(item));
  }
  menu_.ShowList(std::move(items), control, dpi_, theme_, HasMotion(),
                 [this](std::optional<int> chosen) {
                   host_.Choose(chosen ? std::optional(*chosen - 1) : std::nullopt);
                 });
}

void MainWindow::OnHostHeldKey(const std::wstring& key) {
  values_.visible() ? values_.OnPageKey(key) : menu_.OnPageKey(key);
}

void MainWindow::OnHostPickClosed() {
  menu_.Hide();
  values_.Hide();
}

void MainWindow::ShowQuestion() {
  if (asking_) return;
  const TabHost::Pending* pending = host_.FrontQuestion();
  const bool seen = pending && IsWindowVisible(hwnd_) && !IsIconic(hwnd_);
  const uint32_t serial = seen ? pending->serial : 0;
  if (serial == question_ && dialog_.visible() == seen) return;
  const bool had_focus = dialog_.HasFocus();
  question_ = serial;
  if (!seen) {
    dialog_.Hide();
    if (had_focus) OnFocus();
    return;
  }
  menu_.Hide();
  popover_.Hide();
  link_.Hide();
  // Not while something else is written, nor over another program.
  const bool ours = GetForegroundWindow() == hwnd_ || had_focus || find_.HasFocus();
  const bool focus = ours && pending->question.urgent && !field_.HasFocus();
  dialog_.Show(pending->question, PageOnScreen(), dpi_, theme_, HasMotion(), focus,
               [this, serial](std::optional<Answer> answer) {
                 question_ = 0;
                 host_.AnswerQuestion(serial, std::move(answer));
                 if (!dialog_.visible() && GetForegroundWindow() == hwnd_) OnFocus();
               });
}

void MainWindow::OnHostQuestion() { ShowQuestion(); }

void MainWindow::OnHostStatus(const std::wstring& text) {
  const RECT page = PageOnScreen();
  if (text.empty() || dialog_.visible() || !IsWindowVisible(hwnd_) || IsIconic(hwnd_)) {
    link_.Hide();
    return;
  }
  const int gap = Scale(metrics::kGap, dpi_);
  link_.Show(text, {page.left + gap, page.bottom - gap}, false,
             static_cast<int>(page.right - page.left) * 3 / 5, dpi_, theme_, 0);
}

void MainWindow::OnHostZoom(double factor) {
  const RECT page = PageOnScreen();
  const int gap = Scale(metrics::kGap, dpi_);
  zoom_.Show(std::to_wstring(std::lround(factor * 100)) + L"%",
             {page.right - 2 * gap, page.top + gap}, true, static_cast<int>(page.right - page.left),
             dpi_, theme_, kZoomMs);
}

void MainWindow::OnHostNotice(TabId id, std::shared_ptr<PageNotice> notice,
                              const std::wstring& origin) {
  Notice card;
  card.title = notice->Title();
  card.body = notice->Body();
  card.site = origin;
  card.stays = notice->Stays();
  card.clicked = [this, id, notice] {
    notice->Clicked();
    notice->Closed();
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
    callbacks_.on_show_tab(id);
  };
  card.closed = [notice] { notice->Closed(); };
  const uint32_t number = notices_.Show(std::move(card), dpi_, theme_);
  if (number == 0) return;
  notice->Shown();
  notice->OnCloseRequested(
      [hwnd = hwnd_, number] { PostMessageW(hwnd, kRemoveNotice, number, 0); });
}

void MainWindow::OnHostOutside(const std::wstring& uri) {
  if (callbacks_.on_outside) callbacks_.on_outside(uri);
}

void MainWindow::OnHostPermissions() {
  if (callbacks_.on_permissions) callbacks_.on_permissions();
}

void MainWindow::ClickProblem(ProblemView::Button button) {
  if (button == ProblemView::Button::kSecond) {
    callbacks_.on_command(Command::kIgnoreProblem);
  } else if (button == ProblemView::Button::kMain) {
    problem_.leaves() ? host_.GoBack() : host_.Reload();
  }
}

POINT MainWindow::FindCorner() const {
  const RECT page = PageRect();
  const int gap = Scale(metrics::kGap, dpi_);
  const RECT tools = ToRECT(host_.ToolsGap());
  const LONG right = tools.right > tools.left ? tools.left : page.right;
  POINT corner{right - 2 * gap, page.top + gap};
  ClientToScreen(hwnd_, &corner);
  return corner;
}

void MainWindow::ShowFind() {
  if (host_.ActiveStatus() != PageStatus::kLive) return;
  const bool again = find_.visible();
  if (!again) FollowFind();
  find_.Show(FindCorner(), dpi_, theme_, HasMotion());
  HideField();  // once it has not the focus, which it would give to the page
  if (!again && !find_.text().empty()) host_.Find(find_.text(), true);
}

std::wstring MainWindow::FindPage() const {
  const Tab* tab = model_.Find(model_.active_id());
  return tab ? tab->url.substr(0, tab->url.find(L'#')) : std::wstring();
}

void MainWindow::FollowFind() {
  // Each page has a text of its own, and another page in the tab starts with none.
  const auto it = find_texts_.find(model_.active_id());
  const bool same = it != find_texts_.end() && it->second.page == FindPage();
  if (it != find_texts_.end() && !same) find_texts_.erase(it);
  std::wstring text = same ? find_texts_[model_.active_id()].text : std::wstring();
  if (text != find_.text()) find_.SetQuery(std::move(text));
}

void MainWindow::HideFind() {
  if (!find_.visible()) return;
  host_.StopFind();
  found_ = 0;
  find_.Hide();
}

void MainWindow::StepFind(bool forward) {
  if (!find_.text().empty() && host_.ActiveStatus() == PageStatus::kLive) {
    host_.Find(find_.text(), forward);
  }
}

void MainWindow::OnHostFound(int index, int count) {
  found_ = count;
  find_.SetFound(index, count);
}

void MainWindow::LayoutSuggestions() {
  suggestions_.SetLayout(field_.box(), static_cast<int>(ClientRect(hwnd_).bottom), dpi_,
                         field_.in_column() && !sidebar_.is_bar());
}

// Under the bar is the page, which would cover them.
bool MainWindow::SuggestsOverPage() const { return sidebar_.is_bar() && field_.in_column(); }

void MainWindow::InvalidateSuggestions() {
  if (SuggestsOverPage()) {
    if (field_.visible() && suggestions_.visible()) {
      suggestion_window_.Show(suggestions_.Box(), dpi_, theme_);
    } else {
      suggestion_window_.Hide();
    }
    return;
  }
  suggestion_window_.Hide();
  if (field_.in_column()) {
    InvalidateSidebar();
  } else {
    InvalidateRect(hwnd_, nullptr, FALSE);
  }
}

void MainWindow::ShowPanel(PanelPage page, bool fresh) {
  side_.Hide();  // it would cover a part of it
  panel_.SetLayout(PageRect(), dpi_);
  panel_.Set(std::move(page), fresh);
  if (accessible_) accessible_->Changed();
}

void MainWindow::HideField() {
  if (!field_.visible()) return;
  const bool focused = field_.HasFocus();
  field_.Hide();
  suggestions_.Clear();
  suggestion_window_.Hide();
  if (callbacks_.on_field_closed) callbacks_.on_field_closed();
  sidebar_.SetEditing(false);
  Animate();
  InvalidateRect(hwnd_, nullptr, FALSE);
  if (focused) {
    SetFocus(hwnd_);
    OnFocus();
  }
}

void MainWindow::OnTabsChanged() {
  if (accessible_) accessible_->Changed();
  const Tab* tab = model_.Find(model_.active_id());
  const bool blank = !tab || tab->IsBlank();
  std::wstring title = blank ? L"Sill" : (tab->title.empty() ? DisplayHost(tab->url) : tab->title);
  SetWindowTextW(hwnd_, title.c_str());
  if (const auto it = find_texts_.find(model_.active_id());
      find_.visible() && it != find_texts_.end() && it->second.page != FindPage()) {
    host_.StopFind();
    FollowFind();
  }
  if (!blank && field_.visible() && !field_.in_column()) HideField();
  if (callbacks_.on_tabs_shown) callbacks_.on_tabs_shown();
  sidebar_.SetLayout(static_cast<int>(ClientRect(hwnd_).bottom), dpi_);
  Animate();
}

void MainWindow::OnActiveTabChanged(TabId, TabId current) {
  if (!popover_.brief()) popover_.Hide();
  menu_.Hide();
  values_.Hide();
  link_.Hide();
  zoom_.Hide();
  problem_.Set(host_.Problem(), host_.CanGoBack());
  HideFind();
  if (fullscreen_) OnHostFullscreen(false);
  const Tab* tab = model_.Find(current);
  if (!tab || tab->IsBlank()) {
    ShowField();
  } else {
    HideField();
  }
  // The engine window that had the focus may be gone, and shortcuts with it.
  if (GetForegroundWindow() == hwnd_ && !field_.visible()) {
    SetFocus(hwnd_);
    OnFocus();
  }
  ShowQuestion();
  extension_.Hide();
  if (callbacks_.on_page_shown) callbacks_.on_page_shown();
  sidebar_.RevealActive();
  Animate();
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::OnHostPageChanged() {
  if (host_.ActiveStatus() != PageStatus::kLive) HideFind();
  problem_.Set(host_.Problem(), host_.CanGoBack());
  problem_.SetLayout(PageBesideTools(), dpi_);
  find_.MoveTo(FindCorner(), dpi_);
  dialog_.MoveTo(PageOnScreen(), dpi_);
  ShowQuestion();
  if (callbacks_.on_page_shown) callbacks_.on_page_shown();
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::OnHostFullscreen(bool on) {
  if (on == fullscreen_) return;
  menu_.Hide();
  side_.Hide();
  fullscreen_ = on;
  popover_.Hide();
  if (on) {
    field_.Hide();
    suggestions_.Clear();
    suggestion_window_.Hide();
    if (callbacks_.on_field_closed) callbacks_.on_field_closed();
    placement_.length = sizeof(placement_);
    GetWindowPlacement(hwnd_, &placement_);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT& r = monitor.rcMonitor;
    SetWindowLongPtrW(
        hwnd_, GWL_STYLE,
        static_cast<LONG_PTR>((kStyle & ~static_cast<DWORD>(WS_OVERLAPPEDWINDOW)) | WS_POPUP) |
            (GetWindowLongPtrW(hwnd_, GWL_STYLE) & WS_VISIBLE));
    SetWindowPos(hwnd_, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_FRAMECHANGED);
  } else {
    SetWindowLongPtrW(
        hwnd_, GWL_STYLE,
        static_cast<LONG_PTR>(kStyle) | (GetWindowLongPtrW(hwnd_, GWL_STYLE) & WS_VISIBLE));
    SetWindowPlacement(hwnd_, &placement_);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
  }
  Layout();
}

bool MainWindow::HandleKey(UINT key, bool repeated) {
  const bool control = GetKeyState(VK_CONTROL) < 0;
  const bool shift = GetKeyState(VK_SHIFT) < 0;
  if (login_list_ && menu_.visible() && key != VK_UP && key != VK_DOWN && key != VK_ESCAPE &&
      !(key == VK_RETURN && login_held_) && key != VK_SHIFT && key != VK_CONTROL &&
      key != VK_MENU) {
    // The caret moves in the field. Later: this may be inside a call of the engine.
    PostMessageW(hwnd_, kCloseMenu, 0, 0);
  } else if (menu_.visible() && menu_.OnOwnerKey(key)) {
    // From here on Enter is for the list, and not for the form.
    if (login_list_ && (key == VK_UP || key == VK_DOWN)) {
      login_held_ = true;
      host_.HoldKeys(true);
    }
    return true;
  }
  if (GetKeyState(VK_MENU) < 0) {
    if (control || shift || (key != VK_LEFT && key != VK_RIGHT) ||
        host_.ActiveStatus() != PageStatus::kProblem) {
      return callbacks_.on_extension_key && callbacks_.on_extension_key(key, repeated);
    }
    PostMessageW(hwnd_, WM_COMMAND,
                 static_cast<WPARAM>(key == VK_LEFT ? Command::kBack : Command::kForward), 0);
    return true;
  }
  Command command;
  if (control && key == 'T') {
    command = shift ? Command::kReopenTab : Command::kNewTab;
  } else if (control && key == VK_TAB) {
    command = shift ? Command::kPreviousTab : Command::kNextTab;
  } else if (control && shift && key == 'B') {
    command = Command::kToggleBlocking;
  } else if (control && !shift && (key == 'W' || key == VK_F4)) {
    command = Command::kCloseTab;
  } else if (control && shift && key == 'N') {
    if (repeated) return true;
    command = Command::kPrivate;
  } else if (control && shift && key >= '1' && key <= '9') {
    command = static_cast<Command>(static_cast<int>(Command::kSelectSpace1) +
                                   static_cast<int>(key - '1'));
  } else if (control && !shift && key == 'H') {
    if (repeated) return true;
    command = Command::kShowHistory;
  } else if (control && !shift && key == 'F' && host_.ActiveStatus() == PageStatus::kLive) {
    command = Command::kFind;
  } else if (!control && key == VK_F3 && host_.ActiveStatus() == PageStatus::kLive) {
    command = !find_.visible() ? Command::kFind
              : shift          ? Command::kFindPrevious
                               : Command::kFindNext;
  } else if ((!control && key == VK_F12) || (control && shift && (key == 'I' || key == 'J'))) {
    if (repeated) return true;
    command = Command::kDevTools;
  } else if (control && !shift && key == 'D') {
    if (repeated) return true;  // held down: it would come and go
    command = Command::kToggleBookmark;
  } else if (control && shift && key == 'O') {
    if (repeated) return true;
    command = Command::kShowBookmarks;
  } else if (control && !shift && key == 'J') {
    if (repeated) return true;
    command = Command::kShowDownloads;
  } else if (control && !shift && key == VK_OEM_COMMA) {
    command = Command::kSettings;
  } else if (control && !shift && key == 'L') {
    command = Command::kFocusField;
  } else if (control && !shift && key >= '1' && key <= '8') {
    command =
        static_cast<Command>(static_cast<int>(Command::kSelectTab1) + static_cast<int>(key - '1'));
  } else if (control && !shift && (key == '0' || key == VK_NUMPAD0) &&
             host_.ActiveStatus() == PageStatus::kLive) {
    command = Command::kZoomReset;
  } else if (control && !shift && key == '9') {
    command = Command::kSelectLastTab;
  } else if ((key == VK_F5 || (control && key == 'R')) &&
             (host_.ActiveStatus() != PageStatus::kLive || find_.HasFocus())) {
    command = Command::kReload;  // a live page reloads itself
  } else {
    return control && callbacks_.on_extension_key && callbacks_.on_extension_key(key, repeated);
  }
  PostMessageW(hwnd_, WM_COMMAND, static_cast<WPARAM>(command), 0);
  return true;
}

void MainWindow::EndTilePress(bool released) {
  if (!tile_press_.on) return;
  const TilePress press = tile_press_;
  tile_press_ = {};
  sidebar_.EndTileDrag();
  if (GetCapture() == hwnd_) ReleaseCapture();
  const size_t from = sidebar_.TileBookmark(press.from);
  const size_t to = sidebar_.TileBookmark(press.to);
  if (from == Sidebar::kNoBookmark) {
    const std::wstring* folder = sidebar_.TileFolder(press.from);
    const std::wstring* place = sidebar_.TileFolder(press.to);
    if (folder && released && !press.dragging) {
      callbacks_.on_folder(*folder);
    } else if (folder && place && released && press.from != press.to) {
      callbacks_.on_folder_moved(std::wstring(*folder), std::wstring(*place));
    }
  } else if (const std::wstring* into = sidebar_.TileFolder(press.into); into && press.dragging) {
    if (released) {
      callbacks_.on_bookmark_filed(std::wstring(callbacks_.bookmarks().items()[from].url),
                                   std::wstring(*into));
    }
  } else if (released && press.dragging && to != Sidebar::kNoBookmark && from != to) {
    callbacks_.on_bookmark_moved(from, to);
  } else if (released && !press.dragging) {
    callbacks_.on_bookmark(std::wstring(callbacks_.bookmarks().items()[from].url), false);
  }
  Animate();
}

std::vector<AccessibleItem> MainWindow::AccessibleItems() const {
  std::vector<AccessibleItem> items;
  if (!fullscreen_) items = sidebar_.AccessibleItems();
  if (panel_visible()) std::ranges::move(panel_.AccessibleItems(), std::back_inserter(items));
  return items;
}

void MainWindow::InvokeAccessible(const AccessibleItem& item) {
  if (item.kind >= 100) {  // of the panel
    if (panel_visible()) panel_.Invoke(item);
    return;
  }
  // As a click on the column does first.
  popover_.Hide();
  const auto kind = static_cast<Kind>(item.kind);
  if (field_.visible() && field_.in_column() && kind != Kind::kAddress) HideField();
  const auto tab = std::ranges::find_if(model_.tabs(), [&item](const Tab& t) {
    return static_cast<int>(t.id & 0x7FFFFFFF) == item.which;
  });
  const bool has_tab = tab != model_.tabs().end();
  switch (kind) {
    case Kind::kMinimize:
      PostMessageW(hwnd_, WM_SYSCOMMAND, SC_MINIMIZE, 0);
      break;
    case Kind::kMaximize:
      PostMessageW(hwnd_, WM_SYSCOMMAND, IsZoomed(hwnd_) ? SC_RESTORE : SC_MAXIMIZE, 0);
      break;
    case Kind::kClose:
      PostMessageW(hwnd_, WM_SYSCOMMAND, SC_CLOSE, 0);
      break;
    case Kind::kTab:
      if (!has_tab) break;
      model_.Select(tab->id);
      host_.ReloadStopped();
      break;
    case Kind::kTabClose:
      if (has_tab) host_.Close(tab->id);
      break;
    case Kind::kTabSound:
      if (has_tab) host_.SetMuted(tab->id, !tab->muted);
      break;
    case Kind::kTile: {
      // What a click does, without one: the part may be out of sight or under something.
      const auto tile = static_cast<size_t>(item.which);
      if (const size_t index = sidebar_.TileBookmark(tile); index != Sidebar::kNoBookmark) {
        callbacks_.on_bookmark(std::wstring(callbacks_.bookmarks().items()[index].url), false);
      } else if (const std::wstring* folder = sidebar_.TileFolder(tile)) {
        callbacks_.on_folder(*folder);
      }
      break;
    }
    case Kind::kSpace:
      callbacks_.on_space(static_cast<size_t>(item.which));
      break;
    case Kind::kProfile: {
      const RECT button = sidebar_.ProfileRect();
      callbacks_.on_profile_menu({button.left, sidebar_.is_bar() ? button.bottom : button.top});
      break;
    }
    case Kind::kAddress:
      ShowField();
      break;
    case Kind::kSite:
      if (callbacks_.on_site_card) callbacks_.on_site_card();
      break;
    case Kind::kMore:
      ShowMoreMenu();
      break;
    default:
      if (const auto command = CommandOf(kind)) {
        callbacks_.on_command(*command);
      }
      break;
  }
}

std::optional<AccessibleItem> MainWindow::AccessibleFocus() const {
  if (GetFocus() != hwnd_ || !panel_visible()) return std::nullopt;
  return panel_.FocusedItem();
}

void MainWindow::ShowMenu(std::vector<MenuItem> items, POINT point, Menu::Done done) {
  popover_.Hide();
  ClientToScreen(hwnd_, &point);
  menu_.Show(std::move(items), point, dpi_, theme_, HasMotion(), std::move(done));
}

void MainWindow::OnHostMenu(std::vector<MenuItem> items, Point point, Menu::Done done) {
  ShowMenu(std::move(items), ToPOINT(point), std::move(done));
}

void MainWindow::OnTileMenu(size_t tile, POINT point) {
  enum { kOpen = 1, kRemove, kOpenAll, kRename };
  if (const std::wstring* folder = sidebar_.TileFolder(tile)) {
    ShowMenu(
        {{.id = kOpen, .text = L"Show", .keys = {}, .children = {}},
         {.id = kOpenAll, .text = L"Open all in new tabs", .keys = {}, .children = {}},
         {.id = kRename, .text = L"Rename folder\u2026", .keys = {}, .children = {}},
         MenuLine(),
         {.id = kRemove, .text = L"Remove folder, keep bookmarks", .keys = {}, .children = {}}},
        point, [this, name = *folder](std::optional<int> chosen) {
          if (chosen == kOpen) callbacks_.on_folder(name);
          if (chosen == kOpenAll) callbacks_.on_folder_open_all(name);
          if (chosen == kRename) callbacks_.on_folder_rename(name);
          if (chosen == kRemove) callbacks_.on_folder_removed(name);
        });
    return;
  }
  const size_t index = sidebar_.TileBookmark(tile);
  if (index == Sidebar::kNoBookmark) return;
  ClientToScreen(hwnd_, &point);
  ShowBookmarkMenu(callbacks_.bookmarks().items()[index].url, point);
}

void MainWindow::ShowBookmarkMenu(const std::wstring& url, POINT point) {
  enum { kOpen = 1, kOpenBehind, kCopy, kEdit, kRemove, kFolder, kNewFolder, kNoFolder, kFolders };
  ScreenToClient(hwnd_, &point);
  const Bookmarks& marks = callbacks_.bookmarks();
  const auto mark = std::ranges::find(marks.items(), url, &Visit::url);
  if (mark == marks.items().end()) return;
  const std::wstring in = marks.FolderOf(static_cast<size_t>(mark - marks.items().begin()));
  std::vector<std::wstring> folders = marks.folders();
  std::vector<MenuItem> places;
  for (size_t i = 0; i < folders.size(); ++i) {
    places.push_back({.id = kFolders + static_cast<int>(i),
                      .text = folders[i],
                      .keys = {},
                      .checked = folders[i] == in,
                      .children = {}});
  }
  if (!places.empty()) places.push_back(MenuLine());
  places.push_back({.id = kNewFolder, .text = L"New folder\u2026", .keys = {}, .children = {}});
  if (!in.empty()) {
    places.push_back({.id = kNoFolder, .text = L"Take out of folder", .keys = {}, .children = {}});
  }
  ShowMenu({{.id = kOpen, .text = L"Open", .keys = {}, .children = {}},
            {.id = kOpenBehind, .text = L"Open in a new tab", .keys = {}, .children = {}},
            {.id = kCopy, .text = L"Copy address", .keys = {}, .children = {}},
            {.id = kEdit, .text = L"Edit\u2026", .keys = {}, .children = {}},
            {.id = kFolder, .text = L"Folder", .keys = {}, .children = std::move(places)},
            MenuLine(),
            {.id = kRemove, .text = L"Remove bookmark", .keys = {}, .children = {}}},
           point, [this, url, folders = std::move(folders)](std::optional<int> chosen) {
             if (chosen == kOpen) callbacks_.on_bookmark(url, false);
             if (chosen == kOpenBehind) callbacks_.on_bookmark(url, true);
             if (chosen == kCopy) CopyText(hwnd_, url);
             if (chosen == kEdit) callbacks_.on_bookmark_edit(url);
             if (chosen == kRemove) callbacks_.on_bookmark_removed(url);
             if (chosen == kNewFolder) callbacks_.on_bookmark_new_folder(url);
             if (chosen == kNoFolder) callbacks_.on_bookmark_filed(url, {});
             if (chosen && *chosen >= kFolders) {
               callbacks_.on_bookmark_filed(url, folders[static_cast<size_t>(*chosen - kFolders)]);
             }
           });
}

void MainWindow::OnTabMenu(TabId id, POINT point) {
  const Tab* tab = model_.Find(id);
  if (!tab) return;
  enum { kNewTab = 1, kCopy, kPin, kMute, kGroup, kClose, kCloseOthers, kCloseBelow, kGroupFirst };
  constexpr const wchar_t* kGroupNames[TabModel::kGroups] = {L"None",  L"Blue", L"Green",
                                                             L"Amber", L"Red",  L"Purple"};
  MenuItem group;
  group.id = kGroup;
  group.text = L"Group";
  for (int i = 0; i < TabModel::kGroups; ++i) {
    MenuItem one;
    one.id = kGroupFirst + i;
    one.text = kGroupNames[i];
    one.checked = tab->group == i;
    group.children.push_back(std::move(one));
  }
  const auto& tabs = model_.tabs();
  const bool others = tabs.size() > 1;
  const bool below = others && tabs.back().id != id;
  const bool has_address = !tab->IsBlank();
  ShowMenu(
      {{.id = kNewTab, .text = L"New tab", .keys = L"Ctrl+T", .children = {}},
       MenuLine(),
       {.id = kCopy, .text = L"Copy address", .keys = {}, .enabled = has_address, .children = {}},
       {.id = kPin,
        .text = tab->pinned ? L"Unpin" : L"Pin",
        .keys = {},
        .enabled = has_address,
        .children = {}},
       {.id = kMute,
        .text = tab->muted ? L"Unmute" : L"Mute",
        .keys = {},
        .enabled = has_address,
        .children = {}},
       group,
       MenuLine(),
       {.id = kClose, .text = L"Close tab", .keys = L"Ctrl+W", .children = {}},
       {.id = kCloseOthers,
        .text = L"Close the others",
        .keys = {},
        .enabled = others,
        .children = {}},
       {.id = kCloseBelow,
        .text = L"Close those below",
        .keys = {},
        .enabled = below,
        .children = {}}},
      point,
      [this, id, url = tab->url, pinned = tab->pinned,
       muted = tab->muted](std::optional<int> chosen) {
        if (chosen == kPin) model_.Pin(id, !pinned);
        if (chosen == kMute) host_.SetMuted(id, !muted);
        if (chosen && *chosen >= kGroupFirst) model_.SetGroup(id, *chosen - kGroupFirst);
        if (chosen == kNewTab) callbacks_.on_command(Command::kNewTab);
        if (chosen == kCopy) CopyText(hwnd_, url);
        if (chosen == kClose) host_.Close(id);
        if ((chosen != kCloseOthers && chosen != kCloseBelow) || !model_.IsHere(id)) return;
        std::vector<TabId> closing;
        bool after = false;
        for (const Tab& other : model_.tabs()) {
          if (other.id == id) {
            after = true;
          } else if (!other.pinned && (chosen == kCloseOthers || after)) {
            closing.push_back(other.id);
          }
        }
        // First, so that none of those that go comes in front on the way.
        if (std::ranges::find(closing, model_.active_id()) != closing.end()) model_.Select(id);
        for (const TabId other : closing) host_.Close(other);
      });
}

void MainWindow::ShowMoreMenu() {
  const auto glyph = [](int code) { return std::wstring(1, static_cast<wchar_t>(code)); };
  const auto item = [&](Command command, const wchar_t* text, const wchar_t* keys, int code) {
    return MenuItem{.id = static_cast<int>(command) + 1,
                    .text = text,
                    .keys = keys,
                    .children = {},
                    .glyph = glyph(code)};
  };
  const RECT button = sidebar_.MoreRect();
  ShowMenu({item(Command::kNewTab, L"New tab", L"Ctrl+T", 0xE710),
            item(Command::kPrivate, L"Private tabs", L"Ctrl+Shift+N", 0xE727), MenuLine(),
            item(Command::kHistory, L"History", L"Ctrl+H", 0xE81C),
            item(Command::kDownloads, L"Downloads", L"Ctrl+J", 0xE896),
            item(Command::kBookmarks, L"Bookmarks", L"Ctrl+Shift+O", 0xE728),
            item(Command::kShowExtensions, L"Extensions", L"", 0xEA86), MenuLine(),
            item(Command::kZoomReset, L"Usual size", L"Ctrl+0", 0xE8E9),
            item(Command::kFind, L"Find in the page", L"Ctrl+F", 0xE721),
            item(Command::kDevTools, L"Developer tools", L"F12", 0xE943), MenuLine(),
            item(Command::kSettings, L"Settings", L"Ctrl+,", 0xE713)},
           {button.left,
            sidebar_.is_bar() ? button.bottom + Scale(metrics::kGap / 2, dpi_) : button.top},
           [this](std::optional<int> chosen) {
             if (chosen && *chosen > 0) callbacks_.on_command(static_cast<Command>(*chosen - 1));
           });
}

void MainWindow::OnFieldMenu(POINT point) {
  enum { kUndo = 1, kCut, kCopy, kPaste, kDelete, kSelectAll };
  const bool selected = field_.HasSelection();
  const bool pastes = IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE;
  field_.Focus();
  ShowMenu({{.id = kUndo, .text = L"Undo", .keys = L"Ctrl+Z", .children = {}},
            MenuLine(),
            {.id = kCut, .text = L"Cut", .keys = L"Ctrl+X", .enabled = selected, .children = {}},
            {.id = kCopy, .text = L"Copy", .keys = L"Ctrl+C", .enabled = selected, .children = {}},
            {.id = kPaste, .text = L"Paste", .keys = L"Ctrl+V", .enabled = pastes, .children = {}},
            {.id = kDelete, .text = L"Delete", .keys = L"Del", .enabled = selected, .children = {}},
            MenuLine(),
            {.id = kSelectAll, .text = L"Select all", .keys = L"Ctrl+A", .children = {}}},
           point, [this](std::optional<int> chosen) {
             if (!chosen || !field_.visible()) return;
             field_.Focus();
             switch (*chosen) {
               case kUndo:
                 field_.Edit(EM_UNDO);
                 break;
               case kCut:
                 field_.Edit(WM_CUT);
                 break;
               case kCopy:
                 field_.Edit(WM_COPY);
                 break;
               case kPaste:
                 field_.Edit(WM_PASTE);
                 break;
               case kDelete:
                 field_.Edit(WM_CLEAR);
                 break;
               case kSelectAll:
                 field_.Edit(EM_SETSEL, 0, -1);
                 break;
               default:
                 break;
             }
           });
}

void MainWindow::SetHover(SidebarHit hit) {
  if (sidebar_.SetHover(hit)) Animate();
}

void MainWindow::DragTo(POINT point) {
  if (!press_.dragging) {
    const int distance = sidebar_.Along(point) - press_.start;
    if (std::abs(distance) < Scale(kDragThreshold, dpi_)) return;
    press_.dragging = true;
  }
  sidebar_.SetDrag(press_.tab, sidebar_.Along(point) - press_.grab);
  model_.Move(press_.tab, sidebar_.DropIndex());
  Animate();
}

void MainWindow::EndDrag() {
  if (press_.tab == kNoTab) return;
  press_ = {};
  sidebar_.SetDrag(kNoTab, 0);
  if (GetCapture() == hwnd_) ReleaseCapture();
  Animate();
}

void MainWindow::OnTabClosing(TabId id) {
  find_texts_.erase(id);
  if (id == press_.tab) EndDrag();
}

// As a click elsewhere in the window does: the address being typed is left.
void MainWindow::OnHostPageFocused() {
  if (field_.visible() && field_.in_column()) HideField();
}

void MainWindow::OnHostLoading(TabId id, bool loading) {
  sidebar_.SetLoading(id, loading);
  Animate();
}

void MainWindow::OnHostIcon(const std::wstring& url, const std::string& png, bool keep) {
  if (!keep) return;
  icons_.Put(url, png);
  InvalidateSidebar();
}

void MainWindow::OnMouseMove(POINT point) {
  if (field_.selecting()) {
    field_.OnMouseDrag(point);
    return;
  }
  if (sizing_tools_) {
    host_.SetToolsWidth(static_cast<int>(PageRect().right - point.x));
    InvalidateRect(hwnd_, nullptr, FALSE);
    return;
  }
  if (tile_press_.on) {
    const int x = std::abs(static_cast<int>(point.x - tile_press_.start.x));
    const int y = std::abs(static_cast<int>(point.y - tile_press_.start.y));
    if (std::max(x, y) >= Scale(kDragThreshold, dpi_)) tile_press_.dragging = true;
    if (tile_press_.dragging) {
      sidebar_.Release();
      const bool folder = sidebar_.TileFolder(tile_press_.from) != nullptr;
      tile_press_.into = folder ? Sidebar::kNoBookmark : sidebar_.FolderTileAt(point);
      tile_press_.to = tile_press_.into != Sidebar::kNoBookmark
                           ? tile_press_.from
                           : sidebar_.NearestTile(point, folder);
      sidebar_.SetTileDrag(tile_press_.from, tile_press_.to, tile_press_.into);
      InvalidateSidebar();
    }
    return;
  }
  if (press_.tab != kNoTab) {
    DragTo(point);
    return;
  }
  const bool over = field_.visible() && suggestions_.Contains(point);
  if (field_.visible() && suggestions_.OnMouseMove(point, HasMotion())) {
    rows_moved_ = true;
    Animate();
    InvalidateSuggestions();
  }
  SetHover(over ? SidebarHit{} : sidebar_.HitTest(point));
  if (panel_visible()) panel_.OnMouseMove(point);
  if (host_.ActiveStatus() == PageStatus::kProblem && problem_.SetHover(point, HasMotion())) {
    problem_moved_ = true;
    Animate();
    const RECT page = PageRect();
    InvalidateRect(hwnd_, &page, FALSE);
  }
  if (!tracking_mouse_) {
    TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
    tracking_mouse_ = TrackMouseEvent(&track) != FALSE;
  }
}

void MainWindow::OnClick(POINT point, bool middle) {
  popover_.Hide();
  const RECT gap = ToRECT(host_.ToolsGap());
  if (!middle && PtInRect(&gap, point)) {
    sizing_tools_ = true;
    SetCapture(hwnd_);
    return;
  }
  if (field_.visible() && suggestions_.Contains(point)) {
    const auto chosen = suggestions_.At(point);
    on_suggestion_ = true;
    if (!middle && chosen && callbacks_.on_input) callbacks_.on_input(*chosen);
    return;
  }
  const SidebarHit hit = sidebar_.HitTest(point);
  if (!middle && field_.Contains(point)) {
    field_.OnMouseDown(point);
    SetCapture(hwnd_);
    return;
  }
  if (field_.visible() && field_.in_column() && hit.kind != Kind::kAddress) HideField();
  if (!middle && panel_visible() && panel_.Contains(point)) {
    SetFocus(hwnd_);
    panel_.OnClick(point);
    return;
  }
  if (!middle && host_.ActiveStatus() == PageStatus::kProblem) {
    if (const auto button = problem_.HitTest(point); button != ProblemView::Button::kNone) {
      ClickProblem(button);
      return;
    }
  }
  if (middle) {
    if (const Tab* tab = model_.Find(hit.tab); tab && !tab->pinned) host_.Close(tab->id);
    if (hit.kind == Kind::kTile) {
      if (const size_t index = sidebar_.TileBookmark(hit.tile); index != Sidebar::kNoBookmark) {
        callbacks_.on_bookmark(std::wstring(callbacks_.bookmarks().items()[index].url), true);
      } else if (const std::wstring* folder = sidebar_.TileFolder(hit.tile)) {
        callbacks_.on_folder_open_all(*folder);
      }
    }
    return;
  }
  switch (hit.kind) {
    case Kind::kTab:
      model_.Select(hit.tab);
      host_.ReloadStopped();
      press_ = {.tab = hit.tab,
                .start = sidebar_.Along(point),
                .grab = sidebar_.Along(point) - sidebar_.RowStart(hit.tab)};
      SetCapture(hwnd_);
      break;
    case Kind::kTile:
      tile_press_ = {.on = true, .from = hit.tile, .to = hit.tile, .start = point};
      sidebar_.Press(hit, HasMotion());
      SetCapture(hwnd_);
      Animate();
      break;
    case Kind::kTabSound:
      if (const Tab* tab = model_.Find(hit.tab)) host_.SetMuted(tab->id, !tab->muted);
      break;
    case Kind::kTabClose:
      host_.Close(hit.tab);
      break;
    case Kind::kBack:
      callbacks_.on_command(Command::kBack);
      break;
    case Kind::kForward:
      callbacks_.on_command(Command::kForward);
      break;
    case Kind::kReload:
      callbacks_.on_command(Command::kReload);
      break;
    case Kind::kNewTab:
      callbacks_.on_command(Command::kNewTab);
      break;
    case Kind::kHistory:
      callbacks_.on_command(Command::kShowHistory);
      break;
    case Kind::kDownloads:
      callbacks_.on_command(Command::kShowDownloads);
      break;
    case Kind::kExtensions:
      callbacks_.on_command(Command::kShowExtensions);
      break;
    case Kind::kSettings:
      callbacks_.on_command(Command::kSettings);
      break;
    case Kind::kBookmarks:
      callbacks_.on_command(Command::kShowBookmarks);
      break;
    case Kind::kSpace:
      callbacks_.on_space(hit.tile);
      break;
    case Kind::kProfile: {
      const RECT button = sidebar_.ProfileRect();
      callbacks_.on_profile_menu({button.left, sidebar_.is_bar() ? button.bottom : button.top});
      break;
    }
    case Kind::kSite:
      if (callbacks_.on_site_card) callbacks_.on_site_card();
      break;
    case Kind::kMore:
      ShowMoreMenu();
      break;
    case Kind::kStar:
      callbacks_.on_command(Command::kToggleBookmark);
      sidebar_.Press(hit, HasMotion());
      SetCapture(hwnd_);  // to know when it is let go
      Animate();
      break;
    case Kind::kAddress:
      ShowField();
      break;
    default:
      break;
  }
}

void MainWindow::OnFocus() {
  if (dialog_.visible() && dialog_.urgent() && !field_.visible()) {
    dialog_.Focus();
  } else if (field_.visible()) {
    field_.Focus();
  } else {
    host_.FocusPage();
  }
}

bool MainWindow::OnCopyData(const COPYDATASTRUCT& data) {
  if (ended_) return false;
  const size_t length = data.cbData / sizeof(wchar_t);
  if (!data.lpData || length > kMaxRemoteUrl) return false;
  std::wstring url(static_cast<const wchar_t*>(data.lpData), length);
  if (!url.empty() && !IsWebUrl(url)) return false;
  if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
  if (!IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_SHOWNORMAL);
  SetForegroundWindow(hwnd_);
  if (!url.empty() && callbacks_.on_remote_url) callbacks_.on_remote_url(std::move(url));
  return true;
}

void MainWindow::OnThemeChanged() {
  popover_.Hide();
  menu_.Hide();
  link_.Hide();
  HideFind();
  theme_ = Theme::From(look_.theme, look_.glass);
  const BOOL dark = theme_.dark;
  DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
  if (theme_.wallpaper) {
    wallpaper_.Load();
  } else {
    wallpaper_.Clear();
  }
  // Acrylic, drawn by Windows. It turns solid by itself when transparency effects are off.
  const int backdrop = kAcrylicBackdrop;
  DwmSetWindowAttribute(hwnd_, kSystemBackdropType, &backdrop, sizeof(backdrop));
  field_.SetTheme(theme_);
  if (SuggestsOverPage()) InvalidateSuggestions();
  host_.SetBackground(ToRgb(theme_.solid));
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::OnSize(WPARAM kind) {
  menu_.Hide();
  popover_.Hide();
  link_.Hide();
  host_.SetWindowVisible(kind != SIZE_MINIMIZED);
  if (kind != SIZE_MINIMIZED) Layout();
  PlacePageButton();
  ShowQuestion();
}

void MainWindow::PaintPageArea(Painter& painter, const RECT& page) {
  if (panel_visible()) {
    const auto radius = static_cast<float>(IsCard() ? Scale(metrics::kRadius, dpi_) : 0);
    painter.FillRound(page, radius, Color(theme_.solid));
    panel_.Paint(painter, theme_);
    return;
  }
  if (host_.ActiveStatus() == PageStatus::kProblem) {
    const auto radius = static_cast<float>(IsCard() ? Scale(metrics::kRadius, dpi_) : 0);
    painter.FillRound(page, radius, Color(theme_.solid));
    problem_.Paint(painter, theme_);
    return;
  }
  const wchar_t* message = nullptr;
  if (host_.ActiveStatus() == PageStatus::kStopped) {
    message = L"This page stopped working. Press F5 to load it again.";
  } else if (host_.ActiveStatus() == PageStatus::kEngineMissing) {
    message = L"The WebView2 engine could not start. Press F5 to try again.";
  }
  if (message) {
    painter.Text(message, page, TextStyle::kMessage, theme_.text_muted, TextAlign::kCenter);
  }
}

void MainWindow::Paint() {
  PAINTSTRUCT ps;
  const HDC dc = BeginPaint(hwnd_, &ps);
  const RECT page = PageRect();
  const bool live = host_.ActiveStatus() == PageStatus::kLive;
  RECT area = ps.rcPaint;
  // Under a live page only the column is drawn, and what is around the page.
  if (live && !IsCard() && !host_.tools_visible()) {
    const RECT column = fullscreen_ ? RECT{} : sidebar_.Bounds();
    IntersectRect(&area, &area, &column);
  }
  if (area.right > area.left && area.bottom > area.top) {
    const BackBuffer buffer(dc, area);
    if (buffer && painter_.Begin(buffer.dc(), area, dpi_)) {
      if (theme_.wallpaper && !fullscreen_) {
        painter_.Clear(Color(theme_.solid));
        wallpaper_.Paint(painter_, hwnd_);
        painter_.Fill(area, theme_.tint);
      } else {
        painter_.Clear(theme_.wallpaper ? Color(theme_.solid) : theme_.tint);
      }
      if (wash_.a > 0 && !fullscreen_) painter_.Fill(sidebar_.Bounds(), wash_);
      if (!live) PaintPageArea(painter_, page);
      if (!fullscreen_) sidebar_.Paint(painter_, theme_, IsZoomed(hwnd_) != FALSE);
      field_.Paint(painter_);
      if (field_.visible() && !SuggestsOverPage()) suggestions_.Paint(painter_, theme_);
      painter_.End();
      GdiFlush();
      buffer.Present();
    }
  }
  EndPaint(hwnd_, &ps);
}

LRESULT MainWindow::OnCalcSize(WPARAM wparam, LPARAM lparam) {
  if (!wparam || fullscreen_)
    return wparam ? 0 : DefWindowProcW(hwnd_, WM_NCCALCSIZE, wparam, lparam);
  // The standard frame, without its title bar.
  RECT& rect = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam)->rgrc[0];
  const LONG top = rect.top;
  const LRESULT result = DefWindowProcW(hwnd_, WM_NCCALCSIZE, wparam, lparam);
  rect.top = top;
  if (IsZoomed(hwnd_)) {
    const UINT dpi = GetDpiForWindow(hwnd_);
    rect.top += GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) +
                GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
  }
  return result;
}

LRESULT MainWindow::OnHitTest(LPARAM lparam) {
  const LRESULT hit = DefWindowProcW(hwnd_, WM_NCHITTEST, 0, lparam);
  if (hit != HTCLIENT || fullscreen_) return hit;
  POINT point = PointFrom(lparam);
  ScreenToClient(hwnd_, &point);
  if (!IsZoomed(hwnd_) && point.y < Scale(metrics::kResizeBorder, dpi_)) return HTTOP;
  switch (sidebar_.HitTest(point).kind) {
    case Kind::kCaption:
      return HTCAPTION;
    case Kind::kMinimize:
      return HTMINBUTTON;
    case Kind::kMaximize:
      return HTMAXBUTTON;  // Windows shows the snap layouts here
    case Kind::kClose:
      return HTCLOSE;
    default:
      return HTCLIENT;
  }
}

bool MainWindow::OnFrameMessage(UINT message, WPARAM wparam, LPARAM lparam, LRESULT* result) {
  *result = 0;
  switch (message) {
    case WM_NCCALCSIZE:
      *result = OnCalcSize(wparam, lparam);
      return true;
    case WM_NCHITTEST:
      *result = OnHitTest(lparam);
      return true;
    case WM_NCMOUSEMOVE:
      SetHover({KindFromHitCode(wparam), kNoTab});
      return false;
    case WM_NCMOUSELEAVE:
      SetHover({});
      return false;
    case WM_NCLBUTTONDOWN:
      // Handled on release; the default would draw a classic button.
      return KindFromHitCode(wparam) != Kind::kNone;
    case WM_NCLBUTTONUP:
      switch (KindFromHitCode(wparam)) {
        case Kind::kMinimize:
          ShowWindow(hwnd_, SW_MINIMIZE);
          return true;
        case Kind::kMaximize:
          ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
          return true;
        case Kind::kClose:
          PostMessageW(hwnd_, WM_CLOSE, 0, 0);
          return true;
        default:
          return false;
      }
    default:
      return false;
  }
}

LRESULT MainWindow::OnMessage(UINT message, WPARAM wparam, LPARAM lparam) {
  LRESULT result = 0;
  if (OnFrameMessage(message, wparam, lparam, &result)) return result;
  if (accessible_ && accessible_->OnMessage(message, wparam, lparam, &result)) return result;
  if (message == WM_TIMER && wparam == kCaretTimer) {
    if (!field_.Blink()) KillTimer(hwnd_, kCaretTimer);
    if (field_.in_column()) {
      InvalidateSidebar();
    } else {
      const RECT box = field_.box();
      InvalidateRect(hwnd_, &box, FALSE);
    }
    return 0;
  }
  if (message == WM_TIMER && wparam == kMotionTimer) {
    OnMotionTimer();
    return 0;
  }
  if (callbacks_.on_message && callbacks_.on_message(message, wparam, lparam, &result)) {
    return result;
  }
  switch (message) {
    case WM_PAINT:
      Paint();
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_SIZE:
      OnSize(wparam);
      return 0;
    case WM_MOVE:
      menu_.Hide();
      values_.Hide();
      link_.Hide();
      find_.MoveTo(FindCorner(), dpi_);
      dialog_.MoveTo(PageOnScreen(), dpi_);
      PlacePageButton();
      extension_.Hide();
      popover_.Hide();
      host_.NotifyMoved();
      if (theme_.wallpaper) InvalidateRect(hwnd_, nullptr, FALSE);  // another part of it
      if (SuggestsOverPage()) InvalidateSuggestions();
      return 0;
    case WM_SETFOCUS:
      OnFocus();
      return 0;
    case WM_SHOWWINDOW:
      if (!wparam) suggestion_window_.Hide();  // Windows leaves it there
      break;
    case WM_ACTIVATE:
      if (LOWORD(wparam) != WA_INACTIVE && SuggestsOverPage()) InvalidateSuggestions();
      if (LOWORD(wparam) != WA_INACTIVE && callbacks_.on_activated) callbacks_.on_activated();
      if (LOWORD(wparam) == WA_INACTIVE) {
        suggestion_window_.Hide();
        link_.Hide();
        values_.Hide();
        menu_.OnOwnerInactive(reinterpret_cast<HWND>(lparam));
      }
      break;
    case kCloseMenu:
      menu_.Hide();
      return 0;
    case kRemoveNotice:
      notices_.Remove(static_cast<uint32_t>(wparam));
      return 0;
    case WM_SYSKEYDOWN:
      if (HandleKey(static_cast<UINT>(wparam), (HIWORD(lparam) & KF_REPEAT) != 0)) return 0;
      break;
    case WM_COMMAND:
      if (dispatching_ && InSendMessage()) {
        PostMessageW(hwnd_, message, wparam, lparam);
        return 0;
      }
      if (lparam == 0 && callbacks_.on_command) callbacks_.on_command(static_cast<Command>(wparam));
      return 0;
    case WM_KEYDOWN:
      if (HandleKey(static_cast<UINT>(wparam), (HIWORD(lparam) & KF_REPEAT) != 0)) return 0;
      if (wparam == VK_RETURN && host_.ActiveStatus() == PageStatus::kProblem) {
        if ((lparam & (1 << 30)) == 0) ClickProblem(ProblemView::Button::kMain);
        return 0;
      }
      if (panel_visible()) {
        // Held down, Enter would also confirm what it asked.
        const bool again = (lparam & (1 << 30)) != 0;
        if (again && (wparam == VK_RETURN || wparam == VK_DELETE || wparam == VK_SPACE)) return 0;
        if (panel_.OnKey(static_cast<UINT>(wparam))) return 0;
      }
      break;
    case WM_CHAR:
      if (panel_visible() && (GetKeyState(VK_CONTROL) >= 0 || GetKeyState(VK_MENU) < 0) &&
          panel_.OnChar(static_cast<wchar_t>(wparam)))
        return 0;
      break;
    case WM_MOUSEMOVE:
      OnMouseMove(PointFrom(lparam));
      return 0;
    case WM_MOUSELEAVE:
      tracking_mouse_ = false;
      SetHover({});
      if (panel_visible()) panel_.OnMouseLeave();
      if (field_.visible() && suggestions_.OnMouseMove({-1, -1}, HasMotion())) {
        rows_moved_ = true;
        Animate();
        InvalidateSuggestions();
      }
      return 0;
    case WM_LBUTTONDOWN:
      on_suggestion_ = false;
      OnClick(PointFrom(lparam), false);
      return 0;
    case WM_LBUTTONDBLCLK:
      if (on_suggestion_) return 0;  // what is under it now was not meant
      if (field_.Contains(PointFrom(lparam))) {
        field_.OnDoubleClick(PointFrom(lparam));
      } else {
        OnClick(PointFrom(lparam), false);
      }
      return 0;
    case WM_RBUTTONUP:
      if (field_.Contains(PointFrom(lparam))) {
        OnFieldMenu(PointFrom(lparam));
      } else if (!fullscreen_ && !(field_.visible() && suggestions_.Contains(PointFrom(lparam)))) {
        const SidebarHit hit = sidebar_.HitTest(PointFrom(lparam));
        if (hit.kind == Kind::kTile) OnTileMenu(hit.tile, PointFrom(lparam));
        if (hit.kind == Kind::kSpace) callbacks_.on_space_menu(hit.tile, PointFrom(lparam));
        if (hit.kind == Kind::kProfile) callbacks_.on_profile_menu(PointFrom(lparam));
        if (hit.tab != kNoTab) OnTabMenu(hit.tab, PointFrom(lparam));
      }
      return 0;
    case WM_SETCURSOR: {
      POINT point;
      GetCursorPos(&point);
      ScreenToClient(hwnd_, &point);
      if (const RECT gap = ToRECT(host_.ToolsGap());
          LOWORD(lparam) == HTCLIENT && PtInRect(&gap, point)) {
        SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
        return TRUE;
      }
      if (LOWORD(lparam) == HTCLIENT && field_.Contains(point)) {
        SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
        return TRUE;
      }
      break;
    }
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
      if (field_.selecting()) {
        field_.OnMouseUp();
        if (message == WM_LBUTTONUP) ReleaseCapture();
      }
      if (std::exchange(sizing_tools_, false) && message == WM_LBUTTONUP) ReleaseCapture();
      if (sidebar_.Release()) Animate();
      EndTilePress(message == WM_LBUTTONUP);
      EndDrag();
      if (message == WM_LBUTTONUP && GetCapture() == hwnd_) ReleaseCapture();  // the star's
      return 0;
    case WM_MBUTTONDOWN:
      OnClick(PointFrom(lparam), true);
      return 0;
    case WM_MOUSEWHEEL: {
      POINT point = PointFrom(lparam);
      ScreenToClient(hwnd_, &point);
      if (field_.visible() && suggestions_.Contains(point)) return 0;
      if (panel_visible() && panel_.Contains(point)) {
        panel_.OnWheel(GET_WHEEL_DELTA_WPARAM(wparam));
        return 0;
      }
      if (sidebar_.Scroll(GET_WHEEL_DELTA_WPARAM(wparam))) Animate();
      return 0;
    }
    case WM_GETMINMAXINFO: {
      auto& info = *reinterpret_cast<MINMAXINFO*>(lparam);
      // In a bar there is always room for the address.
      const int wide = std::max(Scale(kMinWidth, dpi_), sidebar_.LeastWidth());
      info.ptMinTrackSize = {wide, Scale(kMinHeight, dpi_)};
      return 0;
    }
    case WM_DPICHANGED: {
      dpi_ = UiDpi(HIWORD(wparam), look_.scale);
      const RECT& r = *reinterpret_cast<const RECT*>(lparam);
      SetWindowPos(hwnd_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      Layout();
      return 0;
    }
    case WM_SETTINGCHANGE:
      if (lparam && lstrcmpW(reinterpret_cast<LPCWSTR>(lparam), L"ImmersiveColorSet") == 0) {
        OnThemeChanged();
      } else if (wparam == SPI_SETDESKWALLPAPER && theme_.wallpaper) {
        wallpaper_.Load();
        InvalidateRect(hwnd_, nullptr, FALSE);
      }
      break;
    case WM_COPYDATA:
      return OnCopyData(*reinterpret_cast<const COPYDATASTRUCT*>(lparam));
    case WM_SYSCOMMAND:
      // Alt alone would enter a menu that does not exist. Alt+Space still opens the system one.
      if ((wparam & 0xFFF0) == SC_KEYMENU && lparam == 0) return 0;
      break;
    case WM_CLOSE:
    case WM_ENDSESSION:
      if (message == WM_ENDSESSION) {
        if (wparam && callbacks_.on_ending) callbacks_.on_ending();
        return 0;
      }
      if (callbacks_.on_closing) callbacks_.on_closing();
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd_, message, wparam, lparam);
}

LRESULT CALLBACK MainWindow::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_NCCREATE) {
    auto* self = static_cast<MainWindow*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return self ? self->OnMessage(message, wparam, lparam)
              : DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace sill
