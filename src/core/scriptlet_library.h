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

  const kinds = {
    set(chain, text) {
      const found = constant(text ?? '');
      if (!found || !chain) return;
      const [value] = found;
      reach(window, chain, (owner, name) => {
        const current = owner[name];
        // Not over something of another kind, which the page must need for something else.
        if (current !== undefined && current !== null && value !== undefined && value !== null &&
            typeof current !== typeof value) return;
        define(owner, name, { enumerable: true, get: () => value, set: noop });
      });
    },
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
    fetch(text, body) {
      const test = request(text);
      const data = body === 'emptyObj' ? '{}' : body === 'emptyArr' ? '[]' : '';
      wrap(window, 'fetch', (target, self, args) => {
        const [what, options] = args;
        const details = what instanceof Request ? what : { url: String(what), method: 'GET', ...options };
        if (!test(details)) return Reflect.apply(target, self, args);
        const response = new Response(data, { status: 200, statusText: 'OK' });
        Object.defineProperty(response, 'url', { value: details.url });
        return Promise.resolve(response);
      });
    },
    xhr(text) {
      const test = request(text);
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
        const text = self.responseType === '' || self.responseType === 'text' ? '' : null;
        const values = [4, 200, 'OK', text, '', details.url];
        fields.forEach((name, i) => Object.defineProperty(self, name, { configurable: true, value: values[i] }));
        setTimeout(() => {
          for (const name of ['readystatechange', 'load', 'loadend']) self.dispatchEvent(new Event(name));
        }, 1);
      });
    },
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
