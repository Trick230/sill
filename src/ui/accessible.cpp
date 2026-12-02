#include "ui/accessible.h"

#include <ole2.h>
#include <uiautomation.h>

#include <utility>

namespace sill {
namespace {

constexpr ULONGLONG kFreshMs = 100;  // parts read longer ago than this are read again
constexpr UINT kInvoke = WM_APP + 40;

HRESULT Gone() { return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE); }

long ControlTypeOf(AccessibleRole role) {
  switch (role) {
    case AccessibleRole::kButton:
    case AccessibleRole::kSwitch:
      return UIA_ButtonControlTypeId;
    case AccessibleRole::kTabItem:
      return UIA_TabItemControlTypeId;
    case AccessibleRole::kListItem:
      return UIA_ListItemControlTypeId;
    case AccessibleRole::kMenuItem:
      return UIA_MenuItemControlTypeId;
    case AccessibleRole::kText:
    case AccessibleRole::kHeading:
      return UIA_TextControlTypeId;
  }
  return UIA_ButtonControlTypeId;
}

bool CanInvoke(AccessibleRole role) {
  return role != AccessibleRole::kText && role != AccessibleRole::kHeading;
}

void SetText(VARIANT* out, const std::wstring& text) {
  if (text.empty()) return;
  out->vt = VT_BSTR;
  out->bstrVal = SysAllocStringLen(text.data(), static_cast<UINT>(text.size()));
}

void SetNumber(VARIANT* out, long value) {
  out->vt = VT_I4;
  out->lVal = value;
}

void SetBool(VARIANT* out, bool value) {
  out->vt = VT_BOOL;
  out->boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
}

class Item;
class Root;

}  // namespace

struct Accessible::State {
  HWND hwnd = nullptr;
  int role = 0;
  Source source;
  bool alive = true;
  bool stale = true;
  ULONGLONG read_at = 0;
  std::vector<AccessibleItem> items;
  std::vector<AccessibleItem> invokes;        // posted, not yet done
  IRawElementProviderSimple* root = nullptr;  // made at the first question, one reference

  const std::vector<AccessibleItem>& Items() {
    const ULONGLONG now = GetTickCount64();
    if (stale || now - read_at > kFreshMs) {
      items = source.items ? source.items() : std::vector<AccessibleItem>{};
      read_at = now;
      stale = false;
    }
    return items;
  }
  // Its place in Items(), or the size when it is gone.
  size_t IndexOf(int kind, int which) {
    const auto& all = Items();
    for (size_t i = 0; i < all.size(); ++i) {
      if (all[i].kind == kind && all[i].which == which) return i;
    }
    return all.size();
  }
  // The part that has the keys, as it is now.
  const AccessibleItem* Focused() {
    const auto focus = source.focus ? source.focus() : std::nullopt;
    if (!focus) return nullptr;
    const size_t index = IndexOf(focus->kind, focus->which);
    return index < items.size() ? &items[index] : nullptr;
  }
};

namespace {

using State = Accessible::State;

class Item final : public IRawElementProviderSimple,
                   public IRawElementProviderFragment,
                   public IInvokeProvider,
                   public IToggleProvider,
                   public ISelectionItemProvider {
 public:
  // `name` tells it apart from what comes later in the same place, in a menu shown again, say.
  Item(std::shared_ptr<State> state, const AccessibleItem& item)
      : state_(std::move(state)), kind_(item.kind), which_(item.which), name_(item.name) {}

  // IUnknown
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    *out = nullptr;
    if (iid == IID_IUnknown || iid == __uuidof(IRawElementProviderSimple)) {
      *out = static_cast<IRawElementProviderSimple*>(this);
    } else if (iid == __uuidof(IRawElementProviderFragment)) {
      *out = static_cast<IRawElementProviderFragment*>(this);
    } else if (iid == __uuidof(IInvokeProvider)) {
      *out = static_cast<IInvokeProvider*>(this);
    } else if (iid == __uuidof(IToggleProvider)) {
      *out = static_cast<IToggleProvider*>(this);
    } else if (iid == __uuidof(ISelectionItemProvider)) {
      *out = static_cast<ISelectionItemProvider*>(this);
    } else {
      return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(InterlockedIncrement(&references_));
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const LONG left = InterlockedDecrement(&references_);
    if (left == 0) delete this;
    return static_cast<ULONG>(left);
  }

  // IRawElementProviderSimple
  HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) override {
    *out = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider |
                                        ProviderOptions_UseComThreading);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID pattern, IUnknown** out) override {
    *out = nullptr;
    const AccessibleItem* item = Get();
    if (!item) return Gone();
    const bool wanted =
        (pattern == UIA_InvokePatternId && CanInvoke(item->role) &&
         item->role != AccessibleRole::kSwitch) ||
        (pattern == UIA_TogglePatternId && item->role == AccessibleRole::kSwitch) ||
        (pattern == UIA_SelectionItemPatternId && item->role == AccessibleRole::kTabItem);
    if (wanted) {
      *out = static_cast<IRawElementProviderSimple*>(this);
      AddRef();
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID property, VARIANT* out) override {
    out->vt = VT_EMPTY;
    const AccessibleItem* item = Get();
    if (!item) return Gone();
    switch (property) {
      case UIA_ControlTypePropertyId:
        SetNumber(out, ControlTypeOf(item->role));
        break;
      case UIA_NamePropertyId:
        SetText(out, item->name);
        break;
      case UIA_HelpTextPropertyId:
        SetText(out, item->help);
        break;
      case UIA_AutomationIdPropertyId:
        SetText(out, std::to_wstring(kind_) + L"." + std::to_wstring(which_));
        break;
      case UIA_IsKeyboardFocusablePropertyId:
        SetBool(out, CanInvoke(item->role));
        break;
      case UIA_HasKeyboardFocusPropertyId: {
        const auto focus = state_->source.focus ? state_->source.focus() : std::nullopt;
        SetBool(out, focus && focus->Is(*item));
        break;
      }
      case UIA_IsOffscreenPropertyId:
        SetBool(out, item->offscreen);
        break;
      case UIA_IsEnabledPropertyId:
        SetBool(out, item->enabled);
        break;
      case UIA_IsContentElementPropertyId:
      case UIA_IsControlElementPropertyId:
        SetBool(out, true);
        break;
      case UIA_HeadingLevelPropertyId:
        if (item->role == AccessibleRole::kHeading) SetNumber(out, HeadingLevel2);
        break;
      default:
        break;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) override {
    *out = nullptr;
    return S_OK;
  }

  // IRawElementProviderFragment
  HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection direction,
                                     IRawElementProviderFragment** out) override;
  HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) override {
    *out = SafeArrayCreateVector(VT_I4, 0, 3);
    if (!*out) return E_OUTOFMEMORY;
    const int parts[] = {UiaAppendRuntimeId, kind_, which_};
    for (LONG i = 0; i < 3; ++i) SafeArrayPutElement(*out, &i, const_cast<int*>(&parts[i]));
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* out) override {
    *out = {};
    const AccessibleItem* item = Get();
    if (!item) return Gone();
    if (item->offscreen) return S_OK;
    POINT corners[2] = {{item->rect.left, item->rect.top}, {item->rect.right, item->rect.bottom}};
    MapWindowPoints(state_->hwnd, nullptr, corners, 2);
    *out = {static_cast<double>(corners[0].x), static_cast<double>(corners[0].y),
            static_cast<double>(corners[1].x - corners[0].x),
            static_cast<double>(corners[1].y - corners[0].y)};
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) override {
    *out = nullptr;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetFocus() override {  // the keys go where Sill puts them
    return Get() ? static_cast<HRESULT>(UIA_E_NOTSUPPORTED) : Gone();
  }
  HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) override;

  // IInvokeProvider
  HRESULT STDMETHODCALLTYPE Invoke() override { return Act(); }

  // IToggleProvider
  HRESULT STDMETHODCALLTYPE Toggle() override { return Act(); }
  HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* out) override {
    const AccessibleItem* item = Get();
    if (!item) return Gone();
    *out = item->on ? ToggleState_On : ToggleState_Off;
    return S_OK;
  }

  // ISelectionItemProvider
  HRESULT STDMETHODCALLTYPE Select() override { return Act(); }
  HRESULT STDMETHODCALLTYPE AddToSelection() override { return Act(); }
  HRESULT STDMETHODCALLTYPE RemoveFromSelection() override { return Get() ? S_OK : Gone(); }
  HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* out) override {
    const AccessibleItem* item = Get();
    if (!item) return Gone();
    *out = item->selected ? TRUE : FALSE;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** out) override {
    *out = nullptr;
    return S_OK;
  }

 private:
  ~Item() = default;

  const AccessibleItem* Get() const {
    if (!state_->alive) return nullptr;
    const size_t index = state_->IndexOf(kind_, which_);
    if (index >= state_->items.size() || state_->items[index].name != name_) return nullptr;
    return &state_->items[index];
  }
  HRESULT Act() {
    state_->stale = true;  // what is there now, not what was a moment ago
    const AccessibleItem* item = Get();
    if (!item) return Gone();
    if (!CanInvoke(item->role)) return static_cast<HRESULT>(UIA_E_NOTSUPPORTED);
    if (!item->enabled) return static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED);
    state_->invokes.push_back(*item);
    PostMessageW(state_->hwnd, kInvoke, 0, 0);
    return S_OK;
  }

  std::shared_ptr<State> state_;
  int kind_;
  int which_;
  std::wstring name_;
  LONG references_ = 1;
};

class Root final : public IRawElementProviderSimple,
                   public IRawElementProviderFragment,
                   public IRawElementProviderFragmentRoot {
 public:
  explicit Root(std::shared_ptr<State> state) : state_(std::move(state)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    *out = nullptr;
    if (iid == IID_IUnknown || iid == __uuidof(IRawElementProviderSimple)) {
      *out = static_cast<IRawElementProviderSimple*>(this);
    } else if (iid == __uuidof(IRawElementProviderFragment)) {
      *out = static_cast<IRawElementProviderFragment*>(this);
    } else if (iid == __uuidof(IRawElementProviderFragmentRoot)) {
      *out = static_cast<IRawElementProviderFragmentRoot*>(this);
    } else {
      return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(InterlockedIncrement(&references_));
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const LONG left = InterlockedDecrement(&references_);
    if (left == 0) delete this;
    return static_cast<ULONG>(left);
  }

  // IRawElementProviderSimple
  HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) override {
    *out = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider |
                                        ProviderOptions_UseComThreading);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID, IUnknown** out) override {
    *out = nullptr;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID property, VARIANT* out) override {
    out->vt = VT_EMPTY;
    if (!state_->alive) return Gone();
    if (property == UIA_ControlTypePropertyId && state_->role != 0) SetNumber(out, state_->role);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) override {
    *out = nullptr;
    if (!state_->alive) return Gone();
    return UiaHostProviderFromHwnd(state_->hwnd, out);
  }

  // IRawElementProviderFragment
  HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection direction,
                                     IRawElementProviderFragment** out) override {
    *out = nullptr;
    if (!state_->alive) return Gone();
    const auto& items = state_->Items();
    if (items.empty()) return S_OK;
    if (direction == NavigateDirection_FirstChild) *out = Make(items.front());
    if (direction == NavigateDirection_LastChild) *out = Make(items.back());
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) override {
    *out = nullptr;  // that of the window
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* out) override {
    *out = {};  // that of the window
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) override {
    *out = nullptr;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetFocus() override { return S_OK; }
  HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) override {
    *out = this;
    AddRef();
    return S_OK;
  }

  // IRawElementProviderFragmentRoot
  HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y,
                                                     IRawElementProviderFragment** out) override {
    *out = nullptr;
    if (!state_->alive) return Gone();
    POINT point{static_cast<LONG>(x), static_cast<LONG>(y)};
    ScreenToClient(state_->hwnd, &point);
    // From the last: the buttons of a row come after the row they are in.
    const auto& items = state_->Items();
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
      if (!it->offscreen && PtInRect(&it->rect, point)) {
        *out = Make(*it);
        break;
      }
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** out) override {
    *out = nullptr;
    if (!state_->alive) return Gone();
    if (const AccessibleItem* focus = state_->Focused()) *out = Make(*focus);
    return S_OK;
  }

  IRawElementProviderFragment* Make(const AccessibleItem& item) const {
    return static_cast<IRawElementProviderFragment*>(new Item(state_, item));
  }

 private:
  ~Root() = default;

  std::shared_ptr<State> state_;
  LONG references_ = 1;
};

HRESULT Item::Navigate(NavigateDirection direction, IRawElementProviderFragment** out) {
  *out = nullptr;
  if (!state_->alive) return Gone();
  if (direction == NavigateDirection_Parent) {
    return state_->root->QueryInterface(__uuidof(IRawElementProviderFragment),
                                        reinterpret_cast<void**>(out));
  }
  const auto& items = state_->Items();
  const size_t index = state_->IndexOf(kind_, which_);
  if (index >= items.size()) return Gone();
  size_t next = items.size();
  if (direction == NavigateDirection_NextSibling) next = index + 1;
  if (direction == NavigateDirection_PreviousSibling && index > 0) next = index - 1;
  if (next < items.size()) {
    *out = static_cast<IRawElementProviderFragment*>(new Item(state_, items[next]));
  }
  return S_OK;
}

HRESULT Item::get_FragmentRoot(IRawElementProviderFragmentRoot** out) {
  *out = nullptr;
  if (!state_->alive) return Gone();
  return state_->root->QueryInterface(__uuidof(IRawElementProviderFragmentRoot),
                                      reinterpret_cast<void**>(out));
}

}  // namespace

Accessible::Accessible(HWND hwnd, int role, Source source) : state_(std::make_shared<State>()) {
  state_->hwnd = hwnd;
  state_->role = role;
  state_->source = std::move(source);
}

Accessible::~Accessible() {
  state_->alive = false;
  if (!state_->root) return;
  UiaReturnRawElementProvider(state_->hwnd, 0, 0, nullptr);  // let go of what it handed out
  UiaDisconnectProvider(state_->root);
  state_->root->Release();
  state_->root = nullptr;
}

void Accessible::MakeRoot() {
  if (state_->root) return;
  state_->root = static_cast<IRawElementProviderSimple*>(new Root(state_));
}

bool Accessible::OnMessage(UINT message, WPARAM wparam, LPARAM lparam, LRESULT* result) {
  if (message == kInvoke) {
    const std::shared_ptr<State> state = state_;  // an invoke may close the window
    std::vector<AccessibleItem> invokes = std::move(state->invokes);
    state->invokes.clear();
    for (const AccessibleItem& asked : invokes) {
      // Only when the part is still the one asked for: the window may show something else now.
      state->stale = true;
      if (!state->alive || !state->source.invoke) break;
      const size_t index = state->IndexOf(asked.kind, asked.which);
      if (index >= state->items.size() || state->items[index].name != asked.name) continue;
      state->source.invoke(AccessibleItem(state->items[index]));
    }
    *result = 0;
    return true;
  }
  if (message != WM_GETOBJECT || static_cast<long>(lparam) != UiaRootObjectId) return false;
  MakeRoot();
  *result = UiaReturnRawElementProvider(state_->hwnd, wparam, lparam, state_->root);
  return true;
}

void Accessible::Changed() { state_->stale = true; }

void Accessible::FocusChanged() {
  state_->stale = true;
  if (!UiaClientsAreListening() || !state_->source.focus) return;
  MakeRoot();
  const AccessibleItem* focus = state_->Focused();
  if (!focus) return;
  auto* item = new Item(state_, *focus);
  UiaRaiseAutomationEvent(item, UIA_AutomationFocusChangedEventId);
  item->Release();
}

void Accessible::Announce(const std::wstring& text, bool added) {
  if (text.empty() || !UiaClientsAreListening()) return;
  MakeRoot();
  BSTR said = SysAllocString(text.c_str());
  BSTR kind = SysAllocString(L"sill");
  UiaRaiseNotificationEvent(state_->root,
                            added ? NotificationKind_ItemAdded : NotificationKind_Other,
                            NotificationProcessing_MostRecent, said, kind);
  SysFreeString(kind);
  SysFreeString(said);
}

void Accessible::Opened() {
  state_->stale = true;
  if (UiaClientsAreListening()) {
    MakeRoot();
    UiaRaiseAutomationEvent(state_->root, UIA_MenuOpenedEventId);
  }
}

}  // namespace sill
