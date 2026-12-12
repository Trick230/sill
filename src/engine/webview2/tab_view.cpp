#include "engine/webview2/tab_view.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string_view>
#include <utility>

#include "core/base64.h"
#include "core/json_text.h"
#include "core/url_input.h"
#include "engine/webview2/download_start.h"
#include "engine/webview2/engine_controller.h"
#include "engine/webview2/new_window_request.h"
#include "engine/webview2/page_notice.h"
#include "platform/win/geometry.h"

namespace sill {
namespace {

constexpr size_t kMaxIconBytes = 256 << 10;
constexpr size_t kMaxIconUri = 64 << 10;

// Returns "1 <scroll>" when nothing typed would be lost, otherwise "0 <scroll>".
constexpr wchar_t kProbeScript[] =
    LR"js((() => {
  const typed = [...document.querySelectorAll('input,textarea')].some((e) =>
      !['hidden', 'submit', 'button', 'reset', 'image'].includes(e.type) &&
      (e.type === 'checkbox' || e.type === 'radio' ? e.checked !== e.defaultChecked
                                                   : e.value !== e.defaultValue));
  const editing = [...document.querySelectorAll('[contenteditable]')].some((e) =>
      e.isContentEditable && e.textContent.trim() !== '');
  return (typed || editing ? '0 ' : '1 ') + Math.round(window.scrollY);
})())js";

// ExecuteScript returns JSON, so the string arrives with quotes around it.
ProbeResult ParseProbe(std::wstring_view json) {
  ProbeResult result;
  if (json.size() < 4 || json[0] != L'"') return result;
  result.safe = json[1] == L'1';
  result.scroll_y = std::wcstod(json.data() + 3, nullptr);
  return result;
}

// Draws the icon of the page at 64 pixels. Empty when there is none of that size, or the page may
// not read it.
constexpr wchar_t kIconScript[] =
    LR"js((async (chosen) => {
  const side = 64;
  const size = (link) => Math.max(0, ...(link.sizes?.value || '').toLowerCase().split(/\s+/)
      .map((s) => (s === 'any' ? side : parseInt(s) || 0)));
  const links = [...document.querySelectorAll('link[rel~="icon" i]')]
      .filter((link) => link.href && (!link.media || matchMedia(link.media).matches));
  const large = links.filter((link) => size(link) >= 32)
      .sort((a, b) => Math.abs(size(a) - side) - Math.abs(size(b) - side));
  const urls = [...new Set([chosen, ...large.map((l) => l.href), ...links.map((l) => l.href)])];
  for (const url of urls.slice(0, 4)) {
    try {
      const image = new Image();
      image.crossOrigin = 'anonymous';
      image.src = url;
      await Promise.race([image.decode(), new Promise((_, no) => setTimeout(no, 4000))]);
      const drawn = /\.svg([?#]|$)|^data:image\/svg/i.test(url);
      const w = image.naturalWidth || side, h = image.naturalHeight || side;
      if (!drawn && Math.max(w, h) < 24) continue;
      const canvas = document.createElement('canvas');
      canvas.width = canvas.height = side;
      const context = canvas.getContext('2d');
      context.imageSmoothingQuality = 'high';
      const scale = side / Math.max(w, h);
      context.drawImage(image, (side - w * scale) / 2, (side - h * scale) / 2, w * scale, h * scale);
      return canvas.toDataURL('image/png');
    } catch {}
  }
  return '';
}))js";

// The picture in what the script answered.
std::string PngIn(std::wstring_view json) {
  constexpr std::wstring_view kStart = L"\"data:image/png;base64,";
  const size_t start = json.find(kStart);
  if (start == std::wstring_view::npos) return {};
  json.remove_prefix(start + kStart.size());
  const size_t end = json.find(L'"');
  if (end == std::wstring_view::npos || end > kMaxIconBytes) return {};
  return DecodeBase64(json.substr(0, end)).value_or("");
}

constexpr int kInspectItem = -1;
constexpr int kSubmenuItem = -2;

// Keys that the engine may do something with. The others open windows of its own.
bool IsEngineKey(UINT key) {
  const bool control = GetKeyState(VK_CONTROL) < 0;
  const bool shift = GetKeyState(VK_SHIFT) < 0;
  switch (key) {
    case VK_F5:
    case VK_ESCAPE:
    case VK_BROWSER_BACK:
    case VK_BROWSER_FORWARD:
    case VK_BROWSER_REFRESH:
    case VK_BROWSER_STOP:
      return true;
    case VK_LEFT:
    case VK_RIGHT:
      return !control;  // with Alt, back and forward
    case 'R':
    case VK_OEM_PLUS:
    case VK_OEM_MINUS:
    case VK_ADD:
    case VK_SUBTRACT:
      return control;
    case 'P':
    case 'S':
      return control && !shift;  // after the page, that may have a use for them
    default:
      return false;
  }
}

LoadError ErrorOf(COREWEBVIEW2_WEB_ERROR_STATUS status) {
  switch (status) {
    case COREWEBVIEW2_WEB_ERROR_STATUS_DISCONNECTED:
      return LoadError::kNoConnection;
    case COREWEBVIEW2_WEB_ERROR_STATUS_HOST_NAME_NOT_RESOLVED:
      return LoadError::kNameNotFound;
    case COREWEBVIEW2_WEB_ERROR_STATUS_CANNOT_CONNECT:
    case COREWEBVIEW2_WEB_ERROR_STATUS_SERVER_UNREACHABLE:
      return LoadError::kUnreachable;
    case COREWEBVIEW2_WEB_ERROR_STATUS_TIMEOUT:
      return LoadError::kTimeout;
    case COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED:
    case COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_RESET:
      return LoadError::kReset;
    case COREWEBVIEW2_WEB_ERROR_STATUS_ERROR_HTTP_INVALID_SERVER_RESPONSE:
      return LoadError::kBadAnswer;
    case COREWEBVIEW2_WEB_ERROR_STATUS_REDIRECT_FAILED:
      return LoadError::kRedirects;
    case COREWEBVIEW2_WEB_ERROR_STATUS_VALID_AUTHENTICATION_CREDENTIALS_REQUIRED:
    case COREWEBVIEW2_WEB_ERROR_STATUS_VALID_PROXY_AUTHENTICATION_REQUIRED:
      return LoadError::kSignIn;
    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_COMMON_NAME_IS_INCORRECT:
      return LoadError::kCertificateName;
    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_EXPIRED:
      return LoadError::kCertificateDate;
    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_REVOKED:
      return LoadError::kCertificateRevoked;
    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID:
      return LoadError::kCertificateOther;
    default:
      return LoadError::kOther;
  }
}

// What the engine would show in a menu.
std::vector<MenuItem> ItemsOf(ICoreWebView2ContextMenuItemCollection* collection,
                              ICoreWebView2* view) {
  std::vector<MenuItem> out;
  UINT32 count = 0;
  collection->get_Count(&count);
  for (UINT32 i = 0; i < count; ++i) {
    ComPtr<ICoreWebView2ContextMenuItem> item;
    COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND kind{};
    if (FAILED(collection->GetValueAtIndex(i, item.Out())) || FAILED(item->get_Kind(&kind))) {
      continue;
    }
    MenuItem row;
    if (kind != COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND_SEPARATOR) {
      CoString name;
      CoString label;
      CoString keys;
      BOOL enabled = TRUE;
      BOOL checked = FALSE;
      INT32 id = 0;
      item->get_Name(name.Out());
      item->get_Label(label.Out());
      item->get_ShortcutKeyDescription(keys.Out());
      item->get_IsEnabled(&enabled);
      item->get_IsChecked(&checked);
      item->get_CommandId(&id);
      const std::wstring_view command = name.c_str();
      row.id = id > 0 ? id : kSubmenuItem;
      row.text = command == L"openLinkInNewWindow" ? std::wstring(L"Open link in new tab")
                                                   : PlainLabel(label.c_str());
      row.keys = keys.c_str();
      // The engine has the way forward always on.
      if (command == L"back") view->get_CanGoBack(&enabled);
      if (command == L"forward") view->get_CanGoForward(&enabled);
      row.enabled = enabled != FALSE;
      row.checked = checked != FALSE;
      ComPtr<ICoreWebView2ContextMenuItemCollection> children;
      if (kind == COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND_SUBMENU &&
          SUCCEEDED(item->get_Children(children.Out())) && children) {
        row.children = ItemsOf(children.get(), view);
      }
      if (row.id == kSubmenuItem && row.children.empty()) continue;
    }
    out.push_back(std::move(row));
  }
  return out;
}

std::string ReadStream(IStream* stream, size_t max_bytes) {
  std::string data;
  char buffer[4096];
  ULONG read = 0;
  while (SUCCEEDED(stream->Read(buffer, sizeof(buffer), &read)) && read > 0) {
    if (data.size() + read > max_bytes) return {};
    data.append(buffer, read);
  }
  return data;
}

COREWEBVIEW2_COLOR ToEngineColor(COLORREF color) {
  return {255, GetRValue(color), GetGValue(color), GetBValue(color)};
}

}  // namespace

TabView::TabView(TabId id, std::unique_ptr<EngineController> controller, TabViewDelegate* delegate,
                 COLORREF background)
    : id_(id), controller_(controller->Take()), delegate_(delegate) {
  controller_->put_IsVisible(FALSE);
  SetCanvasColor(background);
  if (FAILED(controller_->get_CoreWebView2(view_.Out()))) return;
  ConfigureSettings();
  Subscribe();
  SubscribePage();
  SubscribeDownloads();
  SubscribeFrames();
  SubscribeMenu();
  SubscribeIcon();
  SubscribeSound();
  SubscribeProblems();
  SubscribeSigns();
  Prompts::Callbacks prompts;
  prompts.ask = [this](Question question, QuestionDone done) {
    delegate_->OnViewAsk(id_, std::move(question), std::move(done));
  };
  prompts.permission_given = [this](PermissionKind kind, bool allowed) {
    if (allowed && (kind == PermissionKind::kMicrophone || kind == PermissionKind::kCamera)) {
      capture_granted_ = true;
    }
    delegate_->OnViewPermission(id_);
  };
  prompts.open_outside = [this](const std::wstring& uri) { delegate_->OnViewOutside(uri); };
  prompts_ = std::make_unique<Prompts>(view_, std::move(prompts));
  PagePickers::Callbacks pickers;
  pickers.on_open = [this](long long context, PickRequest request) {
    delegate_->OnViewPick(id_, context, std::move(request));
  };
  pickers.on_entered = [this](const std::wstring& origin, const std::wstring& user,
                              const std::wstring& password) {
    delegate_->OnViewEntered(id_, origin, user, password);
  };
  pickers.on_close = [this] { delegate_->OnViewPickClosed(id_); };
  pickers.on_key = [this](const std::wstring& key) { delegate_->OnViewHeldKey(id_, key); };
  pickers.on_here = [this](long long context, const std::wstring& origin) {
    delegate_->OnViewHere(id_, context, origin);
  };
  pickers_ = std::make_unique<PagePickers>(view_, std::move(pickers));
}

TabView::~TabView() {
  pickers_.reset();
  prompts_.reset();
  controller_->Close();
}

void TabView::MoveTo(TabViewDelegate* delegate, HWND parent) {
  delegate_ = delegate;
  controller_->put_ParentWindow(parent);
}

void TabView::SetCanvasColor(COLORREF color) {
  if (canvas_color_ == color) return;
  canvas_color_ = color;
  if (const auto controller2 = SILL_AS(controller_, ICoreWebView2Controller2)) {
    controller2->put_DefaultBackgroundColor(ToEngineColor(color));
  }
}

void TabView::ToggleFloatingVideo() {
  // As a click of the user would: the page lets only a gesture start it. In frames of the same site
  // too, where most players are.
  constexpr wchar_t kScript[] =
      LR"js((() => {
  const videos = [];
  let floating = null;
  const look = (doc) => {
    try {
      if (doc.pictureInPictureElement) floating = doc;
      videos.push(...doc.querySelectorAll('video'));
      for (const frame of doc.querySelectorAll('iframe')) if (frame.contentDocument) look(frame.contentDocument);
    } catch {}
  };
  look(document);
  if (floating) return void floating.exitPictureInPicture();
  const size = (v) => v.clientWidth * v.clientHeight + (v.paused ? 0 : 1e9);
  const video = videos.filter((v) => v.readyState > 0 && !v.disablePictureInPicture).sort((a, b) => size(b) - size(a))[0];
  if (video) video.requestPictureInPicture().catch(() => {});
})())js";
  view_->CallDevToolsProtocolMethod(
      L"Runtime.evaluate",
      (L"{\"expression\":" + ToJsonString(kScript) + L",\"userGesture\":true,\"silent\":true}")
          .c_str(),
      nullptr);
}

bool TabView::ShowEngineDownloads(bool show) {
  const auto view9 = SILL_AS(view_, ICoreWebView2_9);
  if (!view9) return false;
  engine_list_ = show;  // the engine tells of it inside the call
  const bool done =
      SUCCEEDED(show ? view9->OpenDefaultDownloadDialog() : view9->CloseDefaultDownloadDialog());
  if (!done) engine_list_ = false;
  return done;
}

void TabView::ToggleReadingView(bool dark) {
  // The text of the article only, over the page in a root of its own, which its styles do not
  // reach. The part with the most text in paragraphs is taken, and only text, headings, quotes,
  // lists and pictures are copied from it: nothing of it runs.
  constexpr wchar_t kScript[] =
      LR"js(((dark) => {
  const old = document.getElementById('sill-reading');
  if (old) { old.remove(); document.documentElement.style.overflow = ''; return; }
  const textOf = (e) => [...e.querySelectorAll('p')].reduce((n, p) => n + p.textContent.trim().length, 0);
  let best = document.querySelector('article') || document.querySelector('main') || document.body;
  let most = textOf(best);
  for (const e of document.querySelectorAll('article, main, section, div')) {
    const n = textOf(e);
    // The smallest part that still holds most of the text.
    if (n > most * 0.8 && e.querySelectorAll('*').length < best.querySelectorAll('*').length) { best = e; most = Math.max(most, n); }
  }
  const keep = new Set(['P', 'H1', 'H2', 'H3', 'H4', 'BLOCKQUOTE', 'PRE', 'UL', 'OL', 'LI', 'FIGURE', 'FIGCAPTION', 'IMG', 'A', 'EM', 'STRONG', 'B', 'I', 'CODE', 'BR']);
  const copy = (from, to) => {
    for (const n of from.childNodes) {
      if (n.nodeType === 3) { to.append(n.textContent); continue; }
      if (n.nodeType !== 1 || n.matches('nav, aside, footer, button, script, style, noscript')) continue;
      if (!keep.has(n.tagName)) { copy(n, to); continue; }
      const e = document.createElement(n.tagName);
      if (n.tagName === 'IMG') { if (!n.currentSrc && !n.src) continue; e.src = n.currentSrc || n.src; e.alt = n.alt || ''; }
      if (n.tagName === 'A' && /^https?:/.test(n.href)) e.href = n.href;
      copy(n, e);
      to.append(e);
    }
  };
  const host = document.createElement('div');
  host.id = 'sill-reading';
  host.style.cssText = 'all:initial;position:fixed;inset:0;z-index:2147483647';
  const root = host.attachShadow({ mode: 'closed' });
  const ink = dark ? '#e8e8e8' : '#1d1d1f', paper = dark ? '#1c1c1e' : '#fbfbf8';
  const style = document.createElement('style');
  style.textContent = `:host{display:block}.page{position:absolute;inset:0;overflow:auto;background:;color:}` +
    `.text{max-width:38em;margin:0 auto;padding:4em 1.5em 6em;font:19px/1.6 Georgia,serif}h1{font:600 2em/1.2 system-ui,sans-serif;margin:0 0 .8em}` +
    `h2,h3,h4{font-family:system-ui,sans-serif}img{max-width:100%;height:auto}a{color:inherit}pre{white-space:pre-wrap}` +
    `.close{position:fixed;top:16px;right:20px;font:14px system-ui;padding:6px 12px;border-radius:8px;border:0;background:;color:;cursor:pointer}`;
  const page = document.createElement('div');
  page.className = 'page';
  const text = document.createElement('div');
  text.className = 'text';
  const title = document.createElement('h1');
  title.textContent = (document.querySelector('h1') || {}).textContent?.trim() || document.title;
  text.append(title);
  copy(best, text);
  for (const h of text.querySelectorAll('h1')) if (h !== title && h.textContent.trim() === title.textContent) h.remove();
  const close = document.createElement('button');
  close.className = 'close';
  close.textContent = 'Close reading view';
  close.onclick = () => { host.remove(); document.documentElement.style.overflow = ''; };
  page.append(text, close);
  root.append(style, page);
  host.dataset.paragraphs = text.querySelectorAll('p').length;  // for the tests
  document.documentElement.append(host);
  document.documentElement.style.overflow = 'hidden';
}))js";
  Run(std::wstring(kScript) + (dark ? L"(true)" : L"(false)"));
}

void TabView::CountBlocked() {
  if (counting_) return;
  counting_ = true;
  ListenToRequests();
  if (subscribed_) return;  // once for the view, though counting may stop and start again
  ComPtr<ICoreWebView2DevToolsProtocolEventReceiver> receiver;
  EventRegistrationToken token;
  if (FAILED(view_->GetDevToolsProtocolEventReceiver(L"Network.loadingFailed", receiver.Out()))) {
    return;
  }
  subscribed_ = true;
  receiver->add_DevToolsProtocolEventReceived(
      SILL_CALLBACK(DevToolsProtocolEventReceivedEventHandler,
                    [this, alive = std::weak_ptr<int>(alive_)](
                        ICoreWebView2*, ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args) {
                      CoString json;
                      if (alive.expired() || !counting_ ||
                          FAILED(args->get_ParameterObjectAsJson(json.Out()))) {
                        return;
                      }
                      if (std::wstring_view(json.c_str()).find(L"ERR_BLOCKED_BY_CLIENT") !=
                          std::wstring_view::npos) {
                        ++blocked_;
                      }
                    })
          .get(),
      &token);
}

void TabView::StopCounting(bool turn_off) {
  if (!counting_) return;
  counting_ = false;
  blocked_ = 0;
  if (turn_off) view_->CallDevToolsProtocolMethod(L"Network.disable", L"{}", nullptr);
}

// Again for each page: the developer tools turn it off when they close. Nothing of the requests is
// kept for them.
void TabView::ListenToRequests() {
  view_->CallDevToolsProtocolMethod(
      L"Network.enable",
      L"{\"maxTotalBufferSize\":0,\"maxResourceBufferSize\":0,\"maxPostDataSize\":0}", nullptr);
}

void TabView::RefreshScript() {
  SetPageScript(delegate_->OnViewScript(navigating_ ? loading_uri_ : Source()));
}

void TabView::SetPageScript(std::wstring script) {
  if (script == page_script_) return;
  page_script_ = std::move(script);
  const uint32_t turn = ++page_script_turn_;
  if (!page_script_id_.empty()) {
    view_->RemoveScriptToExecuteOnDocumentCreated(page_script_id_.c_str());
    page_script_id_.clear();
  }
  if (page_script_.empty()) return;
  view_->AddScriptToExecuteOnDocumentCreated(
      page_script_.c_str(),
      SILL_CALLBACK(AddScriptToExecuteOnDocumentCreatedCompletedHandler,
                    [this, alive = std::weak_ptr<int>(alive_), turn](HRESULT status, LPCWSTR id) {
                      if (alive.expired()) return;
                      if (FAILED(status) || !id) {
                        if (turn == page_script_turn_) page_script_.clear();  // tried again
                        return;
                      }
                      if (turn == page_script_turn_) {
                        page_script_id_ = id;
                      } else {
                        view_->RemoveScriptToExecuteOnDocumentCreated(id);
                      }
                    })
          .get());
}

void TabView::ConfigureSettings() {
  ComPtr<ICoreWebView2Settings> settings;
  if (FAILED(view_->get_Settings(settings.Out()))) return;
  settings->put_AreHostObjectsAllowed(FALSE);
  settings->put_IsWebMessageEnabled(FALSE);
  settings->put_AreDevToolsEnabled(FALSE);  // Sill has them beside the page
  settings->put_IsStatusBarEnabled(FALSE);
  settings->put_IsBuiltInErrorPageEnabled(FALSE);  // Those that Sill has itself.
  if (const auto settings7 = SILL_AS(settings, ICoreWebView2Settings7)) {
    settings7->put_HiddenPdfToolbarItems(
        COREWEBVIEW2_PDF_TOOLBAR_ITEMS_SAVE | COREWEBVIEW2_PDF_TOOLBAR_ITEMS_SAVE_AS |
        COREWEBVIEW2_PDF_TOOLBAR_ITEMS_PRINT | COREWEBVIEW2_PDF_TOOLBAR_ITEMS_FULL_SCREEN |
        COREWEBVIEW2_PDF_TOOLBAR_ITEMS_MORE_SETTINGS);
  }
}

void TabView::SetEngineFill(bool on) {
  ComPtr<ICoreWebView2Settings> settings;
  if (FAILED(view_->get_Settings(settings.Out()))) return;
  if (const auto settings4 = SILL_AS(settings, ICoreWebView2Settings4)) {
    settings4->put_IsGeneralAutofillEnabled(on ? TRUE : FALSE);
  }
}

void TabView::Subscribe() {
  EventRegistrationToken token;
  controller_->add_GotFocus(
      SILL_CALLBACK(FocusChangedEventHandler,
                    [this](ICoreWebView2Controller*, IUnknown*) { delegate_->OnViewFocused(); })
          .get(),
      &token);
  controller_->add_AcceleratorKeyPressed(
      SILL_CALLBACK(
          AcceleratorKeyPressedEventHandler,
          [this](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) {
            COREWEBVIEW2_KEY_EVENT_KIND kind{};
            args->get_KeyEventKind(&kind);
            const bool system = kind == COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN;  // with Alt
            if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && !system) return;
            UINT key = 0;
            args->get_VirtualKey(&key);
            COREWEBVIEW2_PHYSICAL_KEY_STATUS status{};
            args->get_PhysicalKeyStatus(&status);
            if (delegate_->OnViewKey(key, status.WasKeyDown != FALSE)) {
              args->put_Handled(TRUE);
              return;
            }
            if (system) return;
            const auto shared = ComPtr<ICoreWebView2AcceleratorKeyPressedEventArgs>::Share(args);
            if (const auto args2 = SILL_AS(shared, ICoreWebView2AcceleratorKeyPressedEventArgs2);
                args2 && !IsEngineKey(key)) {
              args2->put_IsBrowserAcceleratorKeyEnabled(FALSE);
            }
          })
          .get(),
      &token);
  view_->add_NewWindowRequested(
      SILL_CALLBACK(NewWindowRequestedEventHandler,
                    [this](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
                      NewWindowRequest request(
                          std::make_unique<NewWindowRequest::Impl>(NewWindowRequest::Impl{
                              ComPtr<ICoreWebView2NewWindowRequestedEventArgs>::Share(args)}));
                      delegate_->OnViewNewWindow(id_, request);
                    })
          .get(),
      &token);
  if (const auto view9 = SILL_AS(view_, ICoreWebView2_9)) {
    view9->add_IsDefaultDownloadDialogOpenChanged(
        SILL_CALLBACK(IsDefaultDownloadDialogOpenChangedEventHandler,
                      [this](ICoreWebView2* sender, IUnknown*) {
                        const auto view =
                            SILL_AS(ComPtr<ICoreWebView2>::Share(sender), ICoreWebView2_9);
                        BOOL open = FALSE;
                        if (!view || FAILED(view->get_IsDefaultDownloadDialogOpen(&open))) return;
                        if (!open) {
                          engine_list_ = false;
                        } else if (!engine_list_) {
                          view->CloseDefaultDownloadDialog();
                        }
                      })
            .get(),
        &token);
  }
  view_->add_WindowCloseRequested(
      SILL_CALLBACK(WindowCloseRequestedEventHandler,
                    [this](ICoreWebView2*, IUnknown*) { delegate_->OnViewCloseRequested(id_); })
          .get(),
      &token);
  view_->add_ContainsFullScreenElementChanged(
      SILL_CALLBACK(ContainsFullScreenElementChangedEventHandler,
                    [this](ICoreWebView2* sender, IUnknown*) {
                      BOOL on = FALSE;
                      sender->get_ContainsFullScreenElement(&on);
                      delegate_->OnViewFullscreen(id_, on != FALSE);
                    })
          .get(),
      &token);
  view_->add_ProcessFailed(
      SILL_CALLBACK(ProcessFailedEventHandler,
                    [this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) {
                      COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
                      args->get_ProcessFailedKind(&kind);
                      if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) {
                        delegate_->OnViewProcessGone(id_, true);
                      } else if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED) {
                        delegate_->OnViewProcessGone(id_, false);
                      }
                    })
          .get(),
      &token);
}

void TabView::SubscribePage() {
  EventRegistrationToken token;
  view_->add_DocumentTitleChanged(SILL_CALLBACK(DocumentTitleChangedEventHandler,
                                                [this](ICoreWebView2* sender, IUnknown*) {
                                                  CoString title;
                                                  sender->get_DocumentTitle(title.Out());
                                                  delegate_->OnViewTitle(id_, title.c_str());
                                                })
                                      .get(),
                                  &token);
  view_->add_SourceChanged(
      SILL_CALLBACK(SourceChangedEventHandler,
                    [this](ICoreWebView2* sender, ICoreWebView2SourceChangedEventArgs* args) {
                      CoString url;
                      sender->get_Source(url.Out());
                      delegate_->OnViewUrl(id_, url.c_str());
                      BOOL new_document = TRUE;
                      args->get_IsNewDocument(&new_document);
                      if (!new_document) delegate_->OnViewMoved(id_);
                    })
          .get(),
      &token);
  view_->add_NavigationStarting(
      SILL_CALLBACK(NavigationStartingEventHandler,
                    [this](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
                      // A page that answered a form cannot be reproduced by loading its URL.
                      ComPtr<ICoreWebView2HttpRequestHeaders> headers;
                      BOOL body = FALSE;
                      if (SUCCEEDED(args->get_RequestHeaders(headers.Out())) && headers) {
                        headers->Contains(L"Content-Type", &body);
                      }
                      CoString url;
                      BOOL redirected = FALSE;
                      args->get_IsRedirected(&redirected);  // two sites could send it in circles
                      args->get_Uri(url.Out());
                      if (!body && !redirected && *url.c_str()) {
                        if (delegate_->OnViewNavigating(id_, url.c_str())) {
                          args->put_Cancel(TRUE);
                          return;
                        }
                      }
                      SetPageScript(delegate_->OnViewScript(url.c_str()));
                      blocked_ = 0;
                      if (counting_) ListenToRequests();
                      loading_uri_ = url.c_str();
                      navigating_ = true;
                      bad_certificate_.clear();
                      has_request_body_ = body != FALSE;
                      capture_granted_ = false;
                      delegate_->OnViewLoading(id_);
                    })
          .get(),
      &token);
  // The theme colour avoids a flash while the engine starts. Pages expect a white canvas.
  view_->add_ContentLoading(
      SILL_CALLBACK(ContentLoadingEventHandler,
                    [this](ICoreWebView2* sender, ICoreWebView2ContentLoadingEventArgs* args) {
                      BOOL error = FALSE;
                      args->get_IsErrorPage(&error);
                      error_page_ = error != FALSE;
                      args->get_NavigationId(&shown_navigation_);
                      prompts_->OnNewDocument();
                      if (!error_page_) {
                        SetCanvasColor(RGB(255, 255, 255));
                        delegate_->OnViewProblem(id_, std::nullopt);
                      }
                      CoString url;
                      if (SUCCEEDED(sender->get_Source(url.Out()))) {
                        delegate_->OnViewContent(id_, url.c_str(), error_page_);
                      }
                    })
          .get(),
      &token);
  view_->add_NavigationCompleted(
      SILL_CALLBACK(NavigationCompletedEventHandler,
                    [this](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) {
                      navigating_ = false;
                      RefreshScript();  // a download, or one that failed, leaves the page there
                      OnLoaded(args);
                    })
          .get(),
      &token);
  view_->add_HistoryChanged(
      SILL_CALLBACK(HistoryChangedEventHandler,
                    [this](ICoreWebView2*, IUnknown*) { delegate_->OnViewHistory(id_); })
          .get(),
      &token);
}

void TabView::OnLoaded(ICoreWebView2NavigationCompletedEventArgs* args) {
  BOOL ok = FALSE;
  COREWEBVIEW2_WEB_ERROR_STATUS status{};
  args->get_IsSuccess(&ok);
  args->get_WebErrorStatus(&status);
  int http = 0;
  const auto shared = ComPtr<ICoreWebView2NavigationCompletedEventArgs>::Share(args);
  if (const auto args2 = SILL_AS(shared, ICoreWebView2NavigationCompletedEventArgs2)) {
    args2->get_HttpStatusCode(&http);
  }
  if (ok) {
    delegate_->OnViewProblem(id_, std::nullopt);
  } else if (UINT64 navigation = 0; error_page_ && SUCCEEDED(args->get_NavigationId(&navigation)) &&
                                    navigation == shown_navigation_) {
    LoadError error = ErrorOf(bad_certificate_.empty() ? status : certificate_status_);
    if (http == 404 || http == 410) error = LoadError::kMissing;
    if (http == 401) error = LoadError::kSignIn;
    if (http >= 500) error = LoadError::kServer;
    delegate_->OnViewProblem(id_, DescribeProblem(error, DisplayHost(loading_uri_)));
  }
  delegate_->OnViewLoaded(id_, ok != FALSE);
}

void TabView::SubscribeProblems() {
  const auto view14 = SILL_AS(view_, ICoreWebView2_14);
  if (!view14) return;
  EventRegistrationToken token;
  view14->add_ServerCertificateErrorDetected(
      SILL_CALLBACK(
          ServerCertificateErrorDetectedEventHandler,
          [this](ICoreWebView2*, ICoreWebView2ServerCertificateErrorDetectedEventArgs* args) {
            CoString uri;
            CoString pem;
            ComPtr<ICoreWebView2Certificate> certificate;
            COREWEBVIEW2_WEB_ERROR_STATUS status{};
            args->get_RequestUri(uri.Out());
            args->get_ErrorStatus(&status);
            if (SUCCEEDED(args->get_ServerCertificate(certificate.Out())) && certificate) {
              certificate->ToPemEncoding(pem.Out());
            }
            const std::wstring host = Host(uri.c_str());
            if (*pem.c_str() && delegate_->OnViewCertificate(id_, host, pem.c_str())) {
              args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_ALWAYS_ALLOW);
              return;
            }
            // Cancelled, there would be no page to stand in the place of.
            args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_DEFAULT);
            if (host == Host(loading_uri_)) {
              bad_certificate_ = pem.c_str();
              bad_certificate_host_ = host;
              certificate_status_ = status;
            }
          })
          .get(),
      &token);
}

void TabView::SubscribeSigns() {
  EventRegistrationToken token;
  if (const auto view12 = SILL_AS(view_, ICoreWebView2_12)) {
    view12->add_StatusBarTextChanged(
        SILL_CALLBACK(StatusBarTextChangedEventHandler,
                      [this](ICoreWebView2*, IUnknown*) {
                        CoString text;
                        const auto view = SILL_AS(view_, ICoreWebView2_12);
                        if (view && SUCCEEDED(view->get_StatusBarText(text.Out()))) {
                          delegate_->OnViewStatus(id_, text.c_str());
                        }
                      })
            .get(),
        &token);
  }
  controller_->add_ZoomFactorChanged(
      SILL_CALLBACK(ZoomFactorChangedEventHandler,
                    [this](ICoreWebView2Controller* sender, IUnknown*) {
                      double factor = 1;
                      if (FAILED(sender->get_ZoomFactor(&factor)) ||
                          std::abs(factor - zoom_) < 0.005) {
                        return;
                      }
                      zoom_ = factor;
                      delegate_->OnViewZoom(id_, factor);
                    })
          .get(),
      &token);
  if (const auto view24 = SILL_AS(view_, ICoreWebView2_24)) {
    view24->add_NotificationReceived(
        SILL_CALLBACK(NotificationReceivedEventHandler,
                      [this](ICoreWebView2*, ICoreWebView2NotificationReceivedEventArgs* args) {
                        ComPtr<ICoreWebView2Notification> notification;
                        if (FAILED(args->get_Notification(notification.Out())) || !notification)
                          return;
                        args->put_Handled(TRUE);
                        CoString origin;
                        args->get_SenderOrigin(origin.Out());
                        delegate_->OnViewNotice(id_, MakePageNotice(notification.get()),
                                                origin.c_str());
                      })
            .get(),
        &token);
  }
}

void TabView::SetColorScheme(ThemeChoice choice) {
  const auto view13 = SILL_AS(view_, ICoreWebView2_13);
  ComPtr<ICoreWebView2Profile> profile;
  if (!view13 || FAILED(view13->get_Profile(profile.Out()))) return;
  profile->put_PreferredColorScheme(
      choice == ThemeChoice::kLight  ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT
      : choice == ThemeChoice::kDark ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK
                                     : COREWEBVIEW2_PREFERRED_COLOR_SCHEME_AUTO);
}

void TabView::SetMuted(bool muted) {
  if (const auto view8 = SILL_AS(view_, ICoreWebView2_8)) view8->put_IsMuted(muted);
}

void TabView::SetZoom(double factor) {
  if (std::abs(factor - zoom_) < 0.005) return;
  zoom_ = factor;
  controller_->put_ZoomFactor(factor);
}

void TabView::AskUnsaved(std::function<void(bool)> answer) {
  // As the engine would ask, but without taking the page apart.
  constexpr wchar_t kAsk[] =
      LR"js((() => {
  if (!navigator.userActivation?.hasBeenActive) return 0;
  const event = document.createEvent("BeforeUnloadEvent");
  event.initEvent("beforeunload", false, true);
  dispatchEvent(event);
  return event.defaultPrevented || event.returnValue !== "" ? 1 : 0;
})())js";
  struct Waiting {
    size_t left = 0;
    bool unsaved = false;
    std::function<void(bool)> answer;
  };
  Resume();
  const auto waiting = std::make_shared<Waiting>();
  const FrameList frames = *frames_;
  waiting->left = frames.size() + 1;
  waiting->answer = std::move(answer);
  const auto handler =
      SILL_CALLBACK(ExecuteScriptCompletedHandler, [waiting](HRESULT status, LPCWSTR json) {
        waiting->unsaved |= SUCCEEDED(status) && json && std::wstring_view(json) == L"1";
        // Without those that do not answer, when it is known.
        if ((--waiting->left == 0 || waiting->unsaved) && waiting->answer) {
          std::exchange(waiting->answer, nullptr)(waiting->unsaved);
        }
      });
  if (FAILED(view_->ExecuteScript(kAsk, handler.get()))) handler->Invoke(E_FAIL, nullptr);
  for (const auto& frame : frames) {
    if (FAILED(frame->ExecuteScript(kAsk, handler.get()))) handler->Invoke(E_FAIL, nullptr);
  }
}

void TabView::AskToClose() {
  Resume();
  view_->CallDevToolsProtocolMethod(L"Page.close", L"{}", nullptr);
}

void TabView::SubscribeDownloads() {
  const auto view4 = SILL_AS(view_, ICoreWebView2_4);
  if (!view4) return;
  EventRegistrationToken token;
  view4->add_DownloadStarting(
      SILL_CALLBACK(DownloadStartingEventHandler,
                    [this, alive = std::weak_ptr<int>(alive_), active = downloads_](
                        ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) {
                      if (!alive.expired()) {
                        DownloadStart start(args);
                        delegate_->OnViewDownload(id_, start);
                      }
                      ComPtr<ICoreWebView2DownloadOperation> operation;
                      if (FAILED(args->get_DownloadOperation(operation.Out()))) return;
                      ++*active;
                      EventRegistrationToken state_token;
                      operation->add_StateChanged(
                          SILL_CALLBACK(
                              StateChangedEventHandler,
                              [active, counted = true](ICoreWebView2DownloadOperation* sender,
                                                       IUnknown*) mutable {
                                COREWEBVIEW2_DOWNLOAD_STATE state{};
                                sender->get_State(&state);
                                const bool running =
                                    state == COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS;
                                if (running != counted) *active += running ? 1 : -1;
                                counted = running;
                              })
                              .get(),
                          &state_token);
                    })
          .get(),
      &token);
}

void TabView::TrackFrame(const std::shared_ptr<FrameList>& frames, ICoreWebView2Frame* frame) {
  const auto shared = ComPtr<ICoreWebView2Frame>::Share(frame);
  const auto frame2 = SILL_AS(shared, ICoreWebView2Frame2);
  if (!frame2) return;
  frames->push_back(frame2);
  // Weak: the list holds the frames, so a frame must not keep the list alive.
  const std::weak_ptr<FrameList> weak = frames;
  EventRegistrationToken token;
  frame2->add_Destroyed(
      SILL_CALLBACK(FrameDestroyedEventHandler,
                    [weak, key = frame2.get()](ICoreWebView2Frame*, IUnknown*) {
                      if (const auto list = weak.lock()) {
                        std::erase_if(*list, [key](const auto& f) { return f.get() == key; });
                      }
                    })
          .get(),
      &token);
  if (const auto frame7 = SILL_AS(shared, ICoreWebView2Frame7)) {
    frame7->add_FrameCreated(
        SILL_CALLBACK(FrameChildFrameCreatedEventHandler,
                      [weak](ICoreWebView2Frame*, ICoreWebView2FrameCreatedEventArgs* args) {
                        const auto list = weak.lock();
                        ComPtr<ICoreWebView2Frame> child;
                        if (list && SUCCEEDED(args->get_Frame(child.Out()))) {
                          TrackFrame(list, child.get());
                        }
                      })
            .get(),
        &token);
  }
}

void TabView::SubscribeFrames() {
  const auto view4 = SILL_AS(view_, ICoreWebView2_4);
  if (!view4) return;
  EventRegistrationToken token;
  view4->add_FrameCreated(
      SILL_CALLBACK(FrameCreatedEventHandler,
                    [frames = frames_](ICoreWebView2*, ICoreWebView2FrameCreatedEventArgs* args) {
                      ComPtr<ICoreWebView2Frame> frame;
                      if (SUCCEEDED(args->get_Frame(frame.Out()))) TrackFrame(frames, frame.get());
                    })
          .get(),
      &token);
}

void TabView::SubscribeSound() {
  const auto view8 = SILL_AS(view_, ICoreWebView2_8);
  if (!view8) return;
  EventRegistrationToken token;
  view8->add_IsDocumentPlayingAudioChanged(
      SILL_CALLBACK(IsDocumentPlayingAudioChangedEventHandler,
                    [this](ICoreWebView2*, IUnknown*) {
                      BOOL playing = FALSE;
                      if (const auto view = SILL_AS(view_, ICoreWebView2_8)) {
                        view->get_IsDocumentPlayingAudio(&playing);
                      }
                      delegate_->OnViewSound(id_, playing != FALSE);
                    })
          .get(),
      &token);
}

void TabView::SubscribeMenu() {
  const auto view11 = SILL_AS(view_, ICoreWebView2_11);
  if (!view11) return;
  EventRegistrationToken token;
  view11->add_ContextMenuRequested(
      SILL_CALLBACK(
          ContextMenuRequestedEventHandler,
          [this](ICoreWebView2*, ICoreWebView2ContextMenuRequestedEventArgs* args) {
            ComPtr<ICoreWebView2ContextMenuItemCollection> collection;
            ComPtr<ICoreWebView2Deferral> deferral;
            POINT point{};
            if (FAILED(args->get_MenuItems(collection.Out())) ||
                FAILED(args->get_Location(&point)) || FAILED(args->GetDeferral(deferral.Out()))) {
              return;
            }
            args->put_Handled(TRUE);
            std::vector<MenuItem> items = ItemsOf(collection.get(), view_.get());
            items.push_back(MenuLine());
            items.push_back({.id = kInspectItem, .text = L"Inspect", .keys = {}, .children = {}});
            delegate_->OnViewMenu(id_, std::move(items), ToPoint(point),
                                  [this, alive = std::weak_ptr<int>(alive_), deferral, point,
                                   kept = ComPtr<ICoreWebView2ContextMenuRequestedEventArgs>::Share(
                                       args)](std::optional<int> chosen) {
                                    if (chosen && *chosen > 0) kept->put_SelectedCommandId(*chosen);
                                    deferral->Complete();
                                    if (chosen == kInspectItem && !alive.expired()) {
                                      delegate_->OnViewInspect(id_, ToPoint(InPage(point)));
                                    }
                                  });
          })
          .get(),
      &token);
}

POINT TabView::InPage(POINT point) const {
  // From the pixels of the window to those of the page.
  double zoom = 1;
  double scale = 1;
  controller_->get_ZoomFactor(&zoom);
  if (const auto controller3 = SILL_AS(controller_, ICoreWebView2Controller3)) {
    controller3->get_RasterizationScale(&scale);
  }
  const double factor = zoom * scale > 0 ? zoom * scale : 1;
  return {std::lround(point.x / factor), std::lround(point.y / factor)};
}

void TabView::SubscribeIcon() {
  const auto view15 = SILL_AS(view_, ICoreWebView2_15);
  if (!view15) return;
  EventRegistrationToken token;
  view15->add_FaviconChanged(
      SILL_CALLBACK(FaviconChangedEventHandler,
                    [this](ICoreWebView2* sender, IUnknown*) {
                      const auto shared = ComPtr<ICoreWebView2>::Share(sender);
                      const auto source = SILL_AS(shared, ICoreWebView2_15);
                      CoString uri;
                      if (!source || FAILED(source->get_FaviconUri(uri.Out())) || !*uri.c_str()) {
                        return;
                      }
                      std::wstring host = SourceHost();
                      if (icon_uri_ == uri.c_str() && icon_host_ == host) return;
                      icon_uri_ = uri.c_str();
                      icon_host_ = std::move(host);
                      if (icon_uri_.size() > kMaxIconUri) {
                        TakeSmallIcon();
                      } else {
                        AskForIcon(icon_uri_, icon_host_);
                      }
                    })
          .get(),
      &token);
}

std::wstring TabView::Source() const {
  CoString source;
  return SUCCEEDED(view_->get_Source(source.Out())) ? source.c_str() : std::wstring();
}

void TabView::ClearSiteData(const std::wstring& origin) {
  if (!view_) return;
  const std::wstring parameters =
      L"{\"origin\":" + ToJsonString(origin) + L",\"storageTypes\":\"all\"}";
  view_->CallDevToolsProtocolMethod(L"Storage.clearDataForOrigin", parameters.c_str(), nullptr);
}

std::wstring TabView::SourceSite() const { return Host(Source()); }

std::wstring TabView::SourceHost() const {
  CoString source;
  return SUCCEEDED(view_->get_Source(source.Out())) ? DisplayHost(source.c_str()) : std::wstring();
}

void TabView::AskForIcon(const std::wstring& uri, const std::wstring& host) {
  const std::wstring parameters = L"{\"expression\":" +
                                  ToJsonString(kIconScript + (L"(" + ToJsonString(uri) + L")")) +
                                  L",\"awaitPromise\":true,\"returnByValue\":true}";
  const HRESULT result = view_->CallDevToolsProtocolMethod(
      L"Runtime.evaluate", parameters.c_str(),
      SILL_CALLBACK(CallDevToolsProtocolMethodCompletedHandler, [this,
                                                                 alive = std::weak_ptr<int>(alive_),
                                                                 uri, host](HRESULT status,
                                                                            LPCWSTR json) {
        // Another page may have come meanwhile.
        if (alive.expired() || icon_uri_ != uri || icon_host_ != host || SourceHost() != host) {
          return;
        }
        const std::string png = SUCCEEDED(status) && json ? PngIn(json) : std::string();
        if (png.empty()) {
          TakeSmallIcon();
          icon_uri_.clear();  // it may have been in the middle of a reload: asked for again
        } else {
          delegate_->OnViewIcon(id_, png);
        }
      }).get());
  if (FAILED(result)) TakeSmallIcon();
}

void TabView::TakeSmallIcon() {
  const auto view15 = SILL_AS(view_, ICoreWebView2_15);
  if (!view15) return;
  view15->GetFavicon(
      COREWEBVIEW2_FAVICON_IMAGE_FORMAT_PNG,
      SILL_CALLBACK(GetFaviconCompletedHandler, [this, alive = std::weak_ptr<int>(alive_),
                                                 host = icon_host_](HRESULT status,
                                                                    IStream* stream) {
        if (alive.expired() || FAILED(status) || !stream || SourceHost() != host) return;
        const std::string png = ReadStream(stream, kMaxIconBytes);
        if (!png.empty()) delegate_->OnViewIcon(id_, png);
      }).get());
}

ComPtr<ICoreWebView2Find> TabView::Finder() {
  if (find_) return find_;
  const auto view28 = SILL_AS(view_, ICoreWebView2_28);
  if (!view28 || FAILED(view28->get_Find(find_.Out()))) return {};
  EventRegistrationToken token;
  const auto tell = [this] {
    INT32 index = 0;
    INT32 count = 0;
    find_->get_ActiveMatchIndex(&index);
    find_->get_MatchCount(&count);
    if (!find_text_.empty()) delegate_->OnViewFound(id_, std::max(index, 0), std::max(count, 0));
  };
  find_->add_MatchCountChanged(SILL_CALLBACK(FindMatchCountChangedEventHandler,
                                             [tell](ICoreWebView2Find*, IUnknown*) { tell(); })
                                   .get(),
                               &token);
  find_->add_ActiveMatchIndexChanged(
      SILL_CALLBACK(FindActiveMatchIndexChangedEventHandler,
                    [tell](ICoreWebView2Find*, IUnknown*) { tell(); })
          .get(),
      &token);
  return find_;
}

void TabView::Find(const std::wstring& text, bool forward) {
  const ComPtr<ICoreWebView2Find> find = Finder();
  if (!find) return;
  if (text.empty()) {
    StopFind();
    return;
  }
  if (text == find_text_) {
    forward ? find->FindNext() : find->FindPrevious();
    return;
  }
  const auto view2 = SILL_AS(view_, ICoreWebView2_2);
  ComPtr<ICoreWebView2Environment> environment;
  ComPtr<ICoreWebView2FindOptions> options;
  if (!view2 || FAILED(view2->get_Environment(environment.Out()))) return;
  const auto environment15 = SILL_AS(environment, ICoreWebView2Environment15);
  if (!environment15 || FAILED(environment15->CreateFindOptions(options.Out()))) return;
  options->put_FindTerm(text.c_str());
  options->put_ShouldHighlightAllMatches(TRUE);
  options->put_SuppressDefaultFindDialog(TRUE);
  find_text_ = text;
  find->Start(options.get(),
              SILL_CALLBACK(FindStartCompletedHandler, [this, alive = std::weak_ptr<int>(alive_),
                                                        text](HRESULT status) {
                // So that the next try starts it.
                if (!alive.expired() && FAILED(status) && find_text_ == text) {
                  find_text_.clear();
                }
              }).get());
}

void TabView::StopFind() {
  if (find_ && !find_text_.empty()) find_->Stop();
  find_text_.clear();
}

void TabView::Navigate(const std::wstring& url) {
  Resume();
  SetPageScript(delegate_->OnViewScript(url));  // before the page begins
  if (view_->Navigate(url.c_str()) == E_INVALIDARG) view_->Navigate(L"about:blank");
}

bool TabView::CanGoBack() const {
  BOOL can = FALSE;
  view_->get_CanGoBack(&can);
  return can != FALSE;
}

bool TabView::CanGoForward() const {
  BOOL can = FALSE;
  view_->get_CanGoForward(&can);
  return can != FALSE;
}

void TabView::Reload() {
  Resume();
  view_->Reload();
}

void TabView::ScrollTo(double y) {
  const std::wstring script =
      L"window.scrollTo(0," + std::to_wstring(static_cast<long long>(y)) + L")";
  view_->ExecuteScript(script.c_str(), nullptr);
}

void TabView::Show(const RECT& bounds) {
  Resume();
  controller_->put_Bounds(bounds);
  controller_->put_IsVisible(TRUE);
  visible_ = true;
}

void TabView::Hide() {
  controller_->put_IsVisible(FALSE);
  visible_ = false;
}

void TabView::SetBounds(const RECT& bounds) { controller_->put_Bounds(bounds); }

void TabView::Focus() { controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); }

void TabView::NotifyMoved() { controller_->NotifyParentWindowPositionChanged(); }

void TabView::Suspend() {
  const auto view3 = SILL_AS(view_, ICoreWebView2_3);
  if (!view3 || visible_ || suspended_ || suspending_) return;
  suspending_ = true;
  const std::weak_ptr<int> alive = alive_;
  const HRESULT result = view3->TrySuspend(
      SILL_CALLBACK(TrySuspendCompletedHandler, [this, alive](HRESULT status, BOOL ok) {
        if (alive.expired()) return;
        suspending_ = false;
        suspended_ = SUCCEEDED(status) && ok && !visible_;
      }).get());
  if (FAILED(result)) suspending_ = false;
}

void TabView::Resume() {
  if (!suspended_ && !suspending_) return;
  if (const auto view3 = SILL_AS(view_, ICoreWebView2_3)) view3->Resume();
  suspended_ = false;
}

bool TabView::IsBusy() const {
  if (capture_granted_ || has_request_body_ || *downloads_ > 0) return true;
  BOOL audio = FALSE;
  if (const auto view8 = SILL_AS(view_, ICoreWebView2_8)) view8->get_IsDocumentPlayingAudio(&audio);
  return audio != FALSE;
}

void TabView::Probe(std::function<void(ProbeResult)> callback) {
  Resume();
  struct Pending {
    size_t answers_left = 0;
    ProbeResult result{.safe = true, .scroll_y = 0};
    std::function<void(ProbeResult)> callback;
  };
  const auto pending = std::make_shared<Pending>();
  const FrameList frames = *frames_;
  pending->answers_left = frames.size() + 1;
  pending->callback = std::move(callback);
  const auto finish_one = [alive = std::weak_ptr<int>(alive_), pending] {
    if (--pending->answers_left == 0 && !alive.expired()) pending->callback(pending->result);
  };
  view_->ExecuteScript(
      kProbeScript, SILL_CALLBACK(ExecuteScriptCompletedHandler, [pending, finish_one](
                                                                     HRESULT status, LPCWSTR json) {
                      ProbeResult page;
                      if (SUCCEEDED(status) && json) page = ParseProbe(json);
                      pending->result.safe &= page.safe;
                      pending->result.scroll_y = page.scroll_y;
                      finish_one();
                    }).get());
  for (const auto& frame : frames) {
    const HRESULT started = frame->ExecuteScript(
        kProbeScript,
        SILL_CALLBACK(ExecuteScriptCompletedHandler, [pending, finish_one](HRESULT status,
                                                                           LPCWSTR json) {
          // A frame that is gone has nothing left to lose.
          if (SUCCEEDED(status) && json) {
            pending->result.safe &= ParseProbe(json).safe;
          }
          finish_one();
        }).get());
    if (FAILED(started)) finish_one();
  }
}

}  // namespace sill
