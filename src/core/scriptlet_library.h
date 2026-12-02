// What runs in the page for the script filters. It reads `calls`, a list of [name, ...arguments].
#pragma once

namespace sill {

inline constexpr char kScriptletLibrary[] = R"js(
  const noop = () => {};
  // Text, or /expression/flags. Empty matches everything, and a leading '!' turns the answer around.
  const matcher = (text) => {
    if (text === undefined || text === '' || text === "''") return () => true;
    const not = text[0] === '!';
    if (not) text = text.slice(1);
    const parts = /^\/(.+)\/([a-z]*)$/.exec(text);
    let test = (s) => s.includes(text);
    if (parts) {
      try {
        const expression = new RegExp(parts[1], parts[2].replace('g', ''));
        test = (s) => expression.test(s);
      } catch { return () => false; }
    }
    return not ? (s) => !test(s) : test;
  };
  // A whole name, or /expression/.
  const named = (text) => (text && !/^!?\/.+\/[a-z]*$/.test(text) ? (s) => s === text : matcher(text));
  const textOf = (f) => {
    try { return typeof f === 'function' ? Function.prototype.toString.call(f) : String(f?.handleEvent || f); }
    catch { return ''; }
  };
  const wrap = (owner, name, apply) => {
    if (typeof owner?.[name] === 'function') owner[name] = new Proxy(owner[name], { apply });
  };
  // An error of our own, which the page does not get to see.
  const token = Math.random().toString(36).slice(2);
  const abort = () => { throw new ReferenceError(token); };
  let quiet = false;
  const silence = () => {
    if (quiet) return;
    quiet = true;
    addEventListener('error', (e) => {
      if (e.message?.includes(token)) { e.stopImmediatePropagation(); e.preventDefault(); }
    }, true);
  };
  // Calls act(owner, name) on the last part of "a.b.c", as soon as what holds it exists.
  const reach = (owner, chain, act) => {
    const dot = chain.indexOf('.');
    if (dot < 0) return act(owner, chain);
    const name = chain.slice(0, dot);
    const rest = chain.slice(dot + 1);
    const isObject = (x) => x !== null && (typeof x === 'object' || typeof x === 'function');
    if (isObject(owner[name])) return reach(owner[name], rest, act);
    const old = Object.getOwnPropertyDescriptor(owner, name);
    if (old && !old.configurable) return;
    let value = owner[name];
    Object.defineProperty(owner, name, {
      configurable: true,
      enumerable: true,
      get: () => (old?.get ? old.get.call(owner) : value),
      set: (next) => {
        if (old?.set) old.set.call(owner, next);
        value = next;
        if (isObject(next)) try { reach(next, rest, act); } catch {}
      },
    });
  };
  const define = (owner, name, descriptor) => {
    const old = Object.getOwnPropertyDescriptor(owner, name);
    if (old && !old.configurable) return;
    Object.defineProperty(owner, name, { configurable: true, ...descriptor });
  };
  const constants = {
    'false': false, 'true': true, 'null': null, 'undefined': undefined, "''": '', '': '',
    noopFunc: () => {}, trueFunc: () => true, falseFunc: () => false,
    throwFunc: () => { throw ''; }, noopPromiseResolve: () => Promise.resolve(new Response()),
    noopPromiseReject: () => Promise.reject(), yes: 'yes', no: 'no', on: 'on', off: 'off',
    interactive: 'interactive',
  };
  const constant = (text) => {
    if (Object.hasOwn(constants, text)) return [constants[text]];
    if (text === '{}' || text === 'emptyObj') return [{}];
    if (text === '[]' || text === 'emptyArr') return [[]];
    return /^-?\d{1,5}$/.test(text) ? [Number(text)] : null;
  };
  const request = (text) => {
    const wanted = (text || '').split(/\s+/).filter(Boolean).map((part) => {
      const pair = /^(url|method|mode|credentials):(.+)$/.exec(part);
      return pair ? [pair[1], matcher(pair[2])] : ['url', matcher(part)];
    });
    return (details) => wanted.every(([name, test]) => test(String(details[name] ?? '')));
  };
  const fetchDetails = ([what, options]) =>
      what instanceof Request ? what : { url: String(what), method: 'GET', ...options };
  // "''" is an empty text that was written in quotes.
  const plain = (text) => (text === undefined || text === "''" ? '' : text);
  // What follows the arguments: pairs of a name and a value, numbers read as such.
  const extras = (list) => {
    const out = {};
    for (let i = 0; i + 1 < list.length; i += 2) {
      out[list[i]] = /^\d+$/.test(list[i + 1]) ? Number(list[i + 1]) : list[i + 1];
    }
    return out;
  };
  const escape = (text) => text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  // A list writes an expression between slashes, with only its own flags after them. Anything else
  // is text to find, with the flags given here; `whole` for a whole name. Nothing, or an expression
  // that does not compile, finds everything.
  const expression = (text, flags, whole) => {
    const written = /^\/(.+)\/([gimsu]*)$/.exec(text);
    let source = written ? written[1] : escape(text);
    if (!written && whole && text !== '') source = '^' + source + '$';
    try {
      return new RegExp(source, written ? written[2] : flags);
    } catch {
      return new RegExp('');
    }
  };
  // The whole text, for "*".
  const everything = '/^[\\s\\S]*$/';
  const tests = (re, text) => { re.lastIndex = 0; return re.test(text); };
  // Runs `act` once the document is as far as `when`: loading, interactive (or end) or complete.
  const runAt = (act, when) => {
    const order = { loading: 1, interactive: 2, end: 2, idle: 3, complete: 3 };
    const wanted = order[when] ?? 3;
    const now = () => order[document.readyState] ?? 1;
    if (now() >= wanted) return void act();
    const check = () => {
      if (now() < wanted) return;
      document.removeEventListener('readystatechange', check, true);
      act();
    };
    document.addEventListener('readystatechange', check, true);
  };
  // Any value: also json:TEXT, or {"value": ...}; `as` makes it a function or a promise.
  const anyValue = (text, options) => {
    let found = constant(text ?? '');
    if (!found) {
      try {
        if (text.startsWith('json:')) found = [JSON.parse(text.slice(5))];
        else if (text.startsWith('{') && text.endsWith('}')) found = [JSON.parse(text).value];
      } catch { return null; }
    }
    if (!found) return null;
    const [value] = found;
    if (options.as === 'function') return [() => value];
    if (options.as === 'callback') return [() => () => value];
    if (options.as === 'resolved') return [Promise.resolve(value)];
    if (options.as === 'rejected') {
      const rejected = Promise.reject(value);
      rejected.catch(noop);
      return [rejected];
    }
    return found;
  };
  // The text a stopped request answers with. Any text only from a trusted list.
  const answer = (body, trusted) => {
    body = plain(body);
    if (body === '' || body === 'emptyStr') return '';
    if (body === 'emptyObj') return '{}';
    if (body === 'emptyArr') return '[]';
    const length = /^length:(\d+)(?:-(\d+))?$/.exec(body);
    if (length) {
      const low = Number(length[1]);
      const high = length[2] ? Number(length[2]) : low;
      const size = Math.min(low + Math.floor(Math.random() * (high - low + 1)), 1 << 20);
      let text = '';
      while (text.length < size) text += Math.random().toString(36).slice(2);
      return text.slice(0, size);
    }
    return trusted ? body : '';
  };
  const cookie = (name) => {
    for (const part of document.cookie.split(';')) {
      const equals = part.indexOf('=');
      const key = (equals < 0 ? part : part.slice(0, equals)).trim();
      if (key === name) return equals < 0 ? '' : part.slice(equals + 1).trim();
    }
  };
  const dates = (text, now) => text.replaceAll('$now$', String(now.getTime()))
      .replaceAll('$currentDate$', now.toUTCString()).replaceAll('$currentISODate$', now.toISOString());
  const storage = (which, key, value, options) => {
    if (!key) return;
    value = plain(value);
    if (value === 'emptyArr') value = '[]';
    if (value === 'emptyObj') value = '{}';
    value = dates(value, new Date());
    let changed = false;
    try {
      const store = window[which];
      if (value === '$remove$') {
        const name = expression(key, undefined, true);
        const keys = [];
        for (let i = 0; i < store.length; i++) if (tests(name, store.key(i))) keys.push(store.key(i));
        for (const k of keys) store.removeItem(k);
        changed = keys.length > 0;
      } else if (store.getItem(key) !== value) {
        store.setItem(key, value);
        changed = true;
      }
    } catch {}
    if (changed && typeof options.reload === 'number') setTimeout(() => location.reload(), options.reload);
  };
  // The first element of a selector; ">>>" goes into a shadow root.
  const lookup = (selector) => {
    let roots = [document];
    const parts = selector.split('>>>').map((s) => s.trim());
    for (let i = 0; i < parts.length; i++) {
      const found = [];
      for (const root of roots) {
        try { found.push(...root.querySelectorAll(parts[i])); } catch { return null; }
      }
      if (i === parts.length - 1) return found[0] ?? null;
      roots = found.map((e) => e.shadowRoot).filter(Boolean);
    }
    return null;
  };
  const waitFor = (selector, deadline) => new Promise((done) => {
    const look = () => lookup(selector);
    const first = look();
    if (first) return done(first);
    const observer = new MutationObserver(() => {
      const found = look();
      if (found) { finish(); done(found); }
    });
    const timer = setTimeout(() => { finish(); done(null); }, Math.max(0, deadline - Date.now()));
    const finish = () => { observer.disconnect(); clearTimeout(timer); };
    observer.observe(document, { childList: true, subtree: true, attributes: true });
  });

  const setTo = (chain, found) => {
    if (!found || !chain) return;
    const [value] = found;
    reach(window, chain, (owner, name) => {
      const current = owner[name];
      // Not over something of another kind, which the page must need for something else.
      if (current !== undefined && current !== null && value !== undefined && value !== null &&
          typeof current !== typeof value) return;
      define(owner, name, { enumerable: true, get: () => value, set: noop });
    });
  };

  const kinds = {
    set(chain, text) { setTo(chain, constant(text ?? '')); },
    tset(chain, text, ...rest) { setTo(chain, anyValue(text, extras(rest))); },
    aopr(chain) {
      silence();
      reach(window, chain, (owner, name) => define(owner, name, { get: abort, set: noop }));
    },
    aopw(chain) {
      silence();
      reach(window, chain, (owner, name) => {
        const value = owner[name];
        define(owner, name, { get: () => value, set: abort });
      });
    },
    acs(chain, needle, context) {
      silence();
      const test = matcher(needle);
      const source = context ? matcher(context) : null;
      const check = () => {
        const script = document.currentScript;
        if (!(script instanceof HTMLScriptElement)) return;
        if (source ? !source(script.src) : script.src !== '') return;
        if (test(script.textContent)) abort();
      };
      reach(window, chain, (owner, name) => {
        const old = Object.getOwnPropertyDescriptor(owner, name);
        if (old && !old.configurable) return;
        let value = owner[name];
        Object.defineProperty(owner, name, {
          configurable: true,
          enumerable: old?.enumerable ?? true,
          get() { check(); return old?.get ? old.get.call(this) : value; },
          set(next) { check(); if (old?.set) old.set.call(this, next); else value = next; },
        });
      });
    },
    open(pattern) {
      // The old form has a flag first: "0" opens only what matches, "1" the rest.
      let test = matcher(pattern);
      if (pattern === '0' || pattern === '1') {
        const inner = matcher(arguments[1]);
        test = pattern === '1' ? inner : (s) => !inner(s);
      }
      wrap(window, 'open', (target, self, args) =>
          test(args.join(' ')) ? null : Reflect.apply(target, self, args));
    },
    text(node, pattern) {
      if (!node || !pattern) return;
      const name = named(node);
      const test = matcher(pattern);
      const look = (n) => {
        if ((n.nodeType === 1 || n.nodeType === 3) && name(n.nodeName.toLowerCase()) &&
            n.textContent && test(n.textContent)) {
          n.textContent = '';
        }
      };
      new MutationObserver((records) => {
        for (const record of records) {
          for (const n of record.addedNodes) look(n);
          if (record.target.nodeType === 1) look(record.target);
        }
      }).observe(document, { childList: true, subtree: true });
    },
    timeout(needle, delay) { timer('setTimeout', needle, delay); },
    interval(needle, delay) { timer('setInterval', needle, delay); },
    listener(type, needle) {
      const wanted = named(type);
      const test = matcher(needle);
      wrap(EventTarget.prototype, 'addEventListener', (target, self, args) => {
        if (args.length > 1 && wanted(String(args[0])) && test(textOf(args[1]))) return;
        return Reflect.apply(target, self, args);
      });
    },
    fetch(text, body) { stopFetch(text, body, false); },
    tfetch(text, body) { stopFetch(text, body, true); },
    xhr(text, body) { stopXhr(text, body, false); },
    txhr(text, body) { stopXhr(text, body, true); },
    rpnt(node, pattern, replacement, ...rest) {
      if (!node) return;
      const options = extras(rest);
      const name = expression(node, 'i', true);
      pattern = plain(pattern);
      const find = expression(pattern, 'gms');
      const by = plain(replacement);
      const only = options.includes || options.condition;
      const when = only ? expression(String(only), 'ms') : null;
      const unless = options.excludes ? expression(String(options.excludes), 'ms') : null;
      // How many changes are left: sedCount, or no end.
      let left = typeof options.sedCount === 'number' ? options.sedCount : Infinity;
      // A page that only takes trusted script text gets it through a policy of our own, made when the
      // first script is changed. Where none can be made, scripts are left as they are.
      let policy = null;
      const scriptText = (text) => {
        if (policy === null) {
          policy = { createScript: (s) => s };
          try {
            if (window.trustedTypes?.getPropertyType?.('script', 'textContent') === 'TrustedScript') {
              policy = trustedTypes.createPolicy(token, policy);
            }
          } catch {}
        }
        return policy.createScript(text);
      };
      const change = (n) => {
        const before = n.textContent;
        if ((when && !tests(when, before)) || (unless && tests(unless, before))) return;
        if (!tests(find, before)) return;
        find.lastIndex = 0;
        const after = pattern === '' ? by : before.replace(find, by);
        try {
          n.textContent = n.nodeName === 'SCRIPT' ? scriptText(after) : after;
          left -= 1;
        } catch {}
      };
      const look = (n) => {
        if (left <= 0) return;
        if (tests(name, n.nodeName)) change(n);
        else if (n.nodeName === 'TEMPLATE') walk(n.content);
      };
      const walk = (root) => {
        const walker = document.createTreeWalker(root, NodeFilter.SHOW_ELEMENT | NodeFilter.SHOW_TEXT);
        for (let n = walker.nextNode(); n && left > 0; n = walker.nextNode()) {
          if (n !== document.currentScript) look(n);
        }
      };
      if (document.documentElement) walk(document.documentElement);
      // Then what the parser and the page add: until the document is read, or for good with "stay".
      let observer = null;
      const finish = () => {
        if (!observer) return;
        const records = observer.takeRecords();
        observer.disconnect();
        observer = null;
        for (const record of records) record.addedNodes.forEach(look);
      };
      if (left <= 0) return;
      observer = new MutationObserver((records) => {
        for (const record of records) record.addedNodes.forEach(look);
        if (left <= 0) finish();
      });
      observer.observe(document, { childList: true, subtree: true });
      if (!options.stay) {
        runAt(() => (options.quitAfter > 0 ? setTimeout(finish, options.quitAfter) : finish()), 'interactive');
      }
    },
    targ(chain, position, text, ...rest) {
      if (!chain || position === undefined || position === '') return;
      const options = extras(rest);
      text = text ?? '';
      let replace;
      if (text.startsWith('repl:/')) {
        // repl:/expression/replacement/flags
        const parts = /^repl:\/((?:\\.|[^\\/])+)\/((?:\\.|[^\\/])*)\/([gimsu]*)$/.exec(text);
        if (!parts) return;
        let re;
        try { re = new RegExp(parts[1], parts[3]); } catch { return; }
        replace = (arg) => `${arg}`.replace(re, parts[2].replace(/\\\//g, '/'));
      } else if (text.startsWith('add:')) {
        const delta = parseFloat(text.slice(4));
        if (Number.isNaN(delta)) return;
        replace = (arg) => Number(arg) + delta;
      } else {
        const found = anyValue(text, options);
        if (!found) return;
        replace = () => found[0];
      }
      const condition = options.condition === undefined ? null : expression(String(options.condition));
      const offset = parseInt(position, 10) || 0;
      reach(window, chain, (owner, name) => wrap(owner, name, (target, self, args) => {
        if (position === 'this') {
          if (!condition || tests(condition, self)) self = replace(self);
          return Reflect.apply(target, self, args);
        }
        const at = offset >= 0 ? offset : args.length + offset;
        if (at >= 0 && at < args.length && (!condition || tests(condition, args[at]))) {
          args = [...args];
          args[at] = replace(args[at]);
        }
        return Reflect.apply(target, self, args);
      }));
    },
    tcookie(name, value, offset, path, ...rest) {
      if (!name) return;
      const options = extras(rest);
      const now = new Date();
      value = dates(plain(value), now);
      offset = plain(offset);
      let expires = '';
      if (offset !== '') {
        if (offset === '1day') now.setDate(now.getDate() + 1);
        else if (offset === '1year') now.setFullYear(now.getFullYear() + 1);
        else if (/^\d+$/.test(offset)) now.setSeconds(now.getSeconds() + Number(offset));
        else return;
        expires = now.toUTCString();
      }
      if (/[^ -:<-[\]-~]/.test(value)) value = encodeURIComponent(value);
      const before = cookie(name);
      if (before !== undefined && options.dontOverwrite) return;
      if (before === value && options.reload) return;
      path = plain(path);
      if (path === '') path = '/';
      else if (path === 'none') path = '';
      if (path !== '' && path !== '/') return;
      let text = `${name}=${value}`;
      if (expires) text += `; expires=${expires}`;
      if (path) text += '; path=/';
      let domain = options.domain;
      if (typeof domain === 'string' && /^\/.+\/$/.test(domain)) {
        try { domain = new RegExp(domain.slice(1, -1)).exec(location.hostname)?.[0]; } catch { return; }
      }
      if (domain) text += `; domain=${domain}`;
      // Secure only where the page is: elsewhere the engine would refuse the cookie.
      if (location.protocol === 'https:') text += '; Secure';
      try { document.cookie = text; } catch {}
      if (options.reload && cookie(name) === value) location.reload();
    },
    tlocal(key, value, ...rest) { storage('localStorage', key, value, extras(rest)); },
    tsession(key, value, ...rest) { storage('sessionStorage', key, value, extras(rest)); },
    attr(selector, name, value, ...rest) {
      if (!selector || !name) return;
      const options = extras(rest);
      value = plain(value);
      const apply = () => {
        let found;
        try { found = document.querySelectorAll(selector); } catch { return false; }
        for (const e of found) {
          if (e.getAttribute(name) === value) continue;
          // Not a handler the element knows, which would run text as script.
          if (value !== '' && /^on/i.test(name) && name.toLowerCase() in e) continue;
          e.setAttribute(name, value);
        }
        return true;
      };
      runAt(() => {
        if (!apply() || !document.documentElement) return;
        let frame = 0;
        new MutationObserver((records) => {
          if (frame || !records.some((r) => [...r.addedNodes].some((n) => n.nodeType === 1))) return;
          frame = requestAnimationFrame(() => { frame = 0; apply(); });
        }).observe(document.documentElement, { childList: true, subtree: true });
      }, options.runAt || 'idle');
    },
    click(selectors, conditions, delay) {
      selectors = plain(selectors);
      conditions = plain(conditions);
      delay = plain(delay);
      // cookie:name=value, localStorage:name=value, or /expression/; '!' before turns it around.
      for (const condition of conditions ? conditions.split(',') : []) {
        const colon = condition.indexOf(':');
        let type = (colon < 0 ? condition : condition.slice(0, colon)).trim();
        const not = type.startsWith('!');
        if (not) type = type.slice(1);
        const what = colon < 0 ? '' : condition.slice(colon + 1).trim();
        if (!what || (type !== 'cookie' && type !== 'localStorage')) continue;
        const parts = /^\/(.+)\/(i?)$/.exec(what);
        const equals = what.indexOf('=');
        let re;
        try {
          re = parts ? new RegExp(parts[1], parts[2] || undefined)
                     : new RegExp(`^${escape(equals < 0 ? what : what.slice(0, equals).trim())}=` +
                                  escape(equals < 0 ? '' : what.slice(equals + 1).trim()));
        } catch { return; }
        let pairs = [];
        if (type === 'cookie') {
          pairs = document.cookie.split(';').map((s) => s.trim()).filter(Boolean);
        } else {
          try {
            for (let i = 0; i < localStorage.length; i++) {
              pairs.push(`${localStorage.key(i)}=${localStorage.getItem(localStorage.key(i))}`);
            }
          } catch {}
        }
        if (pairs.some((p) => re.test(p)) === not) return;
      }
      // Selectors and waits in milliseconds, between commas, or between the ';' or '|' it starts with.
      // Two selectors in a row have `delay` between them, as has a lone one. A wait at the end is how
      // long to look for them in all, 11 s when there is none.
      const split = /^[;|]/.test(selectors) ? selectors.slice(1).split(selectors[0]) : selectors.split(',');
      const pause = parseInt(delay, 10) || 1;
      const steps = [];
      for (const text of split.map((s) => s.trim()).filter(Boolean)) {
        const step = /^\d+$/.test(text) ? Number(text) : text;
        if (typeof step === 'string' && typeof steps[steps.length - 1] === 'string') steps.push(pause);
        steps.push(step);
      }
      if (steps.length === 0) return;
      if (steps.length === 1 && delay !== '') steps.unshift(pause);
      const limit = typeof steps[steps.length - 1] === 'number' ? steps.pop() : 11000;
      const deadline = Date.now() + limit;
      (async () => {
        for (const step of steps) {
          if (typeof step === 'number') {
            await new Promise((done) => setTimeout(done, step));
            continue;
          }
          // Forms Sill does not know: stop there.
          if (step.startsWith('xpath:') || step.startsWith('when-visible:')) return;
          if (step.startsWith('!')) continue;
          const found = await waitFor(step, deadline);
          if (!found) return;
          found.click();
        }
      })();
    },
    rpfr(pattern, replacement, props, ...rest) {
      pattern = plain(pattern);
      if (pattern === '') return;
      const find = expression(pattern === '*' ? everything : pattern);
      const by = plain(replacement);
      const test = request(plain(props));
      const options = extras(rest);
      const only = options.includes ? expression(String(options.includes)) : null;
      wrap(window, 'fetch', (target, self, args) => {
        const pending = Reflect.apply(target, self, args);
        if (!test(fetchDetails(args))) return pending;
        return pending.then((original) => original.clone().text().then((before) => {
          if (only && !tests(only, before)) return original;
          find.lastIndex = 0;
          const after = before.replace(find, by);
          if (after === before) return original;
          const changed = new Response(after, {
            status: original.status, statusText: original.statusText, headers: original.headers,
          });
          for (const name of ['ok', 'redirected', 'type', 'url']) {
            Object.defineProperty(changed, name, { value: original[name] });
          }
          return changed;
        }).catch(() => original));
      });
    },
    rpxr(pattern, replacement, props, ...rest) {
      pattern = plain(pattern);
      if (pattern === '') return;
      const find = expression(pattern === '*' ? everything : pattern);
      const by = plain(replacement);
      const test = request(plain(props));
      const options = extras(rest);
      const only = options.includes ? expression(String(options.includes)) : null;
      const wanted = new WeakMap();
      const Original = XMLHttpRequest;
      window.XMLHttpRequest = class extends Original {
        open(method, url, ...more) {
          const details = { method: String(method), url: String(url) };
          if (test(details)) wanted.set(this, details);
          else wanted.delete(this);
          return super.open(method, url, ...more);
        }
        get response() {
          const inner = super.response;
          const details = wanted.get(this);
          if (!details || typeof inner !== 'string') return inner;
          // A response still loading grows: work again when it did.
          if (details.length !== inner.length) {
            details.length = inner.length;
            find.lastIndex = 0;
            details.text = only && !tests(only, inner) ? inner : inner.replace(find, by);
          }
          return details.text;
        }
        get responseText() {
          const response = this.response;
          return typeof response === 'string' ? response : super.responseText;
        }
      };
    },
  };
  const stopFetch = (text, body, trusted) => {
    const test = request(text);
    const data = answer(body, trusted);
    wrap(window, 'fetch', (target, self, args) => {
      const details = fetchDetails(args);
      if (!test(details)) return Reflect.apply(target, self, args);
      const response = new Response(data, { status: 200, statusText: 'OK' });
      Object.defineProperty(response, 'url', { value: details.url });
      return Promise.resolve(response);
    });
  };
  const stopXhr = (text, body, trusted) => {
    const test = request(text);
    const data = answer(body, trusted);
    const hidden = new WeakMap();
    const fields = ['readyState', 'status', 'statusText', 'response', 'responseText', 'responseURL'];
    wrap(XMLHttpRequest.prototype, 'open', (target, self, args) => {
      for (const name of fields) delete self[name];  // used before, for what was answered here
      hidden.set(self, { method: String(args[0]), url: String(args[1]) });
      return Reflect.apply(target, self, args);
    });
    wrap(XMLHttpRequest.prototype, 'send', (target, self, args) => {
      const details = hidden.get(self);
      if (!details || !test(details)) return Reflect.apply(target, self, args);
      const kind = self.responseType;
      let response = null;
      if (kind === '' || kind === 'text') response = data;
      else if (kind === 'json') try { response = JSON.parse(data); } catch {}
      const values = [4, 200, 'OK', response, typeof response === 'string' ? data : '', details.url];
      fields.forEach((name, i) => Object.defineProperty(self, name, { configurable: true, value: values[i] }));
      setTimeout(() => {
        for (const name of ['readystatechange', 'load', 'loadend']) self.dispatchEvent(new Event(name));
      }, 1);
    });
  };
  const timer = (name, needle, delay) => {
    const test = matcher(needle);
    const not = delay?.[0] === '!';
    const wanted = delay === undefined || delay === '' ? null : Number(not ? delay.slice(1) : delay);
    wrap(window, name, (target, self, args) => {
      const right = wanted === null || (Number(args[1]) === wanted) !== not;
      if (right && test(textOf(args[0]))) args = [noop, args[1]];
      return Reflect.apply(target, self, args);
    });
  };
  for (const [name, ...args] of calls) {
    try { kinds[name]?.(...args); } catch {}
  }
)js";

}  // namespace sill
