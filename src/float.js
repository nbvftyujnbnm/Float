// Float: injected into every frame of every page (browser.cpp).
// Idle cost is a few event listeners; work happens only on request.
(() => {
  'use strict';
  if (window.__float) return;

  const HWONLY = /*{{HWONLY}}*/false;  // HardwareDecodeOnly in Float.ini (set by browser.cpp)
  const TOP = window === window.top;

  // ---- codec choice and resolution cap -------------------------------------
  // Video sites stream VP9 or AV1 whenever the browser says it can play them.
  // Where the GPU has no decoder for those, the CPU decodes every frame: the
  // biggest cost of playback on a laptop. Float asks Chromium which of them
  // the GPU decodes (MediaCapabilities "powerEfficient") and tells the page
  // the others are unsupported, so the site sends H.264, which every laptop
  // GPU decodes. Until the answer is in (a few ms), they count as not
  // hardware-decoded.
  // The same questions carry the size: a stream taller than MAXH is answered
  // "unsupported" too, so the site's automatic quality stays at or below it
  // (a small window needs no 1080p; decoding and buffers scale with pixels).
  // Only the questions change: a file the page plays directly still plays.
  const MAXH = /*{{MAXH}}*/0;  // MaxVideoHeight in Float.ini (set by browser.cpp)
  if (HWONLY || MAXH > 0) {
    const hw = { av1: false, vp9: false };
    const MC = window.MediaCapabilities && MediaCapabilities.prototype;
    const decodingInfo = MC && MC.decodingInfo;
    const probe = (key, type) => {
      try {
        decodingInfo.call(navigator.mediaCapabilities, { type: 'media-source', video:
          { contentType: type, width: 1920, height: 1080, bitrate: 4e6, framerate: 30 } })
          .then((r) => { hw[key] = !!(r && r.supported && r.powerEfficient); }, () => {});
      } catch (_) { /* no MediaCapabilities: stay with H.264 */ }
    };
    if (HWONLY && decodingInfo) {
      probe('av1', 'video/mp4; codecs="av01.0.08M.08"');
      probe('vp9', 'video/webm; codecs="vp09.00.40.08"');
    }
    // The shorter side counts (a portrait 1080x1920 video is "1080p").
    const tooBig = (w, h) => MAXH > 0 && Math.min(w || h || 0, h || w || 0) > MAXH;
    const blocked = (t) => {
      if (typeof t !== 'string' || !/codecs\s*=/i.test(t)) return false;
      if (tooBig(+(/\bwidth\s*=\s*(\d+)/i.exec(t) || [])[1], +(/\bheight\s*=\s*(\d+)/i.exec(t) || [])[1]))
        return true;
      if (!HWONLY) return false;
      if (/\bav01\b/i.test(t)) return !hw.av1;
      if (/\bvp0?9\b/i.test(t)) return !hw.vp9;
      return false;
    };
    const wrap = (obj, name, make) => {
      try {
        const orig = obj && obj[name];
        if (typeof orig === 'function') obj[name] = make(orig);
      } catch (_) { /* read-only: leave it */ }
    };
    for (const MS of [window.MediaSource, window.ManagedMediaSource]) {
      wrap(MS, 'isTypeSupported', (o) => function isTypeSupported(t) {
        return blocked(t) ? false : o.call(this, t);
      });
    }
    wrap(window.HTMLMediaElement && HTMLMediaElement.prototype, 'canPlayType', (o) =>
      function canPlayType(t) { return blocked(t) ? '' : o.call(this, t); });
    wrap(MC, 'decodingInfo', (o) => function decodingInfo(c) {
      const v = c && c.video;
      return v && (blocked(v.contentType) || tooBig(v.width, v.height))
        ? Promise.resolve({ configuration: c, supported: false, smooth: false, powerEfficient: false })
        : o.call(this, c);
    });

    // YouTube (watch page and embed): if the player still picks a taller
    // stream, its own quality setting caps it at the best level <= MAXH.
    if (MAXH > 0 && /(^|\.)youtube(-nocookie)?\.com$/.test(location.hostname)) {
      const LEVELS = { hd2160: 2160, hd1440: 1440, hd1080: 1080, hd720: 720, large: 480,
        medium: 360, small: 240, tiny: 144 };
      const cap = (e) => {
        const v = e.target;
        if (!(v instanceof HTMLVideoElement) || !tooBig(v.videoWidth, v.videoHeight)) return;
        const p = v.closest('.html5-video-player');
        if (!p || typeof p.getAvailableQualityLevels !== 'function') return;
        const q = p.getAvailableQualityLevels().find((l) => LEVELS[l] && LEVELS[l] <= MAXH);
        try { if (q) p.setPlaybackQualityRange(q, q); } catch (_) { /* player API changed */ }
      };
      document.addEventListener('resize', cap, true);  // the stream's size changed
    }
  }

  // ---- YouTube browsing pages (YouTubeClean) ---------------------------------
  // Home, search and channel pages, not the player: no ad slots or promotions,
  // no Shorts shelves, and no video that starts when the mouse rests on a
  // thumbnail (each such preview loads a player and streams video). Hover is
  // stopped only for the page's scripts: :hover styles and clicks still work.
  const YTCLEAN = /*{{YTCLEAN}}*/false;
  if (YTCLEAN && TOP && /(^|\.)youtube\.com$/.test(location.hostname) &&
      !location.pathname.startsWith('/embed/') && !location.pathname.startsWith('/_float/')) {
    const HIDE = [
      'ytd-ad-slot-renderer', 'ytd-in-feed-ad-layout-renderer', 'ytd-display-ad-renderer',
      'ytd-promoted-video-renderer', 'ytd-promoted-sparkles-web-renderer', 'ytd-banner-promo-renderer',
      '#masthead-ad', 'ytd-statement-banner-renderer', 'ytd-merch-shelf-renderer',
      'ytd-mealbar-promo-renderer', 'ytd-rich-item-renderer:has(ytd-ad-slot-renderer)',
      'ytd-rich-section-renderer:has(ytd-statement-banner-renderer)',
      'ytd-reel-shelf-renderer', 'ytd-rich-shelf-renderer[is-shorts]',
      'ytd-rich-section-renderer:has(ytd-rich-shelf-renderer[is-shorts])',
      'ytd-video-preview', '#video-preview', 'ytd-moving-thumbnail-renderer',
      // m.youtube.com
      'ytm-promoted-sparkles-web-renderer', 'ytm-promoted-video-renderer', 'ytm-companion-ad-renderer',
      'ad-slot-renderer', 'ytm-reel-shelf-renderer',
    ];
    try {
      const sheet = new CSSStyleSheet();
      sheet.replaceSync(`${HIDE.join(',')}{display:none!important}`);
      const adopt = () => {
        if (!document.adoptedStyleSheets.includes(sheet))
          document.adoptedStyleSheets = [...document.adoptedStyleSheets, sheet];
      };
      adopt();
      document.addEventListener('yt-navigate-finish', adopt);
    } catch (_) { /* no constructable stylesheets */ }
    const ITEM = 'ytd-thumbnail,yt-thumbnail-view-model,ytd-rich-item-renderer,ytd-video-renderer,' +
      'ytd-compact-video-renderer,ytd-grid-video-renderer,yt-lockup-view-model,ytd-playlist-renderer,' +
      'ytd-reel-item-renderer,ytm-shorts-lockup-view-model,ytd-channel-video-player-renderer';
    const quiet = (e) => {
      const t = e.target;
      if (t instanceof Element && t.closest(ITEM)) e.stopImmediatePropagation();
    };
    for (const type of ['mouseover', 'mouseenter', 'mousemove', 'pointerover', 'pointerenter', 'pointermove']) {
      window.addEventListener(type, quiet, { capture: true, passive: true });
    }
  }

  // ---- forward buffer limit ------------------------------------------------
  // Streaming players keep appending video far ahead of the playhead
  // (Niconico: 3 minutes), all of it held in the page's memory. Past AHEAD
  // seconds, appendBuffer can report QuotaExceededError. Players handle
  // buffer pressure differently, so the limit is configurable.
  const AHEAD = /*{{AHEAD}}*/0;  // BufferAhead in Float.ini (set by browser.cpp)
  if (AHEAD > 0 && window.SourceBuffer && window.MediaSource) {
    const urls = new WeakMap();     // MediaSource -> its object URLs
    const sources = new WeakMap();  // SourceBuffer -> owning MediaSource
    const createUrl = URL.createObjectURL;
    URL.createObjectURL = function createObjectURL(object) {
      const url = createUrl.call(this, object);
      if (object instanceof MediaSource) {
        let own = urls.get(object);
        if (!own) urls.set(object, own = new Set());
        own.add(url);
      }
      return url;
    };
    const add = MediaSource.prototype.addSourceBuffer;
    MediaSource.prototype.addSourceBuffer = function addSourceBuffer(type) {
      const buffer = add.call(this, type);
      sources.set(buffer, this);
      return buffer;
    };
    const SB = SourceBuffer.prototype;
    const append = SB.appendBuffer;
    const mediaFor = (source) => {
      const own = urls.get(source);
      if (!own) return null;
      for (const v of document.querySelectorAll('video')) {
        if (own.has(v.currentSrc)) return v;
      }
      return null;
    };
    SB.appendBuffer = function appendBuffer(data) {
      const source = sources.get(this);
      const video = source?.readyState === 'open' && !this.updating && mediaFor(source);
      if (!video) return append.call(this, data);
      let limited = false;
      try {
        const t = video.currentTime;
        const b = this.buffered;
        for (let i = 0; i < b.length; i++) {
          if (b.start(i) <= t + 0.5 && b.end(i) - t > AHEAD) { limited = true; break; }
        }
      } catch (_) { /* A removed buffer is handled by the original API. */ }
      if (limited) throw new DOMException('Float: buffer ahead limit', 'QuotaExceededError');
      return append.call(this, data);
    };
  }

  // ---- animation frames while fitted --------------------------------------
  // While only the video is shown, the rest of the page is hidden but its
  // requestAnimationFrame loops (comment layers, player UI, ads) keep drawing
  // every frame. While this document has a video fitted, those callbacks run
  // once a second instead. Players already cope with no frames at all (a
  // background tab gets none), and the video itself does not use them.
  const THROTTLE = /*{{THROTTLE}}*/false;  // ThrottleInFit in Float.ini (set by browser.cpp)
  const slow = { on: false, queue: new Map(), timer: 0, next: 0x40000000, flush: null };
  if (THROTTLE && typeof window.requestAnimationFrame === 'function') {
    const raf = window.requestAnimationFrame, caf = window.cancelAnimationFrame;
    slow.flush = () => {
      clearTimeout(slow.timer);
      slow.timer = 0;
      if (!slow.queue.size) return;
      const batch = [...slow.queue.values()];
      slow.queue.clear();
      raf.call(window, (ts) => {
        for (const cb of batch) {
          try { cb(ts); } catch (e) { setTimeout(() => { throw e; }); }
        }
      });
    };
    window.requestAnimationFrame = function requestAnimationFrame(cb) {
      if (!slow.on || typeof cb !== 'function') return raf.call(window, cb);
      const id = slow.next++;
      slow.queue.set(id, cb);
      if (!slow.timer) slow.timer = setTimeout(slow.flush, 1000);
      return id;
    };
    window.cancelAnimationFrame = function cancelAnimationFrame(id) {
      if (!slow.queue.delete(id)) caf.call(window, id);
    };
  }
  const setSlow = (on) => {
    if (!slow.flush || slow.on === on) return;
    slow.on = on;
    if (!on) slow.flush();  // back to every frame: run what is waiting now
  };

  const FIT = 'data-float-fit';
  const TARGET = 'data-float-target';
  const CHAIN = 'data-float-chain';
  const IDLE = 'data-float-idle';

  // ---- messages to the host ---------------------------------------------
  // Top frame talks to Float directly, child frames relay through parents.
  const send = (msg) => {
    try {
      if (TOP) window.chrome.webview.postMessage(msg);
      else window.parent.postMessage({ __float: 'up', msg }, '*');
    } catch (_) { /* no host (e.g. sandboxed frame) */ }
  };
  const isChild = (w) => {
    for (let i = 0; i < window.frames.length; i++) if (window.frames[i] === w) return true;
    return false;
  };
  const GESTURE = /^(?:drag|menu|grow|shrink)$/;
  const VSTATS = /^vstats:[0-9.]{1,14}(?:,[0-9]{1,14}){5}$/;
  const FIT_STATUS = /^(\d{1,10}):(fit:[01]|aspect:\d{1,5}:\d{1,5})$/;
  const sendStatus = (msg, request = S.request) => { if (request) send(request + ':' + msg); };

  window.addEventListener('message', (e) => {
    const d = e.data;
    if (!d || typeof d !== 'object' || typeof d.__float !== 'string') return;
    if (d.__float === 'up') {
      if (typeof d.msg !== 'string' || !isChild(e.source)) return;
      if (VSTATS.test(d.msg)) {  // a frame's video, for the VR load measurement
        e.stopImmediatePropagation();
        send(d.msg);
        return;
      }
      if (!GESTURE.test(d.msg)) {
        const status = FIT_STATUS.exec(d.msg);
        if (!status || !S.on || e.source !== S.frame || status[1] !== S.request) return;
        if (status[2] === 'fit:0') stop();
        else if (status[2] === 'fit:1') clearTimeout(S.frameReply);
      }
      e.stopImmediatePropagation();
      send(d.msg);
    } else if (!TOP && d.__float === 'down' && e.source === window.parent) {
      if (d.cmd === 'fit' && typeof d.request === 'string' && /^\d{1,10}$/.test(d.request)) {
        e.stopImmediatePropagation();
        if (d.on && (!S.on || S.request !== d.request)) fit(true, true, d.request);
        else if (!d.on && S.request === d.request) stop();
      } else if (d.cmd === 'key' && typeof d.key === 'string' && S.on) {
        e.stopImmediatePropagation();
        media(d.key);
      } else if (d.cmd === 'stats') {
        e.stopImmediatePropagation();
        stats();
      }
    }
  }, true);

  // ---- window gestures: Alt+drag, Alt+wheel, Shift+right-click ------------
  window.addEventListener('mousedown', (e) => {
    if (e.button === 0 && e.altKey && !e.ctrlKey && !e.shiftKey) {
      e.preventDefault(); e.stopImmediatePropagation(); send('drag');
    }
  }, true);
  let wheelAt = 0;
  window.addEventListener('wheel', (e) => {
    if (!e.altKey || e.ctrlKey) return;
    e.preventDefault(); e.stopImmediatePropagation();
    const now = Date.now();
    if (e.deltaY && now - wheelAt > 60) { wheelAt = now; send(e.deltaY < 0 ? 'grow' : 'shrink'); }
  }, { capture: true, passive: false });
  window.addEventListener('contextmenu', (e) => {
    if (e.shiftKey) { e.preventDefault(); e.stopImmediatePropagation(); send('menu'); }
  }, true);

  // ---- VR: a text field clicked gets SteamVR's keyboard ---------------------
  // Float opens it only for a click that came from SteamVR's laser (vr.cpp).
  const TEXT_INPUT = /^(?:text|search|url|email|tel|number)$/;
  // The Discord window: its message box (an editable div) sends with Enter, as one line does.
  const CHAT = /*{{CHAT}}*/false;
  if (TOP) {
    window.addEventListener('click', (e) => {
      const t = document.activeElement;
      if (!e.isTrusted || !t || (t !== e.target && !t.contains(e.target)) || t.readOnly || t.disabled) return;
      const one = t.tagName === 'INPUT' || (CHAT && t.isContentEditable && t.getAttribute('role') === 'textbox');
      if (t.tagName === 'INPUT' ? !TEXT_INPUT.test(t.type) : t.tagName !== 'TEXTAREA' && !t.isContentEditable) return;
      // An editable div's text without its trailing line break and zero-width placeholders.
      const text = t.isContentEditable ? t.innerText.replace(/\uFEFF/g, '').replace(/\n+$/, '') : t.value;
      send('edit:' + (one ? 1 : 0) + ':' + String(text).slice(0, 1000));
    }, true);
  }

  // ---- video fit ----------------------------------------------------------
  // Shows one element (the main <video>, or the iframe holding it) over the
  // whole viewport and hides everything else. Nothing is moved in the DOM:
  // attributes + a constructed stylesheet do the work, so the site's player
  // keeps running untouched and CSP cannot block it.
  const NEUTRAL = 'transform:none!important;translate:none!important;rotate:none!important;' +
    'scale:none!important;filter:none!important;backdrop-filter:none!important;' +
    'perspective:none!important;contain:none!important;will-change:auto!important;' +
    'clip-path:none!important;mask:none!important;opacity:1!important;zoom:1!important;' +
    'content-visibility:visible!important;container-type:normal!important;';
  // In the document, rules are prefixed with html[FIT] so that they outrank
  // the "hide everything" rule; inside shadow roots nothing is hidden
  // directly (visibility is inherited from the hidden host), so the bare
  // attribute selectors are enough.
  const rules = (p) =>
    `${p}[${CHAIN}]{${NEUTRAL}}` +
    `${p}[${TARGET}]{${NEUTRAL}visibility:visible!important;display:block!important;` +
    'position:fixed!important;left:0!important;top:0!important;right:auto!important;' +
    'bottom:auto!important;width:100vw!important;height:100vh!important;' +
    'min-width:0!important;min-height:0!important;max-width:none!important;' +
    'max-height:none!important;margin:0!important;padding:0!important;border:0!important;' +
    'border-radius:0!important;object-fit:contain!important;background:#000!important;' +
    'z-index:2147483647!important}';
  const SHADOW_CSS = rules('');
  const DOC_CSS =
    `html[${FIT}],html[${FIT}]>body{background:#000!important;overflow:hidden!important}` +
    `html[${FIT}]>body *{visibility:hidden!important}` +
    `html[${FIT}][${IDLE}],html[${FIT}][${IDLE}] *{cursor:none!important}` +
    rules(`html[${FIT}] `);

  const sheets = new WeakMap();  // Document|ShadowRoot -> CSSStyleSheet
  function adopt(root, css) {
    try {
      let sh = sheets.get(root);
      if (!sh) { sh = new CSSStyleSheet(); sh.replaceSync(css); sheets.set(root, sh); }
      const list = root.adoptedStyleSheets;
      if (!list.includes(sh)) root.adoptedStyleSheets = [...list, sh];
    } catch (_) { /* very old engine */ }
  }

  const S = {
    on: false, request: '', el: null, video: null, frame: null, chain: [],
    controls: false, aspect: '', tries: 0, retry: 0, timer: 0, lost: 0, badLayout: 0, idle: 0, frameReply: 0,
  };

  function videos() {
    const out = [...document.querySelectorAll('video')];
    if (out.length) return out;
    const walk = (root) => {   // open shadow roots, only when needed
      for (const el of root.querySelectorAll('*')) {
        if (el.shadowRoot) { out.push(...el.shadowRoot.querySelectorAll('video')); walk(el.shadowRoot); }
      }
    };
    walk(document);
    return out;
  }

  function score(el) {
    const r = el.getBoundingClientRect();
    if (r.width < 120 || r.height < 68) return 0;
    let s = r.width * r.height;
    const vw = Math.min(r.right, innerWidth) - Math.max(r.left, 0);
    const vh = Math.min(r.bottom, innerHeight) - Math.max(r.top, 0);
    if (vw <= 0 || vh <= 0) s *= 0.1;
    if (el.tagName === 'VIDEO') {
      if (!el.paused && !el.ended) s *= 4;
      if (el.readyState === 0 && !el.currentSrc && !el.srcObject) s *= 0.1;
      if (el.muted) s *= 0.8;
    } else {
      const allow = el.getAttribute('allow') || '';
      s *= el.hasAttribute('allowfullscreen') || allow.includes('fullscreen') ? 0.9 : 0.5;
    }
    return s;
  }

  function pick() {
    let best = null, top = 0;
    for (const v of videos()) { const s = score(v); if (s > top) { top = s; best = v; } }
    if (best) return best;
    for (const f of document.querySelectorAll('iframe')) { const s = score(f); if (s > top) { top = s; best = f; } }
    return best;
  }

  function onVideoSize() {
    const v = S.video;
    if (!v || !v.videoWidth || !v.videoHeight) return;
    const a = `aspect:${v.videoWidth}:${v.videoHeight}`;
    if (a !== S.aspect) { S.aspect = a; sendStatus(a); }
  }

  function fillsViewport(el) {
    const r = el.getBoundingClientRect();
    return innerWidth > 0 && innerHeight > 0 && getComputedStyle(el).visibility === 'visible' &&
      Math.abs(r.left) <= 2 && Math.abs(r.top) <= 2 &&
      Math.abs(r.right - innerWidth) <= 2 && Math.abs(r.bottom - innerHeight) <= 2;
  }

  function requestFrameFit() {
    clearTimeout(S.frameReply);
    S.frame.postMessage({ __float: 'down', cmd: 'fit', on: true, request: S.request }, '*');
    // Allow the child's full video search plus time for the message round trip.
    // A sandboxed frame may never reply; its outer box can still be fitted.
    S.frameReply = setTimeout(() => {
      if (fillsViewport(S.el)) sendStatus('fit:1');
      else failFit('動画をフィットできません');
    }, 12000);
  }

  function apply(el) {
    release();
    S.badLayout = 0;
    S.el = el;
    S.video = el.tagName === 'VIDEO' ? el : null;
    S.frame = el.tagName === 'IFRAME' ? el.contentWindow : null;
    S.controls = S.video?.controls ?? false;
    adopt(document, DOC_CSS);
    document.documentElement.setAttribute(FIT, '');
    el.setAttribute(TARGET, '');
    // Neutralise ancestors that would trap position:fixed (transform, filter,
    // contain...), crossing shadow-root boundaries.
    for (let n = el; ;) {
      const p = n.parentNode;
      if (!p) break;
      if (p.nodeType === 11 && p.host) { adopt(p, SHADOW_CSS); n = p.host; }
      else if (p.nodeType === 1 && p !== document.documentElement) n = p;
      else break;
      n.setAttribute(CHAIN, '');
      S.chain.push(n);
    }
    if (!fillsViewport(el)) return false;
    setSlow(true);  // everything but the target is hidden now
    if (S.video) {
      S.video.controls = true;   // native controls: seek bar, volume, etc.
      S.video.addEventListener('resize', onVideoSize);
      S.video.addEventListener('loadedmetadata', onVideoSize);
      S.aspect = '';
      sendStatus('fit:1');
      onVideoSize();
    } else if (S.frame) {
      el.addEventListener('load', requestFrameFit);
      requestFrameFit();
    }
    return true;
  }

  function release() {
    if (S.video) {
      S.video.controls = S.controls;
      S.video.removeEventListener('resize', onVideoSize);
      S.video.removeEventListener('loadedmetadata', onVideoSize);
    }
    if (S.frame) {
      clearTimeout(S.frameReply);
      S.el.removeEventListener('load', requestFrameFit);
      try { S.frame.postMessage({ __float: 'down', cmd: 'fit', on: false, request: S.request }, '*'); } catch (_) {}
    }
    if (S.el) S.el.removeAttribute(TARGET);
    for (const n of S.chain) n.removeAttribute(CHAIN);
    document.documentElement.removeAttribute(FIT);
    document.documentElement.removeAttribute(IDLE);
    setSlow(false);
    S.el = S.video = S.frame = null;
    S.chain = [];
  }

  function stop() {
    S.on = false;
    clearTimeout(S.retry);
    clearInterval(S.timer);
    clearTimeout(S.idle);
    S.timer = 0;
    release();
    S.request = '';
  }

  function failFit(text) {
    const request = S.request;
    stop();
    if (TOP && text) osd(text);
    sendStatus('fit:0', request);
  }

  // Keeps following the page: players get replaced, SPAs swap documents.
  function tick() {
    if (!S.on) return;
    const el = S.el;
    if (el && el.isConnected && el.getClientRects().length) {
      S.lost = 0;
      adopt(document, DOC_CSS);   // some pages reset adoptedStyleSheets
      if (!document.documentElement.hasAttribute(FIT)) document.documentElement.setAttribute(FIT, '');
      if (fillsViewport(el)) S.badLayout = 0;
      else if (++S.badLayout >= 3) { failFit('動画をフィットできません'); return; }
      if (S.video && !S.video.controls) S.video.controls = true;
      return;
    }
    S.badLayout = 0;
    const next = pick();
    if (next) {
      if (!apply(next)) failFit('動画をフィットできません');
      return;
    }
    if (++S.lost > 5) failFit();
  }

  function attempt(wait) {
    if (!S.on) return;
    const el = pick();
    if (el) {
      if (!apply(el)) { failFit('動画をフィットできません'); return; }
      if (!S.timer) S.timer = setInterval(tick, 1000);
      return;
    }
    if (wait && ++S.tries < 25) { S.retry = setTimeout(() => attempt(true), 400); return; }
    failFit('動画が見つかりません');
  }

  function fit(on, wait, request) {
    stop();
    if (!on || typeof request !== 'string' || !/^\d{1,10}$/.test(request)) return;
    S.on = true;
    S.request = request;
    S.lost = 0;
    S.tries = 0;
    attempt(wait);
  }

  // ---- keyboard while fitted (the site's own UI is hidden) ----------------
  const FWD = /^(?: |[kKjJlLmM<>0-9]|Arrow(?:Left|Right|Up|Down))$/;
  function media(key) {
    if (S.frame) {
      if (!FWD.test(key)) return false;
      S.frame.postMessage({ __float: 'down', cmd: 'key', key }, '*');
      return true;
    }
    const v = S.video;
    if (!v) return false;
    const dur = Number.isFinite(v.duration) ? v.duration : 0;
    const seek = (dt) => {
      v.currentTime = Math.max(0, dur ? Math.min(dur, v.currentTime + dt) : v.currentTime + dt);
      osd((dt > 0 ? '+' : '−') + Math.abs(dt) + '秒');
    };
    const vol = (dv) => {
      v.muted = false;
      v.volume = Math.max(0, Math.min(1, Math.round((v.volume + dv) * 100) / 100));
      osd('音量 ' + Math.round(v.volume * 100) + '%');
    };
    const rate = (dr) => {
      v.playbackRate = Math.max(0.25, Math.min(4, v.playbackRate + dr));
      osd('速度 ×' + v.playbackRate);
    };
    switch (key) {
      case ' ': case 'k': case 'K':
        if (v.paused) v.play().catch(() => {}); else v.pause();
        osd(v.paused ? '❚❚' : '▶');
        return true;
      case 'ArrowLeft': seek(-5); return true;
      case 'ArrowRight': seek(5); return true;
      case 'j': case 'J': seek(-10); return true;
      case 'l': case 'L': seek(10); return true;
      case 'ArrowUp': vol(0.05); return true;
      case 'ArrowDown': vol(-0.05); return true;
      case 'm': case 'M': v.muted = !v.muted; osd(v.muted ? 'ミュート' : '音量 ' + Math.round(v.volume * 100) + '%'); return true;
      case '<': rate(-0.25); return true;
      case '>': rate(0.25); return true;
    }
    if (/^[0-9]$/.test(key) && dur) {
      v.currentTime = dur * Number(key) / 10;
      osd(Number(key) * 10 + '%');
      return true;
    }
    return false;
  }

  window.addEventListener('keydown', (e) => {
    if (!S.on || e.ctrlKey || e.altKey || e.metaKey || e.isComposing) return;
    const t = e.target;
    if (t && (t.isContentEditable || /^(?:INPUT|TEXTAREA|SELECT)$/.test(t.tagName))) return;
    if (media(e.key)) { e.preventDefault(); e.stopImmediatePropagation(); }
  }, true);

  // Hide the cursor over the video after a moment of stillness.
  window.addEventListener('mousemove', () => {
    if (!S.on) return;
    const root = document.documentElement;
    if (root.hasAttribute(IDLE)) root.removeAttribute(IDLE);
    clearTimeout(S.idle);
    S.idle = setTimeout(() => { if (S.on) root.setAttribute(IDLE, ''); }, 2500);
  }, { capture: true, passive: true });

  // ---- on-screen message ----------------------------------------------------
  let osdEl = null, osdTimer = 0;
  function osd(text) {
    if (!osdEl || !osdEl.isConnected) {
      osdEl = document.createElement('div');
      osdEl.style.cssText =
        'all:initial;position:fixed;left:50%;top:10%;transform:translateX(-50%);' +
        'z-index:2147483647;padding:6px 14px;border-radius:8px;background:rgba(0,0,0,.72);' +
        'color:#fff;font:600 15px/1.4 "Segoe UI","Yu Gothic UI",sans-serif;' +
        'pointer-events:none;visibility:visible;opacity:0;transition:opacity .2s;white-space:nowrap';
      document.documentElement.appendChild(osdEl);   // outside <body>: never hidden by fit
    }
    osdEl.textContent = text;
    osdEl.style.opacity = '1';
    clearTimeout(osdTimer);
    osdTimer = setTimeout(() => { osdEl.style.opacity = '0'; }, 900);
  }

  // A longer message from Float itself (a newer version), at the bottom, wrapped to the window.
  function notice(text) {
    if (!TOP) return;
    const el = document.createElement('div');
    el.style.cssText =
      'all:initial;position:fixed;left:0;right:0;bottom:12%;margin:0 auto;width:fit-content;max-width:88vw;' +
      'z-index:2147483647;padding:8px 14px;border-radius:8px;background:rgba(0,0,0,.8);color:#fff;' +
      'font:600 14px/1.5 "Segoe UI","Yu Gothic UI",sans-serif;text-align:center;white-space:normal;' +
      'pointer-events:none;visibility:visible;opacity:1;transition:opacity .4s';
    el.textContent = text;
    document.documentElement.appendChild(el);
    setTimeout(() => { el.style.opacity = '0'; }, 8000);
    setTimeout(() => el.remove(), 8600);
  }

  // ---- the video's progress, for the VR load measurement (#13) -----------
  // The playing video here (else the first), as numbers only; then the same
  // asked of the child frames (the YouTube player is in one).
  function stats() {
    const vs = [...document.querySelectorAll('video')];
    const v = vs.find((x) => !x.paused && x.readyState >= 2) || vs[0];
    if (v) {
      const q = v.getVideoPlaybackQuality ? v.getVideoPlaybackQuality() : {};
      send('vstats:' + [(v.currentTime || 0).toFixed(2), q.totalVideoFrames | 0, q.droppedVideoFrames | 0,
        v.videoWidth | 0, v.videoHeight | 0, v.paused ? 1 : 0].join(','));
    }
    for (let i = 0; i < window.frames.length; i++) {
      try { window.frames[i].postMessage({ __float: 'down', cmd: 'stats' }, '*'); } catch (_) { /* gone */ }
    }
  }

  // ---- drawn again (#13 P1) ----------------------------------------------
  // FloatVR hides a page nobody sees in VR. Shown again, two animation frames
  // after it is visible it has been drawn: Float copies the window to VR from
  // then on, not the empty window it may capture in between.
  if (TOP) {
    document.addEventListener('visibilitychange', () => {
      if (document.visibilityState === 'visible') requestAnimationFrame(() => requestAnimationFrame(() => send('vdrawn')));
    });
  }

  Object.defineProperty(window, '__float', {
    value: Object.freeze({
      fit: (on, wait, request) => fit(!!on, !!wait, request),
      notice: (text) => notice(String(text)),
      state: () => ({ on: S.on, target: S.el ? S.el.tagName : null, slow: slow.on }),
      stats: () => stats(),
    }),
  });
})();
