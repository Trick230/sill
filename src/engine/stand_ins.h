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

}  // namespace sill
