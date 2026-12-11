#include "engine/webview2/page_pickers.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cwchar>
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
  // In pixels of the window. Inside a frame of another site, of that frame, and `framed` says so: Sill
  // adds where the frame is.
  let framed = false;
  const place = (element) => {
    const box = element.getBoundingClientRect();
    let x = box.left, y = box.top, w = self;
    try {
      for (; w !== w.top; w = w.parent) {
        const frame = w.frameElement;
        if (!frame) break;
        const outer = frame.getBoundingClientRect();
        x += outer.left + frame.clientLeft;
        y += outer.top + frame.clientTop;
      }
      framed = w !== w.top;
      const view = framed ? { scale: 1, offsetLeft: 0, offsetTop: 0 } : top.visualViewport;
      const size = w.devicePixelRatio * view.scale;
      return [(x - view.offsetLeft) * size, (y - view.offsetTop) * size, box.width * size,
              box.height * size].map(Math.round);
    } catch { return null; }
  };
  // The pixels of the window to each of the page, for Sill to place a frame.
  const sendPlaced = (...lines) => (framed ? send('inside', devicePixelRatio, ...lines) : send(...lines));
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
    sendPlaced(kind, ++turn, ...at, ...rest);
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
  // What the page says a field is for, also after Sill told the engine to leave it.
  const hushed = new WeakMap();
  const hintOf = (e) => hushed.get(e) ?? (e.getAttribute('autocomplete') || '').toLowerCase();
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
      const named = isText(e) && (/username|email/.test(hintOf(e)) ||
          (e.type === 'email' && hintOf(e) !== 'off'));
      return named ? { user: e, secrets, news: [], current: null, at: e } : null;
    }
    const before = all.slice(0, all.indexOf(secrets[0])).filter(isText);
    const user = before.find((f) => /username/.test(hintOf(f))) || before[before.length - 1] || null;
    if (e !== user && !secrets.includes(e)) return null;
    const made = secrets.filter((f) => f.autocomplete === 'new-password');
    // Without a hint: the same one twice, after the current one when there are three.
    const news = made.length > 0 ? made
        : secrets.length === 2 ? secrets : secrets.length === 3 ? secrets.slice(1) : [];
    const current = secrets.find((f) => !news.includes(f)) || null;
    return { user, secrets, news, current, at: e };
  };
  let offered = null, entered = '';
  // Where Sill keeps passwords for the site: the field of the user asks the engine for none of its
  // own suggestions, so that only Sill's are there. Before the engine hears of the press.
  let quiet = false;
  const hush = (e) => {
    if (!quiet || !isText(e) || hushed.has(e) || e.autocomplete === 'off') return;
    const login = loginAt(e);
    if (login?.user !== e) return;
    hushed.set(e, hintOf(e));
    e.setAttribute('autocomplete', 'off');
  };
  addEventListener('pointerdown', (event) => { if (event.isTrusted) hush(first(event)); }, true);
  addEventListener('focusin', (event) => { if (event.isTrusted) hush(first(event)); }, true);
  // Addresses and cards: what a field is for, said by the page, or told by its name. Never the code
  // of a card.
  const addressKinds = ['name', 'given-name', 'family-name', 'email', 'tel', 'street-address',
    'address-line1', 'address-line2', 'address-level1', 'address-level2', 'postal-code', 'country',
    'country-name'];
  const cardKinds = ['cc-name', 'cc-number', 'cc-exp', 'cc-exp-month', 'cc-exp-year'];
  const guesses = [
    ['cc-exp-month', /card.?exp.*month|cc.?exp.*month|card.?month/],
    ['cc-exp-year', /card.?exp.*year|cc.?exp.*year|card.?year/],
    ['cc-number', /card.?num|cc.?num|numero.?cart/], ['cc-exp', /card.?exp|cc.?exp|validade/],
    ['postal-code', /zip|postal|postcode|codigo.?postal|\bcep\b/], ['email', /e-?mail/],
    ['tel', /phone|\btel\b|telefone|telemovel/], ['address-level2', /\b(city|town|cidade|localidade)\b/],
    ['country-name', /\b(country|pais)\b/], ['street-address', /\b(street|address|morada|endereco)\b/],
    ['name', /\bfull.?name\b|^name$|^nome$/],
  ];
  const kindOf = (e) => {
    const select = e?.localName === 'select' && !e.multiple;
    if (!select && !isText(e) && !(e?.localName === 'input' && ['number', 'month'].includes(e.type))) return '';
    if (e.matches(':disabled') || !isSeen(e)) return '';
    const tokens = hintOf(e).trim().split(/\s+/);
    const told = tokens[tokens.length - 1];
    if (addressKinds.includes(told) || cardKinds.includes(told)) return told;
    if (told && told !== 'on') return '';
    if (e.type === 'email') return 'email';
    // In words: "shipCity" and "ship_city" are both "ship city".
    const names = [e.name || '', e.id || ''].map((n) =>
      n.replace(/([a-z])([A-Z])/g, '$1 $2').toLowerCase().replace(/[^a-z]+/g, ' ').trim());
    const other = /\b(ip|mac|wallet|web|url|bitcoin|search)\b/;
    return guesses.find(([, test]) => names.some((n) => test.test(n) && !other.test(n)))?.[0] || '';
  };
  // Where the user can see it: as large as a field is, in the page, not faint, nothing over it.
  const isInSight = (e) => {
    const box = e.getBoundingClientRect();
    if (box.width < 24 || box.height < 10) return false;
    let faint = 1;
    for (let p = e; p instanceof Element; p = p.parentElement || p.getRootNode().host) {
      faint *= Number(getComputedStyle(p).opacity);
    }
    const x = box.left + box.width / 2, y = box.top + box.height / 2;
    const wide = document.documentElement.scrollWidth, high = document.documentElement.scrollHeight;
    if (faint < 0.5 || x + scrollX < 0 || y + scrollY < 0 || x + scrollX > wide || y + scrollY > high) return false;
    if (x < 0 || y < 0 || x >= innerWidth || y >= innerHeight) return true;
    const over = e.getRootNode().elementFromPoint(x, y);
    return over === e || [...(e.labels || [])].some((l) => l.contains(over));
  };
  // A press of the user on the field itself, which the page did not move under it meanwhile.
  let pressed = null;
  const inside = (box, event) => event.clientX >= box.left && event.clientX < box.right &&
      event.clientY >= box.top && event.clientY < box.bottom;
  addEventListener('pointerdown', (event) => {
    if (!event.isTrusted) return;
    const e = first(event);
    const box = e?.getBoundingClientRect?.();
    pressed = box && inside(box, event) ? { e, at: String(place(e)) } : null;
  }, true);
  const isPressed = (e, event) => event.detail > 0 && pressed?.e === e &&
      pressed.at === String(place(e)) && inside(e.getBoundingClientRect(), event);
  // The fields of the same family near it. One that stands alone may be a search, or a newsletter.
  const formAt = (e) => {
    const kind = kindOf(e);
    if (!kind) return null;
    const card = cardKinds.includes(kind);
    const all = e.form ? [...e.form.elements]
        : [...(e.getRootNode().querySelectorAll?.('input, select') || [])];
    const fields = [];
    for (const f of all) {
      const k = kindOf(f);
      if (k && cardKinds.includes(k) === card) fields.push([k, f]);
    }
    return fields.length >= 2 ? { card, fields, at: e } : null;
  };
  let form = null;
  const offerForm = (e) => {
    if (target || e.localName === 'select' || !isInSight(e)) return false;
    const found = formAt(e);
    const at = found && place(e);
    if (!at || at[2] < 1 || at[3] < 1) return false;
    form = found;
    where = at.join();
    sendPlaced(found.card ? 'card' : 'address', ++turn, ...at, self.origin);
    return true;
  };
  const offer = (e, event) => {
    if (!isPressed(e, event)) return;
    const login = loginAt(e);
    if (!(login?.secrets.length > 0) && offerForm(e)) return;
    if (!login || target) return;
    const at = place(e);
    if (!at || at[2] < 1 || at[3] < 1) return;
    offered = login;
    where = at.join();
    sendPlaced('login', ++turn, ...at, self.origin, login.news.includes(e) ? 'new' : '');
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
    offer(e, event);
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
    if (offered || form) send('close');
    offered = null;
    form = null;
  }, true);
  addEventListener('keydown', (event) => {
    if (event.isTrusted && event.key === 'Enter') note(first(event));
  }, true);
  const away = () => { if (target && String(place(target)) !== where) send('close'); };
  addEventListener('scroll', away, true);
  addEventListener('resize', away);
  addEventListener('pagehide', () => {
    if (target || offered || form) send('close');
    offered = null;
    form = null;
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
    quiet() {
      quiet = true;
      hush(document.activeElement);
    },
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
    fillForm(of, values) {
      if (of !== turn || !form) return;
      const { fields, at } = form;
      form = null;
      const name = values.name || '';
      const space = name.lastIndexOf(' ');
      const [month, year] = (values['cc-exp'] || '').split('/');
      const all = {
        ...values,
        'given-name': space > 0 ? name.slice(0, space) : name,
        'family-name': space > 0 ? name.slice(space + 1) : '',
        'address-line1': values['street-address'],
        'country': values['country-name'],
        'cc-exp-month': month,
        'cc-exp-year': year && '20' + year,
      };
      for (const [kind, e] of fields) {
        let value = all[kind];
        // As it was found: still there, seen and of the same kind.
        if (!value || !e.isConnected || kindOf(e) !== kind || !isInSight(e)) continue;
        // What the user wrote stays, but for the field that was pressed.
        if (e !== at && (e.localName === 'select' ? e.selectedIndex > 0 : e.value)) continue;
        if (e.type === 'number' && !/^\d+$/.test(value)) continue;
        if (e.localName === 'select') {
          const same = (a) => a.trim().toLowerCase() === value.toLowerCase() ||
              (/^\d+$/.test(a.trim()) && /^\d+$/.test(value) &&
               (Number(a) === Number(value) || (kind === 'cc-exp-year' && Number(a) === Number(year))));
          const option = [...e.options].find((o) => same(o.value) || same(o.text));
          if (!option || option.selected) continue;
          e.selectedIndex = option.index;
        } else {
          if (kind === 'cc-exp-year' && e.maxLength === 2) value = year;
          if (kind === 'cc-exp' && e.type === 'month') value = '20' + year + '-' + month;
          // One made for two letters, say, does not hold a name.
          if (e.maxLength > 0 && value.length > e.maxLength) continue;
          if (e.value === value) continue;
          e.value = value;
        }
        tell(e, 'input');
        tell(e, 'change');
      }
      at.focus({ preventScroll: true });
    },
    // What comes next. Nothing when it is asked for again.
    next() {
      if (told) told('');
      told = null;
      if (waiting.length > 0) return Promise.resolve(waiting.shift());
      return new Promise((resolve) => { told = resolve; });
    },
  };
  // Told first, so that Sill may say whether it keeps passwords for it.
  send('here', self.origin);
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
  Subscribe(L"Page.frameNavigated", [this](const std::wstring& session, const std::wstring& json) {
    Enter(session, JsonStringValue(json, L"id"));
  });
  // Frames of other sites run apart, each with a session of its own that this follows.
  Subscribe(
      L"Target.attachedToTarget", [this](const std::wstring& session, const std::wstring& json) {
        const std::wstring child = JsonStringValue(json, L"sessionId");
        if (child.empty() || JsonStringValue(json, L"type") != L"iframe") return;
        frames_[child] = {.parent = session, .frame = JsonStringValue(json, L"targetId")};
        Attach(child);
        Call(child, L"Page.getFrameTree", L"{}", [this, child](bool ok, const std::wstring& tree) {
          if (ok) Enter(child, JsonStringValue(tree, L"id"));
        });
      });
  Subscribe(L"Target.detachedFromTarget", [this](const std::wstring&, const std::wstring& json) {
    const std::wstring child = JsonStringValue(json, L"sessionId");
    frames_.erase(child);
    std::erase_if(contexts_, [&](const auto& one) {
      if (one.second.session != child) return false;
      if (one.first == open_) callbacks_.on_close();
      return true;
    });
  });
  Install();
}

PagePickers::~PagePickers() {
  for (auto& [receiver, token] : receivers_) receiver->remove_DevToolsProtocolEventReceived(token);
}

void PagePickers::Subscribe(const wchar_t* event, Handler handler) {
  Receiver receiver;
  EventRegistrationToken token{};
  if (FAILED(view_->GetDevToolsProtocolEventReceiver(event, receiver.Out()))) return;
  receiver->add_DevToolsProtocolEventReceived(
      SILL_CALLBACK(DevToolsProtocolEventReceivedEventHandler,
                    [alive = std::weak_ptr<int>(alive_), handler = std::move(handler)](
                        ICoreWebView2*, ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args) {
                      CoString json;
                      CoString session;
                      if (alive.expired() || FAILED(args->get_ParameterObjectAsJson(json.Out()))) {
                        return;
                      }
                      const auto args2 = SILL_AS(
                          ComPtr<ICoreWebView2DevToolsProtocolEventReceivedEventArgs>::Share(args),
                          ICoreWebView2DevToolsProtocolEventReceivedEventArgs2);
                      if (args2) args2->get_SessionId(session.Out());
                      handler(session.c_str() ? session.c_str() : L"", json.c_str());
                    })
          .get(),
      &token);
  receivers_.emplace_back(std::move(receiver), token);
}

void PagePickers::Call(const std::wstring& session, const wchar_t* method,
                       const std::wstring& params, Done done) {
  auto handler = SILL_CALLBACK(
      CallDevToolsProtocolMethodCompletedHandler,
      [alive = std::weak_ptr<int>(alive_), done = std::move(done)](HRESULT status, LPCWSTR json) {
        if (alive.expired() || !done) return;
        done(SUCCEEDED(status) && json, json ? json : L"");
      });
  if (session.empty()) {
    view_->CallDevToolsProtocolMethod(method, params.c_str(), handler.get());
  } else if (const auto view11 = SILL_AS(view_, ICoreWebView2_11)) {
    view11->CallDevToolsProtocolMethodForSession(session.c_str(), method, params.c_str(),
                                                 handler.get());
  }
}

void PagePickers::Attach(const std::wstring& session) {
  Call(session, L"Page.enable", L"{}", nullptr);
  Call(session, L"Target.setAutoAttach",
       L"{\"autoAttach\":true,\"waitForDebuggerOnStart\":false,\"flatten\":true}", nullptr);
}

void PagePickers::Install() { Attach(L""); }

void PagePickers::Enter(const std::wstring& session, const std::wstring& frame) {
  // A world of its own in the frame. Asking for what happens in it needs nothing that the page
  // could notice, which being told would.
  if (frame.empty()) return;
  Call(session, L"Page.createIsolatedWorld",
       L"{\"frameId\":" + ToJsonString(frame) + L",\"worldName\":\"sill\"}",
       [this, session](bool ok, const std::wstring& json) {
         const long long id = ok ? JsonNumberValue(json, L"executionContextId") : -1;
         if (id < 0) return;
         const long long key = ++next_;
         contexts_[key] = {.session = session, .id = id};
         Listen(key, kScript);
       });
}

void PagePickers::Listen(long long key, const std::wstring& expression) {
  const auto it = contexts_.find(key);
  if (it == contexts_.end()) return;
  Call(it->second.session, L"Runtime.evaluate",
       L"{\"expression\":" + ToJsonString(expression) +
           L",\"silent\":true,\"awaitPromise\":true,\"returnByValue\":true,\"contextId\":" +
           std::to_wstring(it->second.id) + L"}",
       [this, key](bool ok, const std::wstring& json) {
         if (!ok) {
           contexts_.erase(key);  // the document is gone
           if (key == open_) callbacks_.on_close();
           return;
         }
         const std::wstring lines = JsonStringValue(json, L"value");
         if (lines.empty()) return;
         if (lines.size() <= kMaxMessage) OnMessage(key, lines);
         Listen(key, L"sill.next()");
       });
}

void PagePickers::Place(const std::wstring& session, double ratio,
                        std::function<void(bool ok, int x, int y)> done) {
  if (session.empty()) return done(true, 0, 0);
  const auto it = frames_.find(session);
  if (it == frames_.end()) return done(false, 0, 0);
  const Frame frame = it->second;
  // The element of the frame in the document that holds it, and where its content starts there.
  Call(frame.parent, L"DOM.getFrameOwner", L"{\"frameId\":" + ToJsonString(frame.frame) + L"}",
       [this, frame, ratio, done](bool ok, const std::wstring& json) {
         const long long node = ok ? JsonNumberValue(json, L"backendNodeId") : -1;
         if (node < 0) return done(false, 0, 0);
         Call(frame.parent, L"DOM.getBoxModel",
              L"{\"backendNodeId\":" + std::to_wstring(node) + L"}",
              [this, frame, ratio, done](bool found, const std::wstring& model) {
                const size_t at = model.find(L"\"content\":[");
                if (!found || at == std::wstring::npos) return done(false, 0, 0);
                wchar_t* end = nullptr;
                const double left = std::wcstod(model.c_str() + at + 11, &end);
                const double top = std::wcstod(end + 1, nullptr);
                Place(frame.parent, ratio, [=](bool outer, int x, int y) {
                  done(outer, x + static_cast<int>(std::lround(left * ratio)),
                       y + static_cast<int>(std::lround(top * ratio)));
                });
              });
       });
}

void PagePickers::OnMessage(long long key, const std::wstring& lines) {
  if (lines == L"close") {
    callbacks_.on_close();
  } else if (lines.starts_with(L"here\n")) {
    if (callbacks_.on_here) callbacks_.on_here(key, lines.substr(5));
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
  } else if (lines.starts_with(L"inside\n")) {
    // In a frame of another site: where it is in the window is asked of the one that holds it.
    std::wstring_view rest = std::wstring_view(lines).substr(7);
    const size_t end = rest.find(L'\n');
    const double ratio = std::wcstod(std::wstring(rest.substr(0, end)).c_str(), nullptr);
    if (end == std::wstring_view::npos || !(ratio > 0)) return;
    auto request = ParsePick(rest.substr(end + 1));
    const auto it = contexts_.find(key);
    if (!request || it == contexts_.end() || it->second.session.empty()) return;
    Place(it->second.session, ratio,
          [this, key, request = *request](bool ok, int x, int y) mutable {
            if (!ok || !contexts_.contains(key)) return;
            request.x += x;
            request.y += y;
            open_ = key;
            callbacks_.on_open(key, std::move(request));
          });
  } else if (auto request = ParsePick(lines)) {
    open_ = key;
    callbacks_.on_open(key, std::move(*request));
  }
}

void PagePickers::Run(long long key, const std::wstring& call) { Evaluate(key, L"sill." + call); }

void PagePickers::Evaluate(long long key, const std::wstring& expression) {
  const auto it = contexts_.find(key);
  if (it == contexts_.end()) return;
  Call(it->second.session, L"Runtime.evaluate",
       L"{\"expression\":" + ToJsonString(expression) +
           L",\"silent\":true,\"userGesture\":true,\"contextId\":" +
           std::to_wstring(it->second.id) + L"}",
       [this, key](bool ok, const std::wstring&) {
         if (!ok) contexts_.erase(key);
       });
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

void PagePickers::FillForm(long long context, int turn, const std::wstring& origin,
                           const std::wstring& values) {
  Evaluate(context, L"location.origin===" + ToJsonString(origin) + L"&&self.origin===" +
                        ToJsonString(origin) + L"&&self.sill&&sill.fillForm(" +
                        std::to_wstring(turn) + L',' + values + L")");
}

void PagePickers::Closed(long long context, int turn) {
  Run(context, L"closed(" + std::to_wstring(turn) + L")");
}

void PagePickers::Quiet(long long context) { Run(context, L"quiet()"); }

void PagePickers::KeepKeys(bool keep) {
  std::vector<long long> keys;
  for (const auto& [key, context] : contexts_) keys.push_back(key);
  for (const long long key : keys) Run(key, keep ? L"hold(true)" : L"hold(false)");
}

}  // namespace sill
