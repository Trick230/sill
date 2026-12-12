#include "ui/dialog.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "ui/back_buffer.h"
#include "ui/fonts.h"
#include "ui/frame_clock.h"

namespace sill {
namespace {

constexpr wchar_t kClass[] = L"SillDialog";
constexpr DWORD kCornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
constexpr DWORD kBorderColor = 34;       // DWMWA_BORDER_COLOR
constexpr int kRoundCorners = 2;         // DWMWCP_ROUND
constexpr uint64_t kFreshMs = 500;
constexpr WPARAM kMaxInput = 4'000;

// Device-independent pixels.
constexpr int kWidth = 420;
constexpr int kPad = 20;
constexpr int kTop = 12;
constexpr int kTitle = 24;
constexpr int kGap = 12;
constexpr int kMaxTextHeight = 260;
constexpr int kField = 38;
constexpr int kFieldGap = 8;
constexpr int kFieldLead = 11;
constexpr int kEdit = 20;
constexpr int kChoice = 34;
constexpr int kCheck = 28;
constexpr int kBox = 18;
constexpr int kButton = 34;
constexpr int kButtonLead = 18;
constexpr int kButtonMin = 88;
constexpr int kClose = 28;
constexpr int kTravel = 12;

constexpr UINT_PTR kMotionTimer = 1;
constexpr UINT_PTR kHoverTimer = 2;
constexpr float kMotionSeconds = 0.16f;

constexpr wchar_t kGlyphCheck[] = L"\uE73E";
constexpr wchar_t kGlyphClose[] = L"\uE711";
constexpr wchar_t kGlyphDown[] = L"\uE70D";
constexpr uint64_t kJustMs = 250;

WNDPROC edit_proc = nullptr;  // that of Windows

LONGLONG Ticks() {
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  return now.QuadPart;
}

std::wstring TextOf(HWND edit) {
  std::wstring text(static_cast<size_t>(GetWindowTextLengthW(edit)) + 1, L'\0');
  text.resize(
      static_cast<size_t>(GetWindowTextW(edit, text.data(), static_cast<int>(text.size()))));
  return text;
}

}  // namespace

Dialog::~Dialog() {
  accessible_.reset();
  list_.reset();
  if (hwnd_) DestroyWindow(hwnd_);
  if (font_) DeleteObject(font_);
  if (brush_) DeleteObject(brush_);
}

bool Dialog::Create(HWND owner, HINSTANCE instance) {
  owner_ = owner;
  instance_ = instance;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED, kClass, L"", WS_POPUP | WS_CLIPCHILDREN, 0,
                       0, 0, 0, owner, nullptr, instance, this)) {
    return false;
  }
  DwmSetWindowAttribute(hwnd_, kCornerPreference, &kRoundCorners, sizeof(kRoundCorners));
  accessible_ = std::make_unique<Accessible>(
      hwnd_, 0,
      Accessible::Source{.items = [this] { return AccessibleItems(); },
                         .invoke =
                             [this](const AccessibleItem& item) {
                               if (visible_)
                                 Click({static_cast<Part>(item.kind),
                                        static_cast<size_t>(item.which)});
                             },
                         .focus = [this]() -> std::optional<AccessibleItem> {
                           if (!visible_ || GetFocus() != hwnd_ || focus_.part == Part::kField ||
                               focus_.part == Part::kNone) {
                             return std::nullopt;
                           }
                           AccessibleItem item;
                           item.kind = static_cast<int>(focus_.part);
                           item.which = static_cast<int>(focus_.index);
                           return item;
                         }});
  return true;
}

std::vector<AccessibleItem> Dialog::AccessibleItems() const {
  using Role = AccessibleRole;
  std::vector<AccessibleItem> out;
  if (!visible_) return out;
  // Their kinds are those of Part, and the title and the text are of kNone.
  const int width = S(kWidth);
  out.push_back({.kind = 0,
                 .which = 0,
                 .role = Role::kHeading,
                 .name = question_.title,
                 .rect = {S(kPad), S(kPad), width - S(kPad), S(kPad + kTitle)}});
  if (!question_.text.empty()) {
    out.push_back({.kind = 0,
                   .which = 1,
                   .role = Role::kText,
                   .name = question_.text,
                   .rect = {S(kPad), S(kPad + kTitle), width - S(kPad), FieldsTop()}});
  }
  for (size_t i = 0; i < question_.fields.size(); ++i) {
    if (question_.fields[i].options.empty()) continue;
    out.push_back({.kind = static_cast<int>(Part::kList),
                   .which = static_cast<int>(i),
                   .role = Role::kButton,
                   .name = L"Choose: " + question_.fields[i].label,
                   .rect = ListRect(i)});
  }
  for (size_t i = 0; i < question_.choices.size(); ++i) {
    out.push_back({.kind = static_cast<int>(Part::kChoice),
                   .which = static_cast<int>(i),
                   .role = Role::kTabItem,
                   .name = question_.choices[i],
                   .rect = ChoiceRect(i),
                   .selected = i == choice_});
  }
  if (!question_.check.empty()) {
    out.push_back({.kind = static_cast<int>(Part::kCheck),
                   .which = 0,
                   .role = Role::kSwitch,
                   .name = question_.check,
                   .rect = CheckRect(),
                   .on = checked_});
  }
  for (size_t i = 0; i < question_.buttons.size(); ++i) {
    out.push_back({.kind = static_cast<int>(Part::kButton),
                   .which = static_cast<int>(i),
                   .role = Role::kButton,
                   .name = question_.buttons[i],
                   .rect = ButtonRect(i)});
  }
  if (!question_.urgent) {
    out.push_back({.kind = static_cast<int>(Part::kClose),
                   .which = 0,
                   .role = Role::kButton,
                   .name = L"Close",
                   .rect = CloseRect()});
  }
  return out;
}

void Dialog::Show(Question question, const RECT& page, UINT dpi, const Theme& theme, bool motion,
                  bool focus, QuestionDone done) {
  if (!hwnd_) {
    if (done) done(std::nullopt);
    return;
  }
  Hide();
  question_ = std::move(question);
  done_ = std::move(done);
  theme_ = theme;
  hover_ = pressed_ = focus_ = {};
  motion_ = motion;
  fades_.Clear();
  show_focus_ = false;
  choice_ = 0;
  checked_ = false;
  scroll_ = 0;
  shown_ = motion ? 0 : 1;
  visible_ = true;
  shown_at_ = GetTickCount64();
  DwmSetWindowAttribute(hwnd_, kBorderColor, &theme_.field_border, sizeof(theme_.field_border));
  if (brush_) DeleteObject(brush_);
  brush_ = CreateSolidBrush(theme_.solid);
  dpi_ = 0;  // makes what depends on it
  MoveTo(page, dpi);
  SetWindowTextW(hwnd_, question_.title.c_str());
  if (shown_ < 1) {
    last_frame_ = Ticks();
    FrameClock::Start(hwnd_, kMotionTimer);
  }
  ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
  if (accessible_) accessible_->Changed();
  focus_ = fields_.empty() ? Spot{Part::kButton, 0} : Spot{Part::kField, 0};
  if (focus) Focus();
}

void Dialog::Focus() {
  if (!visible_) return;
  SetActiveWindow(hwnd_);
  SetFocusSpot(focus_);
}

bool Dialog::HasFocus() const {
  const HWND focus = GetFocus();
  return hwnd_ && (focus == hwnd_ || IsChild(hwnd_, focus));
}

void Dialog::MoveTo(const RECT& page, UINT dpi) {
  if (!visible_) return;
  if (list_) list_->Hide();
  page_ = page;
  if (dpi_ != dpi) {
    dpi_ = dpi;
    const int room = S(kWidth - 2 * kPad);
    text_ = painter_.Block(question_.text, TextStyle::kBody, dpi_, static_cast<float>(room));
    MakeFields();
  }
  Arrange();
  PlaceFields();
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void Dialog::Arrange() {
  const float left = 1 - shown_;
  const float eased = 1 - left * left * left;
  const int above = static_cast<int>(std::lround(static_cast<float>(S(kTravel)) * (1 - eased)));
  const int width = S(kWidth);
  const int middle = static_cast<int>(page_.left + page_.right) / 2;
  SetWindowPos(hwnd_, nullptr, middle - width / 2, static_cast<int>(page_.top) + S(kTop) - above,
               width, Height(), SWP_NOACTIVATE | SWP_NOZORDER);
  SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(std::lround(eased * 255)), LWA_ALPHA);
}

void Dialog::OnFrame() {
  LARGE_INTEGER frequency;
  QueryPerformanceFrequency(&frequency);
  const LONGLONG now = Ticks();
  shown_ += static_cast<float>(now - last_frame_) / static_cast<float>(frequency.QuadPart) /
            kMotionSeconds;
  last_frame_ = now;
  if (shown_ >= 1) {
    shown_ = 1;
    FrameClock::Stop(hwnd_, kMotionTimer);
  }
  Arrange();
}

uint64_t Dialog::KeyOf(Spot spot) const {
  if (spot.part == Part::kNone) return 0;
  return (static_cast<uint64_t>(spot.part) << 32) + spot.index + 1;
}

void Dialog::SetHover(Spot spot) {
  if (spot == hover_) return;
  hover_ = spot;
  fades_.Aim(KeyOf(spot), motion_);
  if (motion_) {
    hover_tick_ = 0;
    SecondsSince(hover_tick_);
    FrameClock::Start(hwnd_, kHoverTimer);
  }
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void Dialog::OnHoverFrame() {
  if (!fades_.Step(SecondsSince(hover_tick_))) FrameClock::Stop(hwnd_, kHoverTimer);
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void Dialog::MakeFields() {
  if (font_) DeleteObject(font_);
  font_ = nullptr;
  if (question_.fields.empty()) return;
  font_ = CreateFontW(-S(14), 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH,
                      GdiFontFamily(instance_));
  if (fields_.empty()) {
    for (const QuestionField& field : question_.fields) {
      const DWORD style =
          WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | (field.secret ? ES_PASSWORD : 0u);
      // Right before the field and of no size: screen readers take its name from there.
      if (const HWND label =
              CreateWindowExW(0, L"STATIC", field.label.c_str(), WS_CHILD | WS_VISIBLE, 0, 0, 0, 0,
                              hwnd_, nullptr, instance_, nullptr)) {
        labels_.push_back(label);
      }
      const HWND edit = CreateWindowExW(0, L"EDIT", field.text.c_str(), style, 0, 0, 0, 0, hwnd_,
                                        nullptr, instance_, nullptr);
      if (!edit) continue;
      edit_proc = reinterpret_cast<WNDPROC>(
          SetWindowLongPtrW(edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(EditProc)));
      SendMessageW(edit, EM_SETLIMITTEXT, kMaxInput, 0);
      fields_.push_back(edit);
    }
  }
  for (const HWND edit : fields_) {
    SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
  }
}

void Dialog::PlaceFields() {
  for (size_t i = 0; i < fields_.size(); ++i) {
    const RECT rect = FieldRect(i);
    const int height = S(kEdit);
    const int top = static_cast<int>(rect.top + rect.bottom - height) / 2;
    MoveWindow(fields_[i], static_cast<int>(rect.left) + S(kFieldLead), top,
               static_cast<int>((question_.fields[i].options.empty() ? rect.right - S(kFieldLead)
                                                                     : ListRect(i).left) -
                                rect.left) -
                   S(kFieldLead),
               height, TRUE);
  }
}

void Dialog::OpenList(size_t field) {
  if (field >= fields_.size() || question_.fields[field].options.empty()) return;
  if (!list_) {
    list_ = std::make_unique<Menu>(painter_);
    if (!list_->Create(hwnd_, instance_)) {
      list_.reset();
      return;
    }
  }
  SetFocusSpot({Part::kField, field});
  const std::wstring now = TextOf(fields_[field]);
  const std::vector<std::wstring>& options = question_.fields[field].options;
  std::vector<MenuItem> items{
      {.id = 1, .text = L"None", .keys = {}, .checked = now.empty(), .children = {}}};
  for (size_t i = 0; i < options.size(); ++i) {
    items.push_back({.id = static_cast<int>(i) + 2,
                     .text = options[i],
                     .keys = {},
                     .checked = options[i] == now,
                     .children = {}});
  }
  RECT control = FieldRect(field);
  MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&control), 2);
  list_->ShowList(std::move(items), control, dpi_, theme_, motion_,
                  [this, field](std::optional<int> chosen) {
                    list_gone_at_ = GetTickCount64();
                    if (!chosen || field >= fields_.size()) return;
                    const std::vector<std::wstring>& all = question_.fields[field].options;
                    const std::wstring text =
                        *chosen == 1 ? std::wstring() : all[static_cast<size_t>(*chosen) - 2];
                    SetWindowTextW(fields_[field], text.c_str());
                    SendMessageW(fields_[field], EM_SETSEL, 0, -1);
                  });
}

void Dialog::DropFields() {
  for (const HWND edit : std::exchange(fields_, {})) {
    // Over what was written, so that it does not stay in memory.
    const std::wstring blank(static_cast<size_t>(GetWindowTextLengthW(edit)), L'*');
    SetWindowTextW(edit, blank.c_str());
    DestroyWindow(edit);
  }
  for (const HWND label : std::exchange(labels_, {})) DestroyWindow(label);
}

void Dialog::Hide() {
  if (!visible_) return;
  if (list_) list_->Hide();
  visible_ = false;
  FrameClock::Stop(hwnd_, kMotionTimer);
  FrameClock::Stop(hwnd_, kHoverTimer);
  fades_.Clear();
  // Otherwise Windows may give the focus to another program.
  if (GetActiveWindow() == hwnd_) SetActiveWindow(owner_);
  ShowWindow(hwnd_, SW_HIDE);
  DropFields();
  tracking_ = false;
  done_ = nullptr;
  question_ = {};
  text_ = {};
}

void Dialog::Finish(std::optional<Answer> answer) {
  if (!visible_) return;
  const QuestionDone done = std::exchange(done_, nullptr);
  Hide();
  if (done) done(std::move(answer));
}

int Dialog::TextHeight() const {
  return question_.text.empty() ? 0 : static_cast<int>(std::ceil(text_.height));
}

int Dialog::TextRoom() const { return std::min(TextHeight(), S(kMaxTextHeight)); }

int Dialog::FieldsTop() const {
  return S(kPad + kTitle) + (TextHeight() > 0 ? S(6) + TextRoom() : 0) + S(kGap);
}

int Dialog::ChoicesTop() const {
  const int fields = static_cast<int>(question_.fields.size());
  return FieldsTop() + (fields > 0 ? fields * S(kField + kFieldGap) + S(kGap - kFieldGap) : 0);
}

int Dialog::CheckTop() const {
  const int choices = static_cast<int>(question_.choices.size());
  return ChoicesTop() + (choices > 0 ? choices * S(kChoice) + S(kGap) : 0);
}

int Dialog::ButtonsTop() const {
  return CheckTop() + (question_.check.empty() ? 0 : S(kCheck + kGap));
}

int Dialog::Height() const { return ButtonsTop() + S(kButton + kPad); }

RECT Dialog::FieldRect(size_t index) const {
  const int top = FieldsTop() + static_cast<int>(index) * S(kField + kFieldGap);
  return {S(kPad), top, S(kWidth - kPad), top + S(kField)};
}

RECT Dialog::ListRect(size_t index) const {
  const RECT field = FieldRect(index);
  const int edge = S(4);
  return {field.right - S(kField) + edge, field.top + edge, field.right - edge,
          field.bottom - edge};
}

RECT Dialog::ChoiceRect(size_t index) const {
  const int top = ChoicesTop() + static_cast<int>(index) * S(kChoice);
  return {S(kPad), top, S(kWidth - kPad), top + S(kChoice)};
}

RECT Dialog::CheckRect() const {
  const int top = CheckTop();
  return {S(kPad), top, S(kWidth - kPad), top + S(kCheck)};
}

int Dialog::ButtonWidth(size_t index) const {
  const float text = painter_.Line(question_.buttons[index], TextStyle::kBody, dpi_).width;
  return std::max(static_cast<int>(std::ceil(text)) + 2 * S(kButtonLead), S(kButtonMin));
}

RECT Dialog::ButtonRect(size_t index) const {
  // The main one at the right.
  int right = S(kWidth - kPad);
  for (size_t i = 0; i < index; ++i) right -= ButtonWidth(i) + S(kFieldGap);
  const int top = ButtonsTop();
  return {right - ButtonWidth(index), top, right, top + S(kButton)};
}

RECT Dialog::CloseRect() const {
  // Only where nothing waits for the answer.
  if (question_.urgent) return {};
  const int right = S(kWidth - 10);
  return {right - S(kClose), S(10), right, S(10 + kClose)};
}

Dialog::Spot Dialog::HitTest(POINT point) const {
  const auto in = [point](const RECT& rect) { return PtInRect(&rect, point) != FALSE; };
  if (in(CloseRect())) return {Part::kClose, 0};
  for (size_t i = 0; i < question_.buttons.size(); ++i) {
    if (in(ButtonRect(i))) return {Part::kButton, i};
  }
  for (size_t i = 0; i < question_.choices.size(); ++i) {
    if (in(ChoiceRect(i))) return {Part::kChoice, i};
  }
  if (!question_.check.empty() && in(CheckRect())) return {Part::kCheck, 0};
  for (size_t i = 0; i < fields_.size(); ++i) {
    if (!question_.fields[i].options.empty() && in(ListRect(i))) return {Part::kList, i};
    if (in(FieldRect(i))) return {Part::kField, i};
  }
  return {};
}

std::vector<Dialog::Spot> Dialog::Stops() const {
  std::vector<Spot> stops;
  for (size_t i = 0; i < fields_.size(); ++i) stops.push_back({Part::kField, i});
  if (!question_.choices.empty()) stops.push_back({Part::kChoice, choice_});
  if (!question_.check.empty()) stops.push_back({Part::kCheck, 0});
  for (size_t i = 0; i < question_.buttons.size(); ++i) stops.push_back({Part::kButton, i});
  return stops;
}

void Dialog::SetFocusSpot(Spot spot) {
  focus_ = spot;
  if (spot.part == Part::kField && spot.index < fields_.size()) {
    SetFocus(fields_[spot.index]);
    SendMessageW(fields_[spot.index], EM_SETSEL, 0, -1);
  } else {
    SetFocus(hwnd_);
    if (accessible_) accessible_->FocusChanged();
  }
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void Dialog::StepFocus(int step) {
  const std::vector<Spot> stops = Stops();
  if (stops.empty()) return;
  const int count = static_cast<int>(stops.size());
  const auto it = std::ranges::find(stops, focus_);
  const int at = it == stops.end() ? 0 : static_cast<int>(it - stops.begin());
  show_focus_ = true;
  SetFocusSpot(stops[static_cast<size_t>((at + step + count) % count)]);
}

void Dialog::Click(Spot spot) {
  switch (spot.part) {
    case Part::kClose:
      Finish(std::nullopt);
      return;
    case Part::kList:
      if (!std::exchange(list_closed_, false)) OpenList(spot.index);
      return;
    case Part::kChoice:
      choice_ = spot.index;
      focus_ = spot;
      break;
    case Part::kCheck:
      checked_ = !checked_;
      break;
    case Part::kButton: {
      Answer answer;
      answer.button = spot.index;
      for (const HWND edit : fields_) answer.fields.push_back(TextOf(edit));
      answer.choice = choice_;
      answer.checked = checked_;
      Finish(std::move(answer));
      return;
    }
    default:
      return;
  }
  InvalidateRect(hwnd_, nullptr, FALSE);
}

bool Dialog::IsFresh() const { return GetTickCount64() - shown_at_ < kFreshMs; }

bool Dialog::OnKey(UINT key, bool repeated) {
  if (list_ && list_->OnOwnerKey(key)) return true;
  if ((key == VK_RETURN || (key == VK_SPACE && focus_.part != Part::kField)) &&
      (repeated || IsFresh())) {
    return true;
  }
  switch (key) {
    case VK_ESCAPE:
      Finish(std::nullopt);
      return true;
    case VK_TAB:
      if (GetKeyState(VK_CONTROL) < 0) return false;
      StepFocus(GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
      return true;
    case VK_RETURN:
      Click(focus_.part == Part::kButton ? focus_ : Spot{Part::kButton, 0});
      return true;
    case VK_SPACE:
      if (focus_.part == Part::kField) return false;
      Click(focus_);
      return true;
    case VK_UP:
    case VK_DOWN:
      if (key == VK_DOWN && focus_.part == Part::kField &&
          !question_.fields[focus_.index].options.empty()) {
        OpenList(focus_.index);
        return true;
      }
      if (focus_.part != Part::kChoice) return false;
      if (key == VK_UP && choice_ > 0) --choice_;
      if (key == VK_DOWN && choice_ + 1 < question_.choices.size()) ++choice_;
      focus_.index = choice_;
      InvalidateRect(hwnd_, nullptr, FALSE);
      return true;
    case VK_LEFT:
    case VK_RIGHT:
      if (focus_.part != Part::kButton) return false;
      StepFocus(key == VK_LEFT ? 1 : -1);  // they go from the right
      return true;
    default:
      return false;
  }
}

LRESULT CALLBACK Dialog::EditProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  auto* self = reinterpret_cast<Dialog*>(GetWindowLongPtrW(GetParent(hwnd), GWLP_USERDATA));
  if (self && message == WM_KEYDOWN &&
      self->OnKey(static_cast<UINT>(wparam), (lparam & (1 << 30)) != 0)) {
    return 0;
  }
  // They would beep.
  if (message == WM_CHAR && (wparam == VK_TAB || wparam == VK_RETURN || wparam == VK_ESCAPE)) {
    return 0;
  }
  // The key of it was for the list.
  if (self && message == WM_CHAR && wparam == VK_SPACE && self->list_ && self->list_->visible()) {
    return 0;
  }
  if (self && message == WM_SETFOCUS) {
    const auto it = std::ranges::find(self->fields_, hwnd);
    if (it != self->fields_.end()) {
      self->focus_ = {Part::kField, static_cast<size_t>(it - self->fields_.begin())};
      InvalidateRect(self->hwnd_, nullptr, FALSE);
    }
  }
  const LRESULT result = CallWindowProcW(edit_proc, hwnd, message, wparam, lparam);
  if (self && message == WM_PAINT) self->PaintLabel(hwnd);
  if (message == WM_CHAR || message == WM_KEYDOWN || message == WM_SETTEXT) {
    if (GetWindowTextLengthW(hwnd) <= 1) InvalidateRect(hwnd, nullptr, TRUE);
  }
  return result;
}

void Dialog::PaintLabel(HWND edit) {
  const auto it = std::ranges::find(fields_, edit);
  if (it == fields_.end() || GetWindowTextLengthW(edit) > 0) return;
  const std::wstring& label = question_.fields[static_cast<size_t>(it - fields_.begin())].label;
  const HDC dc = GetDC(edit);
  const HGDIOBJ old = SelectObject(dc, font_);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, theme_.dark ? RGB(120, 120, 120) : RGB(140, 140, 140));
  TextOutW(dc, 1, 0, label.c_str(), static_cast<int>(label.size()));
  SelectObject(dc, old);
  ReleaseDC(edit, dc);
}

LRESULT Dialog::OnEditColor(HDC dc) {
  SetTextColor(dc, RGB(theme_.text.r, theme_.text.g, theme_.text.b));
  SetBkColor(dc, theme_.solid);
  return reinterpret_cast<LRESULT>(brush_);
}

void Dialog::PaintButton(size_t index) {
  const RECT rect = ButtonRect(index);
  const Spot spot{Part::kButton, index};
  const auto radius = static_cast<float>(S(metrics::kButtonRadius));
  const bool main = index == 0;
  const float shown = fades_.Of(KeyOf(spot));
  if (main) {
    painter_.FillRound(rect, radius, Faded(theme_.text, 1 - 0.15f * shown));
  } else {
    painter_.FillRound(rect, radius, theme_.hover);
    if (shown > 0) {
      // What selected has more than hover, so that together they are as strong as selected.
      Color more = theme_.selected;
      more.a = static_cast<BYTE>(std::max(theme_.selected.a - theme_.hover.a, 0));
      painter_.FillRound(rect, radius, Faded(more, shown));
    }
  }
  if (show_focus_ && focus_ == spot) {
    RECT ring = rect;
    InflateRect(&ring, S(3), S(3));
    painter_.StrokeRound(ring, radius + static_cast<float>(S(3)), theme_.text_muted,
                         static_cast<float>(std::max(S(1), 1)));
  }
  painter_.Text(question_.buttons[index], rect, TextStyle::kBody,
                main ? Color(theme_.solid) : theme_.text, TextAlign::kCenter);
}

void Dialog::Paint() {
  PAINTSTRUCT ps;
  const HDC dc = BeginPaint(hwnd_, &ps);
  RECT area{};
  GetClientRect(hwnd_, &area);
  if (visible_ && area.right > 0 && area.bottom > 0) {
    const BackBuffer buffer(dc, area);
    if (buffer && painter_.Begin(buffer.dc(), area, dpi_)) {
      const auto radius = static_cast<float>(S(metrics::kButtonRadius));
      painter_.Clear(Color(theme_.field));
      const int title_end =
          question_.urgent ? S(kWidth - kPad) : static_cast<int>(CloseRect().left);
      painter_.Text(question_.title, {S(kPad), S(kPad) - S(4), title_end, S(kPad + kTitle) - S(2)},
                    TextStyle::kStrong, theme_.text, TextAlign::kLeft);
      if (TextHeight() > 0) {
        const int top = S(kPad + kTitle + 6);
        painter_.PushClip({S(kPad), top, S(kWidth - kPad), top + TextRoom()});
        painter_.DrawLine(text_, static_cast<float>(S(kPad)),
                          static_cast<float>(top - scroll_) + text_.height / 2, theme_.text_muted);
        painter_.PopClip();
        if (TextHeight() > TextRoom()) {
          const int length = TextRoom() * TextRoom() / TextHeight();
          const int from = top + scroll_ * TextRoom() / TextHeight();
          const int x = S(kWidth - kPad + 8);
          painter_.FillRound({x, from, x + S(3), from + length}, static_cast<float>(S(2)),
                             theme_.text_faint);
        }
      }
      for (size_t i = 0; i < question_.fields.size(); ++i) {
        painter_.FillRound(FieldRect(i), radius, Color(theme_.solid));
        const bool focused = focus_ == Spot{Part::kField, i};
        painter_.StrokeRound(FieldRect(i), radius,
                             focused ? theme_.text_muted : Color(theme_.field_border));
        if (question_.fields[i].options.empty()) continue;
        const Spot list{Part::kList, i};
        if (const float shown = fades_.Of(KeyOf(list)); shown > 0) {
          painter_.FillRound(ListRect(i), radius, Faded(theme_.hover, shown));
        }
        painter_.Text(kGlyphDown, ListRect(i), TextStyle::kIcon,
                      hover_ == list ? theme_.text : theme_.text_muted, TextAlign::kCenter);
      }
      for (size_t i = 0; i < question_.choices.size(); ++i) {
        const RECT row = ChoiceRect(i);
        if (const float shown = fades_.Of(KeyOf({Part::kChoice, i})); choice_ == i) {
          painter_.FillRound(row, radius, theme_.selected);
        } else if (shown > 0) {
          painter_.FillRound(row, radius, Faded(theme_.hover, shown));
        }
        painter_.Text(question_.choices[i],
                      {row.left + S(10), row.top, row.right - S(10), row.bottom}, TextStyle::kBody,
                      theme_.text, TextAlign::kLeft);
      }
      if (!question_.check.empty()) {
        const RECT row = CheckRect();
        const int top = static_cast<int>(row.top + row.bottom) / 2 - S(kBox) / 2;
        const RECT box{row.left, top, row.left + S(kBox), top + S(kBox)};
        const auto corner = static_cast<float>(S(5));
        if (checked_) {
          painter_.FillRound(box, corner, theme_.text);
          painter_.Text(kGlyphCheck, box, TextStyle::kIcon, Color(theme_.solid),
                        TextAlign::kCenter);
        } else {
          painter_.StrokeRound(box, corner, theme_.text_muted);
        }
        painter_.Text(question_.check, {box.right + S(10), row.top, row.right, row.bottom},
                      TextStyle::kBody,
                      show_focus_ && focus_.part == Part::kCheck ? theme_.text : theme_.text_muted,
                      TextAlign::kLeft);
      }
      for (size_t i = 0; i < question_.buttons.size(); ++i) PaintButton(i);
      if (!question_.urgent) {
        const bool lit = hover_.part == Part::kClose;
        if (const float shown = fades_.Of(KeyOf({Part::kClose, 0})); shown > 0) {
          painter_.FillRound(CloseRect(), radius, Faded(theme_.hover, shown));
        }
        painter_.Text(kGlyphClose, CloseRect(), TextStyle::kIcon,
                      lit ? theme_.text : theme_.text_muted, TextAlign::kCenter);
      }
      painter_.End();
      GdiFlush();
      buffer.Present();
    }
  }
  EndPaint(hwnd_, &ps);
}

LRESULT Dialog::OnMessage(UINT message, WPARAM wparam, LPARAM lparam) {
  if (LRESULT result = 0; accessible_ && accessible_->OnMessage(message, wparam, lparam, &result)) {
    return result;
  }
  const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
  switch (message) {
    case WM_PAINT:
      Paint();
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_TIMER:
      if (wparam == kHoverTimer) {
        OnHoverFrame();
      } else {
        OnFrame();
      }
      return 0;
    case WM_CTLCOLOREDIT:
      return OnEditColor(reinterpret_cast<HDC>(wparam));
    case WM_ACTIVATE:
      if (LOWORD(wparam) == WA_INACTIVE && list_) {
        list_->OnOwnerInactive(reinterpret_cast<HWND>(lparam));
      }
      // Back from another program.
      if (LOWORD(wparam) == WA_ACTIVE && visible_ && focus_.part == Part::kField) {
        SetFocusSpot(focus_);
        return 0;
      }
      break;
    case WM_KEYDOWN:
      if (OnKey(static_cast<UINT>(wparam), (lparam & (1 << 30)) != 0)) return 0;
      break;
    case WM_MOUSEMOVE:
      if (!tracking_) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        tracking_ = TrackMouseEvent(&track) != FALSE;
      }
      SetHover(HitTest(point));
      return 0;
    case WM_MOUSELEAVE:
      tracking_ = false;
      SetHover({});
      return 0;
    case WM_MOUSEWHEEL: {
      const int most = TextHeight() - TextRoom();
      scroll_ = std::clamp(scroll_ - GET_WHEEL_DELTA_WPARAM(wparam) * S(40) / WHEEL_DELTA, 0,
                           std::max(most, 0));
      InvalidateRect(hwnd_, nullptr, FALSE);
      return 0;
    }
    case WM_LBUTTONDOWN:
      pressed_ = IsFresh() ? Spot{} : HitTest(point);
      list_closed_ = GetTickCount64() - list_gone_at_ < kJustMs;
      if (pressed_.part == Part::kField) {
        SetFocusSpot(pressed_);
      } else if (pressed_.part == Part::kNone || !HasFocus()) {
        SetFocus(hwnd_);
      }
      return 0;
    case WM_LBUTTONUP:
      if (const Spot spot = std::exchange(pressed_, {}); spot == HitTest(point)) Click(spot);
      return 0;
    case WM_CLOSE:  // Alt+F4 is about the program
      PostMessageW(owner_, WM_CLOSE, 0, 0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd_, message, wparam, lparam);
}

LRESULT CALLBACK Dialog::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_NCCREATE) {
    auto* self = static_cast<Dialog*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto* self = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self && message == WM_NCDESTROY) {  // with the window that owns it
    self->accessible_.reset();
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
    self->visible_ = false;
    self->fields_.clear();
    self->labels_.clear();
    self->hwnd_ = nullptr;
    return DefWindowProcW(hwnd, message, wparam, lparam);
  }
  return self ? self->OnMessage(message, wparam, lparam)
              : DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace sill
