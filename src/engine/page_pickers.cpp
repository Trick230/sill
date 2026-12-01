#include "engine/page_pickers.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "core/json_text.h"
#include "core/utf.h"

namespace sill {
namespace {

constexpr size_t kMaxMessage = 1 << 20;

constexpr wchar_t kScript[] =
    LR"js((() => {
  if (self.sill) return self.sill.next();
  const waiting = [];
  let told = null;
  let target = null, held = false, turn = 0, where = '', lastTarget = null, lastClosed = 0;
  const send = (...lines) => {
    waiting.push(lines.join('\n'));
    if (told) told(waiting.shift());
    told = null;
  };
  const line = (text) => text.replace(/\s+/g, ' ').trim().slice(0, 120);
  // In pixels of the window, or nothing when a frame of another site is in between.
  const place = (element) => {
    const box = element.getBoundingClientRect();
    let x = box.left, y = box.top;
    try {
      for (let w = self; w !== w.top; w = w.parent) {
        const frame = w.frameElement;
        if (!frame) return null;
        const outer = frame.getBoundingClientRect();
        x += outer.left + frame.clientLeft;
        y += outer.top + frame.clientTop;
      }
      const view = top.visualViewport;
      const size = top.devicePixelRatio * view.scale;
      return [(x - view.offsetLeft) * size, (y - view.offsetTop) * size, box.width * size,
              box.height * size].map(Math.round);
    } catch { return null; }
  };
  const open = (element, kind, rest) => {
    const at = place(element);
    if (!at || at[2] < 1 || at[3] < 1) return false;
    if (element === lastTarget && performance.now() - lastClosed < 250) return true;
    if (element === target) {
      send('close');
      return true;
    }
    target = lastTarget = element;
    where = at.join();
    send(kind, ++turn, ...at, ...rest);
    return true;
  };
  const openList = (select) => {
    const rows = [];
    let group = null;
    const few = select.options.length <= 500;
    [...select.options].forEach((option, i) => {
      if (option.hidden || (few && getComputedStyle(option).display === 'none')) return;
      const parent = option.parentElement.localName === 'optgroup' ? option.parentElement : null;
      if (parent !== group && parent) rows.push('g|' + line(parent.label));
      group = parent;
      rows.push(i + (option.disabled || parent?.disabled ? 'd' : ' ') + '|' + line(option.label || option.text));
    });
    return rows.length > 0 && rows.length <= 5000 && open(select, 'list', [select.selectedIndex, ...rows]);
  };
  // Sign-ins: the field of the user and that of the password.
  const isText = (e) => e?.localName === 'input' && ['text', 'email', 'tel'].includes(e.type) &&
      !e.readOnly && !e.matches(':disabled');
  const isSeen = (e) => e.getClientRects().length > 0 && getComputedStyle(e).visibility !== 'hidden';
  // Not codes that are good once, nor those of cards.
  const isSecret = (e) => e?.localName === 'input' && e.type === 'password' && !e.readOnly &&
      !e.matches(':disabled') && !/one-time-code|cc-/.test(e.autocomplete || '') &&
      e.inputMode !== 'numeric' && !(e.maxLength > 0 && e.maxLength < 7) && isSeen(e);
  const inputsNear = (e) => [...(e.form ? e.form.elements : (e.getRootNode().querySelectorAll?.('input') || []))];
  const loginAt = (e) => {
    if (!isText(e) && !isSecret(e)) return null;
    const all = inputsNear(e);
    const secrets = all.filter(isSecret);
    if (secrets.length === 0) {
      const named = isText(e) && /username|email/.test(e.autocomplete || '') ||
          (isText(e) && e.type === 'email' && e.autocomplete !== 'off');
      return named ? { user: e, secrets, news: [], current: null, at: e } : null;
    }
    const before = all.slice(0, all.indexOf(secrets[0])).filter(isText);
    const user = before.find((f) => /username/.test(f.autocomplete)) || before[before.length - 1] || null;
    if (e !== user && !secrets.includes(e)) return null;
    const made = secrets.filter((f) => f.autocomplete === 'new-password');
    // Without a hint: the same one twice, after the current one when there are three.
    const news = made.length > 0 ? made
        : secrets.length === 2 ? secrets : secrets.length === 3 ? secrets.slice(1) : [];
    const current = secrets.find((f) => !news.includes(f)) || null;
    return { user, secrets, news, current, at: e };
  };
  let offered = null, entered = '';
  const offer = (e) => {
    const login = loginAt(e);
    if (!login || target) return;
    const at = place(e);
    if (!at || at[2] < 1 || at[3] < 1) return;
    offered = login;
    where = at.join();
    send('login', ++turn, ...at, self.origin, login.news.includes(e) ? 'new' : '');
  };
  const note = (e) => {
    const login = loginAt(e) || (e?.form && loginAt([...e.form.elements].find(isSecret) || [...e.form.elements].find(isText)));
    if (!login || !place(login.secrets[0] || login.user)) return;
    const filled = login.secrets.filter((f) => f.value);
    // Two that differ are the current one and the new one.
    const secret = filled.length === 2 && filled[0].value !== filled[1].value ? filled[1]
        : login.news.find((f) => f.value) || filled[0];
    const user = login.user?.value || '';
    const now = JSON.stringify([user, secret?.value || '']);
    if ((!user && !secret?.value) || now === entered) return;
    entered = now;
    send('entered', encodeURIComponent(self.origin), encodeURIComponent(user),
        encodeURIComponent(secret?.value || ''));
  };
  const isList = (e) => e?.localName === 'select' && !e.multiple && e.size <= 1 &&
      !e.matches(':disabled') && getComputedStyle(e).appearance !== 'base-select';
  const dates = ['date', 'month', 'week', 'time', 'datetime-local'];
  const isDate = (e) => e?.localName === 'input' && dates.includes(e.type) &&
      !e.matches(':disabled') && !e.readOnly;
  const isColor = (e) => e?.localName === 'input' && e.type === 'color' && !e.matches(':disabled');
  const openValue = (e) => open(e, e.type, [e.value, e.min || '', e.max || '']);
  const first = (event) => event.composedPath()[0];
  const stop = (event) => { event.preventDefault(); event.stopImmediatePropagation(); };
  // After the page, which may not want them opened.
  addEventListener('mousedown', (event) => {
    if (!event.isTrusted || event.button !== 0 || event.defaultPrevented) return;
    let e = first(event);
    if (e?.localName === 'option') e = e.closest('select');
    if (!isList(e)) return;
    if (openList(e)) {
      event.preventDefault();
      e.focus({ preventScroll: true });
    }
  });
  addEventListener('click', (event) => {
    if (!event.isTrusted) return;
    const e = first(event);
    offer(e);
    // What sends a form, or stands for it right after the password where there is none.
    const button = e?.closest?.('button, input[type=submit]');
    if (button?.form && button.type === 'submit') {
      note([...button.form.elements].find((f) => isSecret(f) && f.value) ||
          [...button.form.elements].find(isText));
    } else if (button && !button.form) {
      const before = [...(button.getRootNode().querySelectorAll?.('input, button') || [])];
      const last = before.slice(0, before.indexOf(button)).pop();
      if (isSecret(last) && last.value) note(last);
    }
    if (event.defaultPrevented) return;
    if (isColor(e)) {
      if (openValue(e)) event.preventDefault();
    } else if (isDate(e)) {
      // Only its button opens it, unless the page stretched that over the control.
      const button = getComputedStyle(e, '::-webkit-calendar-picker-indicator');
      const box = e.getBoundingClientRect();
      const wide = parseFloat(getComputedStyle(e).paddingRight) + parseFloat(button.width || 0) + 8;
      const inside = event.clientX >= box.left && event.clientX < box.right &&
          event.clientY >= box.top && event.clientY < box.bottom;
      const over = (button.position === 'absolute' && getComputedStyle(e).position !== 'absolute') ||
          event.clientX >= box.right - Math.max(wide, 24);
      if (inside && over && button.display !== 'none' && openValue(e)) event.preventDefault();
    }
  });
  addEventListener('keydown', (event) => {
    if (!event.isTrusted) return;
    if (target || held) {
      if (['Shift', 'Control', 'Alt', 'Meta'].includes(event.key)) return;
      stop(event);
      send('key', event.key);
    }
  }, true);
  addEventListener('keydown', (event) => {
    if (!event.isTrusted || event.defaultPrevented) return;
    const e = first(event);
    const arrow = event.key === 'ArrowDown' || event.key === 'ArrowUp';
    const opens = event.key === 'F4' || (event.altKey && arrow);
    if (isList(e)) {
      if ((opens || (event.key === ' ' && !event.ctrlKey)) && openList(e)) event.preventDefault();
    } else if (isDate(e)) {
      if ((opens || event.key === ' ') && openValue(e)) event.preventDefault();
    } else if (isColor(e)) {
      if ((event.key === ' ' || event.key === 'Enter') && openValue(e)) event.preventDefault();
    }
  });
  addEventListener('submit', (event) => {
    if (event.isTrusted) note([...event.target.elements].find(isSecret) || [...event.target.elements].find(isText));
  }, true);
  addEventListener('input', () => {
    if (offered) send('close');
    offered = null;
  }, true);
  addEventListener('keydown', (event) => {
    if (event.isTrusted && event.key === 'Enter') note(first(event));
  }, true);
  const away = () => { if (target && String(place(target)) !== where) send('close'); };
  addEventListener('scroll', away, true);
  addEventListener('resize', away);
  addEventListener('pagehide', () => {
    if (target || offered) send('close');
    offered = null;
    target = null;
    held = false;
  });
  const tell = (element, type) =>
      element.dispatchEvent(new Event(type, { bubbles: true, composed: type === 'input' }));
  self.sill = {
    choose(of, index) {
      if (of !== turn) return;
      const e = target;
      this.closed(of);
      if (!e || e.selectedIndex === index) return;
      e.selectedIndex = index;
      tell(e, 'input');
      tell(e, 'change');
    },
    put(of, value, last) {
      if (of !== turn) return;
      const e = target;
      if (last) this.closed(of);
      if (!e) return;
      if (e.value !== value) {
        e.value = value;
        e.sillChanged = true;
        tell(e, 'input');
      }
      if (last && e.sillChanged) tell(e, 'change');
      if (last) delete e.sillChanged;
    },
    closed(of) {
      if (of !== turn) return;
      target = null;
      lastClosed = performance.now();
    },
    hold(on) { held = on; },
    fill(of, user, secret) {
      if (of !== turn || !offered) return;
      const login = offered;
      offered = null;
      const put = (e, value) => {
        if (!e || e.value === value) return;
        e.value = value;
        tell(e, 'input');
        tell(e, 'change');
      };
      if (user) put(login.user, user);
      // A new one has no user with it.
      const fields = user === '' && login.news.length > 0 ? login.news
          : login.secrets.includes(login.at) ? [login.at]
          : [login.current || login.secrets[0]];
      for (const field of fields) put(field, secret);
      (fields[0] || login.user)?.focus({ preventScroll: true });
    },
    // What comes next. Nothing when it is asked for again.
    next() {
      if (told) told('');
      told = null;
      if (waiting.length > 0) return Promise.resolve(waiting.shift());
      return new Promise((resolve) => { told = resolve; });
    },
  };
  return self.sill.next();
})())js";

// What encodeURIComponent made.
std::wstring FromUriText(std::wstring_view text) {
  std::string out;
  const std::string bytes = ToUtf8(text);
  for (size_t i = 0; i < bytes.size(); ++i) {
    if (bytes[i] == '%' && i + 2 < bytes.size()) {
      out += static_cast<char>(std::strtol(bytes.substr(i + 1, 2).c_str(), nullptr, 16));
      i += 2;
    } else {
      out += bytes[i];
    }
  }
  return FromUtf8(out);
}

}  // namespace

PagePickers::PagePickers(ComPtr<ICoreWebView2> view, Callbacks callbacks)
    : view_(std::move(view)), callbacks_(std::move(callbacks)) {
  if (FAILED(view_->GetDevToolsProtocolEventReceiver(L"Page.frameNavigated", receiver_.Out()))) {
    return;
  }
  receiver_->add_DevToolsProtocolEventReceived(
      SILL_CALLBACK(DevToolsProtocolEventReceivedEventHandler,
                    [this, alive = std::weak_ptr<int>(alive_)](
                        ICoreWebView2*, ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args) {
                      CoString json;
                      if (!alive.expired() &&
                          SUCCEEDED(args->get_ParameterObjectAsJson(json.Out()))) {
                        Enter(JsonStringValue(json.c_str(), L"id"));
                      }
                    })
          .get(),
      &token_);
  Install();
}

PagePickers::~PagePickers() {
  if (receiver_) receiver_->remove_DevToolsProtocolEventReceived(token_);
}

void PagePickers::Install() { view_->CallDevToolsProtocolMethod(L"Page.enable", L"{}", nullptr); }

void PagePickers::Enter(const std::wstring& frame) {
  // A world of its own in the frame. Asking for what happens in it needs nothing that the page
  // could notice, which being told would.
  if (frame.empty()) return;
  view_->CallDevToolsProtocolMethod(
      L"Page.createIsolatedWorld",
      (L"{\"frameId\":" + ToJsonString(frame) + L",\"worldName\":\"sill\"}").c_str(),
      SILL_CALLBACK(CallDevToolsProtocolMethodCompletedHandler, [this, alive = std::weak_ptr<int>(
                                                                           alive_)](HRESULT status,
                                                                                    LPCWSTR json) {
        if (alive.expired() || FAILED(status) || !json) return;
        const long long context = JsonNumberValue(json, L"executionContextId");
        if (context < 0) return;
        contexts_.insert(context);
        Listen(context, kScript);
      }).get());
}

void PagePickers::Listen(long long context, const std::wstring& expression) {
  view_->CallDevToolsProtocolMethod(
      L"Runtime.evaluate",
      (L"{\"expression\":" + ToJsonString(expression) +
       L",\"silent\":true,\"awaitPromise\":true,\"returnByValue\":true,\"contextId\":" +
       std::to_wstring(context) + L"}")
          .c_str(),
      SILL_CALLBACK(CallDevToolsProtocolMethodCompletedHandler, [this,
                                                                 alive = std::weak_ptr<int>(alive_),
                                                                 context](HRESULT status,
                                                                          LPCWSTR json) {
        if (alive.expired()) return;
        if (FAILED(status) || !json) {
          contexts_.erase(context);  // the document is gone
          if (context == open_) callbacks_.on_close();
          return;
        }
        const std::wstring lines = JsonStringValue(json, L"value");
        if (lines.empty()) return;
        if (lines.size() <= kMaxMessage) OnMessage(context, lines);
        Listen(context, L"sill.next()");
      }).get());
}

void PagePickers::OnMessage(long long context, const std::wstring& lines) {
  if (lines == L"close") {
    callbacks_.on_close();
  } else if (lines.starts_with(L"key\n")) {
    callbacks_.on_key(lines.substr(4));
  } else if (lines.starts_with(L"entered\n")) {
    std::wstring_view rest = std::wstring_view(lines).substr(8);
    std::wstring parts[3];
    for (std::wstring& part : parts) {
      const size_t end = rest.find(L'\n');
      part = FromUriText(rest.substr(0, end));
      rest.remove_prefix(end == std::wstring_view::npos ? rest.size() : end + 1);
    }
    callbacks_.on_entered(parts[0], parts[1], parts[2]);
  } else if (auto request = ParsePick(lines)) {
    open_ = context;
    callbacks_.on_open(context, std::move(*request));
  }
}

void PagePickers::Run(long long context, const std::wstring& call) {
  Evaluate(context, L"sill." + call);
}

void PagePickers::Evaluate(long long context, const std::wstring& expression) {
  view_->CallDevToolsProtocolMethod(
      L"Runtime.evaluate",
      (L"{\"expression\":" + ToJsonString(expression) +
       L",\"silent\":true,\"userGesture\":true,\"contextId\":" + std::to_wstring(context) + L"}")
          .c_str(),
      SILL_CALLBACK(CallDevToolsProtocolMethodCompletedHandler, [this,
                                                                 alive = std::weak_ptr<int>(alive_),
                                                                 context](HRESULT status, LPCWSTR) {
        if (!alive.expired() && FAILED(status)) contexts_.erase(context);
      }).get());
}

void PagePickers::Choose(long long context, int turn, int index) {
  Run(context, L"choose(" + std::to_wstring(turn) + L',' + std::to_wstring(index) + L")");
}

void PagePickers::Put(long long context, int turn, const std::wstring& value, bool last) {
  Run(context, L"put(" + std::to_wstring(turn) + L',' + ToJsonString(value) +
                   (last ? L",true)" : L",false)"));
}

void PagePickers::Fill(long long context, int turn, const std::wstring& origin,
                       const std::wstring& user, const std::wstring& password) {
  Evaluate(context, L"location.origin===" + ToJsonString(origin) + L"&&self.origin===" +
                        ToJsonString(origin) + L"&&self.sill&&sill.fill(" + std::to_wstring(turn) +
                        L',' + ToJsonString(user) + L',' + ToJsonString(password) + L")");
}

void PagePickers::Closed(long long context, int turn) {
  Run(context, L"closed(" + std::to_wstring(turn) + L")");
}

void PagePickers::KeepKeys(bool keep) {
  const std::set<long long> contexts = contexts_;
  for (const long long context : contexts) Run(context, keep ? L"hold(true)" : L"hold(false)");
}

}  // namespace sill
