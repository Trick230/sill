// Scripts that stand in for blocked ones, for pages that do not go on without what those define.
#pragma once

namespace sill {

// The advertising part of video players. A request for ads is answered with a break that has none
// in it, so that the player goes on to its video.
inline constexpr char kImaStandIn[] = R"js((() => {
  const root = window.google = window.google || {};
  if (root.ima && root.ima.VERSION) return;
  const values = (text) => Object.fromEntries(text.trim().split(/\s+/).map((pair) => pair.split('=')));
  // Objects that answer any method asked of them, so that one not named here stops no player.
  const lenient = (object) => new Proxy(object, {
    get: (o, name) => (name in o || typeof name !== 'string' || name === 'then' ? o[name]
        : /^(is|has|can)[A-Z]/.test(name) ? () => false : /^set|^get/.test(name) ? () => undefined : undefined),
  });
  class Target {
    constructor() { this.heard = new Map(); }
    addEventListener(types, listener, options, scope) {
      for (const type of [].concat(types)) {
        const list = this.heard.get(type) || [];
        list.push([listener, scope && typeof scope === 'object' ? scope : undefined]);
        this.heard.set(type, list);
      }
    }
    removeEventListener(types, listener) {
      for (const type of [].concat(types)) {
        this.heard.set(type, (this.heard.get(type) || []).filter(([l]) => l !== listener));
      }
    }
    tell(type, event) {
      for (const [listener, scope] of [...(this.heard.get(type) || [])]) {
        try { typeof listener === 'function' ? listener.call(scope || this, event) : listener.handleEvent(event); }
        catch (error) { console.error(error); }
      }
    }
  }
  const adEvents = values(`AD_BREAK_READY=adBreakReady AD_BUFFERING=adBuffering AD_CAN_PLAY=adCanPlay
    AD_METADATA=adMetadata AD_PROGRESS=adProgress ALL_ADS_COMPLETED=allAdsCompleted CLICK=click
    COMPLETE=complete CONTENT_PAUSE_REQUESTED=contentPauseRequested
    CONTENT_RESUME_REQUESTED=contentResumeRequested DURATION_CHANGE=durationChange
    EXPANDED_CHANGED=expandedChanged FIRST_QUARTILE=firstQuartile IMPRESSION=impression
    INTERACTION=interaction LINEAR_CHANGED=linearChanged LOADED=loaded LOG=log MIDPOINT=midpoint
    PAUSED=pause RESUMED=resume SKIPPABLE_STATE_CHANGED=skippableStateChanged SKIPPED=skip
    STARTED=start THIRD_QUARTILE=thirdQuartile USER_CLOSE=userClose VIDEO_CLICKED=videoClicked
    VIDEO_ICON_CLICKED=videoIconClicked VIEWABLE_IMPRESSION=viewable_impression
    VOLUME_CHANGED=volumeChange VOLUME_MUTED=mute`);
  class AdPodInfo {
    getAdPosition() { return 1; }
    getIsBumper() { return false; }
    getMaxDuration() { return -1; }
    getPodIndex() { return 0; }
    getTimeOffset() { return 0; }
    getTotalAds() { return 1; }
  }
  class Ad {
    getAdPodInfo() { return new AdPodInfo(); }
    getAdId() { return ''; }
    getAdSystem() { return ''; }
    getAdvertiserName() { return ''; }
    getContentType() { return ''; }
    getCreativeId() { return ''; }
    getCompanionAds() { return []; }
    getDescription() { return ''; }
    getDuration() { return 0; }
    getHeight() { return 0; }
    getWidth() { return 0; }
    getMediaUrl() { return null; }
    getMinSuggestedDuration() { return -2; }
    getSkipTimeOffset() { return -1; }
    getTitle() { return ''; }
    getTraffickingParameters() { return {}; }
    getTraffickingParametersString() { return ''; }
    getUiElements() { return []; }
    getUniversalAdIds() { return []; }
    getWrapperAdIds() { return []; }
    getWrapperAdSystems() { return []; }
    getWrapperCreativeIds() { return []; }
    isLinear() { return true; }
    isSkippable() { return false; }
    isUiDisabled() { return false; }
  }
  class AdEvent {
    constructor(type, ad) { this.type = type; this.ad = ad; }
    getAd() { return this.ad; }
    getAdData() { return {}; }
    stopPropagation() {}
    preventDefault() {}
  }
  AdEvent.Type = adEvents;
  class AdError {
    constructor(type, code, message) { this.type = type; this.code = code; this.message = message; }
    getErrorCode() { return this.code; }
    getInnerError() { return null; }
    getMessage() { return this.message || ''; }
    getType() { return this.type; }
    getVastErrorCode() { return this.code; }
    toString() { return 'AdError ' + this.code + ': ' + this.getMessage(); }
  }
  AdError.ErrorCode = {};
  AdError.Type = values('AD_LOAD=adLoadError AD_PLAY=adPlayError');
  class AdErrorEvent {
    constructor(error) { this.type = 'adError'; this.error = error; }
    getError() { return this.error; }
    getUserRequestContext() { return {}; }
  }
  AdErrorEvent.Type = values('AD_ERROR=adError');
  class AdsManager extends Target {
    constructor() { super(); this.volume = 1; this.started = false; this.ended = false; }
    init() {}
    start() {
      if (this.started) return;
      this.started = true;
      const ad = lenient(new Ad());
      const t = adEvents;
      // As one break that ends at once. Not inside the call: players wait for it to return.
      setTimeout(() => {
        for (const type of [t.LOADED, t.CONTENT_PAUSE_REQUESTED, t.STARTED, t.COMPLETE,
                            t.CONTENT_RESUME_REQUESTED, t.ALL_ADS_COMPLETED]) {
          if (this.ended) return;
          this.tell(type, new AdEvent(type, ad));
        }
      }, 1);
    }
    destroy() { this.ended = true; this.heard.clear(); }
    stop() {}
    skip() {}
    pause() {}
    resume() {}
    resize() {}
    expand() {}
    collapse() {}
    focus() {}
    clicked() {}
    discardAdBreak() {}
    updateAdsRenderingSettings() {}
    configureAdsManager() {}
    getAdSkippableState() { return false; }
    getCuePoints() { return []; }
    getCurrentAd() { return lenient(new Ad()); }
    getRemainingTime() { return 0; }
    getVolume() { return this.volume; }
    setVolume(volume) { this.volume = volume; }
    isCustomClickTrackingUsed() { return false; }
    isCustomPlaybackUsed() { return false; }
  }
  class AdsManagerLoadedEvent {
    constructor(context) { this.type = AdsManagerLoadedEvent.Type.ADS_MANAGER_LOADED; this.context = context; }
    getAdsManager() { return lenient(new AdsManager()); }
    getUserRequestContext() { return this.context || {}; }
  }
  AdsManagerLoadedEvent.Type = values('ADS_MANAGER_LOADED=adsManagerLoaded');
  class ImaSdkSettings {
    constructor() { this.kept = {}; }
  }
  // set and get of the same name, for each.
  for (const [name, value] of Object.entries({
    AutoPlayAdBreaks: true, CompanionBackfill: 'always', CookiesEnabled: true, DisableCustomPlaybackForIOS10Plus: false,
    FeatureFlags: {}, Locale: '', NumRedirects: 4, PlayerType: '', PlayerVersion: '', Ppid: '', SessionId: '',
    VpaidAllowed: false, VpaidMode: 0, UniversalAdIds: [],
  })) {
    ImaSdkSettings.prototype['set' + name] = function (next) { this.kept[name] = next; };
    ImaSdkSettings.prototype['get' + name] = function () { return name in this.kept ? this.kept[name] : value; };
    ImaSdkSettings.prototype['is' + name] = ImaSdkSettings.prototype['get' + name];
  }
  ImaSdkSettings.CompanionBackfillMode = values('ALWAYS=always ON_MASTER_AD=on_master_ad');
  ImaSdkSettings.VpaidMode = { DISABLED: 0, ENABLED: 1, INSECURE: 2 };
  const settings = lenient(new ImaSdkSettings());
  class AdsLoader extends Target {
    contentComplete() {}
    destroy() { this.heard.clear(); }
    getSettings() { return settings; }
    getVersion() { return ima.VERSION; }
    requestAds(request, context) {
      setTimeout(() => this.tell('adsManagerLoaded', new AdsManagerLoadedEvent(context)), 1);
    }
  }
  class AdDisplayContainer {
    constructor(container) {
      const inner = document.createElement('div');
      inner.style.cssText = 'display:none';
      try { container.append(inner); } catch {}
    }
    initialize() {}
    destroy() {}
  }
  class AdsRequest {
    setAdWillAutoPlay() {}
    setAdWillPlayMuted() {}
    setContinuousPlayback() {}
  }
  class AdsRenderingSettings {}
  class AdCuePoints { getCuePoints() { return []; } }
  class CompanionAdSelectionSettings {}
  CompanionAdSelectionSettings.CreativeType = values('ALL=All FLASH=Flash IMAGE=Image');
  CompanionAdSelectionSettings.ResourceType = values('ALL=All HTML=Html IFRAME=IFrame STATIC=Static');
  CompanionAdSelectionSettings.SizeCriteria = values('IGNORE=IgnoreSize SELECT_EXACT_MATCH=SelectExactMatch SELECT_NEAR_MATCH=SelectNearMatch SELECT_FLUID=SelectFluid');
  const ima = {
    VERSION: '3.0.0',
    Ad, AdCuePoints, AdDisplayContainer, AdError, AdErrorEvent, AdEvent, AdPodInfo, AdsLoader, AdsManager,
    AdsManagerLoadedEvent, AdsRenderingSettings, AdsRequest, CompanionAdSelectionSettings, ImaSdkSettings,
    OmidAccessMode: values('DOMAIN=domain FULL=full LIMITED=limited'),
    OmidVerificationVendor: {},
    UiElements: values('AD_ATTRIBUTION=adAttribution COUNTDOWN=countdown'),
    ViewMode: values('FULLSCREEN=fullscreen NORMAL=normal'),
    AdsManagerLoadedEventType: AdsManagerLoadedEvent.Type,
    settings,
  };
  root.ima = ima;
})();
)js";

// The second version of the library that tells browsers apart: what it gives is made up once for
// each page, the same for none.
inline constexpr char kFingerprintStandIn[] = R"js((() => {
  const word = () => Math.floor(Math.random() * 0x100000000).toString(16).padStart(8, '0');
  const id = word() + word() + word() + word();
  const components = [];
  function Fingerprint2() {}
  Fingerprint2.get = (options, callback) => {
    const then = typeof options === 'function' ? options : callback;
    if (typeof then === 'function') setTimeout(() => then(components.slice()), 1);
  };
  Fingerprint2.getPromise = () => Promise.resolve(components.slice());
  Fingerprint2.getV18 = (options, callback) => {
    const then = typeof options === 'function' ? options : callback;
    if (typeof then === 'function') setTimeout(() => then(id, components.slice()), 1);
  };
  Fingerprint2.x64hash128 = () => id;
  Fingerprint2.VERSION = '2.1.0';
  Fingerprint2.prototype.get = function (callback) {
    if (typeof callback === 'function') setTimeout(() => callback(id, components.slice()), 1);
  };
  window.Fingerprint2 = window.Fingerprint2 || Fingerprint2;
})();
)js";

// Places for ads: each is taken as it is, so that a page that waits for one goes on.
inline constexpr char kAdsByGoogleStandIn[] = R"js((() => {
  const queue = { loaded: true, pauseAdRequests: 0, push() {} };
  const fill = () => {
    for (const place of document.querySelectorAll('ins.adsbygoogle')) {
      if (place.dataset.adsbygoogleStatus) continue;
      place.dataset.adsbygoogleStatus = 'done';
      place.dataset.adStatus = 'unfilled';
    }
  };
  const before = Array.isArray(window.adsbygoogle) ? window.adsbygoogle : [];
  try { Object.defineProperty(window, 'adsbygoogle', { configurable: true, get: () => queue, set() {} }); }
  catch { window.adsbygoogle = queue; }  // the page has it as a variable
  queue.push = (options) => {
    fill();
    if (typeof options?.onReady === 'function') setTimeout(options.onReady, 1);
    if (typeof options?.adBreakDone === 'function') setTimeout(() => options.adBreakDone({ breakStatus: 'notReady' }), 1);
  };
  window.adBreak = window.adConfig = queue.push;
  before.forEach(queue.push);
  document.readyState === 'loading' ? addEventListener('DOMContentLoaded', fill) : fill();
})();
)js";

// The tags of publishers: a page sets its places up, and none is filled.
inline constexpr char kGptStandIn[] = R"js((() => {
  const tag = window.googletag = window.googletag || {};
  if (tag.apiReady) return;
  const waiting = Array.isArray(tag.cmd) ? tag.cmd : [];
  const same = function () { return this; };
  const chain = (names, more) => Object.assign(Object.fromEntries(names.map((name) => [name, same])), more);
  const slots = [];
  const listeners = new Map();
  const tell = (type, event) => (listeners.get(type) || []).forEach((f) => { try { f(event); } catch (e) { console.error(e); } });
  const empty = (one) => setTimeout(() => {
    const event = { slot: one, isEmpty: true, size: null, serviceName: 'publisher_ads' };
    for (const type of ['slotRequested', 'slotResponseReceived', 'slotRenderEnded']) tell(type, event);
  }, 1);
  const slot = (path, id) => chain(['addService', 'clearCategoryExclusions', 'clearTargeting', 'defineSizeMapping', 'set',
    'setCategoryExclusion', 'setClickUrl', 'setCollapseEmptyDiv', 'setConfig', 'setForceSafeFrame', 'setSafeFrameConfig',
    'setTargeting', 'updateTargetingFromMap'], {
    get: () => null, getAdUnitPath: () => path, getAttributeKeys: () => [], getCategoryExclusions: () => [],
    getClickUrl: () => '', getHtml: () => '', getName: () => path, getResponseInformation: () => null, getSizes: () => [],
    getSlotElementId: () => id, getTargeting: () => [], getTargetingKeys: () => [],
    getSlotId() { return { getDomId: () => id, getId: () => id, getName: () => path, getAdUnitPath: () => path }; },
  });
  const service = (name) => chain(['clearCategoryExclusions', 'clearTagForChildDirectedTreatment', 'clearTargeting', 'set',
    'setCategoryExclusion', 'setCentering', 'setCookieOptions', 'setForceSafeFrame', 'setLocation', 'setPrivacySettings',
    'setPublisherProvidedId', 'setRequestNonPersonalizedAds', 'setSafeFrameConfig', 'setTagForChildDirectedTreatment',
    'setTargeting', 'setVideoContent'], {
    addEventListener(type, f) { listeners.set(type, [...(listeners.get(type) || []), f]); return this; },
    removeEventListener(type, f) { listeners.set(type, (listeners.get(type) || []).filter((g) => g !== f)); return true; },
    clear: () => true, collapseEmptyDivs: () => true, definePassback: () => slot('', ''), defineOutOfPagePassback: () => slot('', ''),
    disableInitialLoad() {}, display() {}, enableAsyncRendering: () => true, enableLazyLoad() {}, enableSingleRequest: () => true,
    enableSyncRendering: () => false, enableVideoAds() {}, get: () => null, getAttributeKeys: () => [], getContent() {},
    getName: () => name, getSlots: () => slots, getTargeting: () => [], getTargetingKeys: () => [], getVersion: () => '',
    isInitialLoadDisabled: () => true, refresh(some) { (some || slots).forEach(empty); }, updateCorrelator() {},
  });
  const define = (path, id) => { const one = slot(path, id); slots.push(one); return one; };
  const ads = service('publisher_ads'), others = service('companion_ads'), content = service('content');
  Object.assign(tag, {
    apiReady: true, pubadsReady: true, secureSignalProviders: { push() {}, clearAllCache() {} },
    cmd: { push(...list) { for (const f of list) { try { f(); } catch (e) { console.error(e); } } return 1; } },
    companionAds: () => others, content: () => content, pubads: () => ads,
    defineSlot: (path, size, id) => define(path, id || ''),
    defineOutOfPageSlot: (path, id) => define(path, typeof id === 'string' ? id : ''),
    destroySlots(some) {
      for (const one of some || [...slots]) { const i = slots.indexOf(one); if (i >= 0) slots.splice(i, 1); }
      return true;
    },
    disablePublisherConsole() {}, enableServices() {}, getVersion: () => '', openConsole() {}, setAdIframeTitle() {},
    setConfig() {}, getConfig: () => ({}),
    display(what) {
      const one = slots.find((s) => s === what || s.getSlotElementId() === (what?.id ?? what));
      if (one) empty(one);
    },
    sizeMapping: () => chain(['addSize'], { build: () => null }),
    enums: { OutOfPageFormat: { TOP_ANCHOR: 2, BOTTOM_ANCHOR: 3, REWARDED: 4, INTERSTITIAL: 5 }, TrafficSource: { ORGANIC: 0, PURCHASED: 1 } },
  });
  tag.cmd.push(...waiting);
})();
)js";

// A page that goes on once its measurements were sent: they are taken as sent.
inline constexpr char kGtmStandIn[] = R"js((() => {
  const layer = window.dataLayer = window.dataLayer || [];
  // Loaded once for each of its names.
  const mark = Symbol.for('sill.layer');
  if (layer[mark]) return;
  Object.defineProperty(layer, mark, { value: true });
  const end = (entry) => {
    const call = entry?.eventCallback ?? entry?.[2]?.event_callback;
    if (typeof call === 'function') setTimeout(call, 1);
  };
  const push = layer.push;
  layer.push = function (...entries) {
    const out = Reflect.apply(push, this, entries);
    entries.forEach(end);
    return out;
  };
  [...layer].forEach(end);
  // Some stay hidden until this is called.
  if (typeof layer.hide?.end === 'function') { try { layer.hide.end(); layer.hide.end = null; } catch {} }
  window.ga = window.ga || (() => {});
})();
)js";

inline constexpr char kAnalyticsStandIn[] = R"js((() => {
  const name = window.GoogleAnalyticsObject || 'ga';
  const queue = window[name]?.q || [];
  const tracker = new Proxy(() => {}, { get: (o, key) => (key === 'then' ? undefined : key === 'get' ? () => '' : () => {}) });
  const ga = (...args) => {
    const last = args[args.length - 1];
    if (typeof args[0] === 'function') setTimeout(() => args[0](tracker), 1);
    else if (typeof last?.hitCallback === 'function') setTimeout(last.hitCallback, 1);
  };
  Object.assign(ga, { create: () => tracker, getByName: () => tracker, getAll: () => [tracker], remove() {}, loaded: true });
  window[name] = ga;
  for (const args of queue) ga(...args);
  // The one before it.
  const old = Array.isArray(window._gaq) ? window._gaq : [];
  window._gaq = {
    push(...entries) {
      for (const e of entries) {
        if (typeof e === 'function') setTimeout(e, 1);
        else if (e?.[1] === 'hitCallback' && typeof e[2] === 'function') setTimeout(e[2], 1);
        else if (e?.[0] === '_link' && typeof e[1] === 'string') location.assign(e[1]);
      }
    },
  };
  window._gaq.push(...old);
  window._gat = { _getTracker: () => tracker, _createTracker: () => tracker, _getTrackerByName: () => tracker };
})();
)js";

inline constexpr char kApstagStandIn[] = R"js((() => {
  const queue = window.apstag?._Q || [];
  const answer = (list, then) => { if (typeof then === 'function') setTimeout(() => then([]), 1); };
  window.apstag = {
    fetchBids: answer, init(options, then) { answer(options, then); }, setDisplayBids() {}, targetingKeys: () => [],
    deleteUserAuth() {}, dpa() {}, rpa() {}, upa() {},
  };
  for (const [what, args] of queue) if (what === 'f') answer(...args);
})();
)js";

// What pages that look for a blocker read, as where there is none.
inline constexpr char kAdsStandIn[] = "window.canRunAds = true; window.isAdBlockActive = false;\n";

// A second of black, 64 pixels wide and without sound, made by the engine.
inline constexpr wchar_t kVideoStandIn[] =
    L"AAAAJGZ0eXBpc29tAAACAGlzb21pc282aXNvMmF2YzFtcDQxAAACym1vb3YAAAB4bXZoZAEAAAAAAAAA5zeJ8gAA"
    L"AADnN4nyAAAD6AAAAAAAAAOtAAEAAAEAAAAAAAAAAAAAAAABAAAAAAAAAAAAAAAAAAAAAQAAAAAAAAAAAAAAAAAA"
    L"QAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAAAIidHJhawAAAGh0a2hkAQAAAwAAAADnN4nyAAAAAOc3"
    L"ifIAAAABAAAAAAAAAAAAAAOtAAAAAAAAAAAAAAAAAAAAAAABAAAAAAAAAAAAAAAAAAAAAQAAAAAAAAAAAAAAAAAA"
    L"QAAAAABAAAAAQAAAAAABsm1kaWEAAAAsbWRoZAEAAAAAAAAA5zeJ8gAAAADnN4nyAAB1MAAAAAAAAAOtVcQAAAAA"
    L"AC1oZGxyAAAAAAAAAAB2aWRlAAAAAAAAAAAAAAAAVmlkZW9IYW5kbGVyAAAAAVFtaW5mAAAAFHZtaGQAAAABAAAA"
    L"AAAAAAAAAAAlZGluZgAAAB1kcmVmAAAAAAAAAAEAAAANdXJsIAAAAAEAAAABEHN0YmwAAAAQc3RzYwAAAAAAAAAA"
    L"AAAAEHN0dHMAAAAAAAAAAAAAABRzdHN6AAAAAAAAAAAAAAAAAAAAEHN0Y28AAAAAAAAAAAAAAMRzdHNkAAAAAAAA"
    L"AAEAAAC0YXZjMQAAAAAAAAABAAAAAQAAAAAAAAAAAAAAAABAAEAASAAAAEgAAAAAAAAAAQtBVkMxIENvZGluZwAA"
    L"AAAAAAAAAAAAAAAAAAAAAAAAABj//wAAABBwYXNwAAAAAQAAAAEAAAAUYnRydAAAAAAAAAAAAAAAAAAAACdhdmND"
    L"AULACv/hABBnQsAKjGhCSbgIaAg8IhGoAQAEaM48gAAAABNjb2xybmNseAABAA0AAYAAAAAobXZleAAAACB0cmV4"
    L"AAAAAAAAAAEAAAABAAAAAAAAAAAAAAAAAAAAqG1vb2YAAAAQbWZoZAAAAAAAAAABAAAAkHRyYWYAAAAUdGZoZAAC"
    L"ACAAAAABAQEAAAAAABR0ZmR0AQAAAAAAAAAAAAAAAAAAYHRydW4BAAMFAAAACQAAALACAAAAAAAMFgAAAB0AAAyW"
    L"AAAADAAACuEAAAAMAAAMoQAAAAwAAAssAAAADAAADIEAAAAMAAAWEQAAAAwAAAyMAAAADAAAA+cAAAAMAAAAhW1k"
    L"YXQAAAAZZbgABAQ///4eigAH/JycnXXXXXXXXXXXXgAAAAhh4AB+QEOEYAAAAAhh4AC+QFuEYAAAAAhh4AD+QHOE"
    L"YAAAAAhh4AE+QCDhGAAAAAhh4AF+QCDhGAAAAAhh4AG+QCDhGAAAAAhh4AH+QCDhGAAAAAhh4AI+QCDhGAAAAExt"
    L"ZnJhAAAANHRmcmEBAAAAAAAAAQAAAD8AAAABAAAAAAAAAAAAAAAAAAAC7gAAAAEAAAABAAAAAQAAABBtZnJvAAAA"
    L"AAAAAEw=";

}  // namespace sill
