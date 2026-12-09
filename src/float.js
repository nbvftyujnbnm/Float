// Float: injected into every frame of every page (browser.cpp).
// Idle cost is a few event listeners; work happens only on request.
(() => {
  'use strict';
  if (window.__float) return;

  const HWONLY = /*{{HWONLY}}*/false;  // HardwareDecodeOnly in Float.ini (set by browser.cpp)
  const TOP = window === window.top;

  // ---- codec choice -------------------------------------------------------
  // Video sites stream VP9 or AV1 whenever the browser says it can play them.
  // Where the GPU has no decoder for those, the CPU decodes every frame: the
  // biggest cost of playback on a laptop. Float asks Chromium which of them
  // the GPU decodes (MediaCapabilities "powerEfficient") and tells the page
  // the others are unsupported, so the site sends H.264, which every laptop
  // GPU decodes. Until the answer is in (a few ms), they count as not
  // hardware-decoded. Only the questions change: a file the page plays
  // directly still plays whatever its codec.
  if (HWONLY) {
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
    if (decodingInfo) {
      probe('av1', 'video/mp4; codecs="av01.0.08M.08"');
      probe('vp9', 'video/webm; codecs="vp09.00.40.08"');
    }
    const blocked = (t) => {
      if (typeof t !== 'string' || !/codecs\s*=/i.test(t)) return false;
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
      return blocked(c && c.video && c.video.contentType)
        ? Promise.resolve({ configuration: c, supported: false, smooth: false, powerEfficient: false })
        : o.call(this, c);
    });
  }

  // ---- forward buffer limit ------------------------------------------------
  // Streaming players keep appending video far ahead of the playhead
  // (Niconico: 3 minutes), all of it held in the page's memory. Past AHEAD
  // seconds, appendBuffer answers QuotaExceededError, exactly as Chromium
  // does when its own buffer is full; players handle that by lowering their
  // buffer goal and retrying later.
  const AHEAD = /*{{AHEAD}}*/0;  // BufferAhead in Float.ini (set by browser.cpp)
  if (AHEAD > 0 && window.SourceBuffer) {
    const SB = SourceBuffer.prototype;
    const append = SB.appendBuffer;
    // Position of the MSE-fed videos: the playing ones if any, else the
    // paused ones (players fill the buffer before playback starts too).
    const playhead = () => {
      let play = null, all = null;
      for (const v of document.querySelectorAll('video')) {
        if (!v.src || !v.src.startsWith('blob:')) continue;
        const t = v.currentTime;
        all = all === null ? t : Math.min(all, t);
        if (!v.paused) play = play === null ? t : Math.min(play, t);
      }
      return play !== null ? play : all;
    };
    SB.appendBuffer = function appendBuffer(data) {
      try {
        const t = playhead();
        const b = this.buffered;
        if (t !== null) {
          for (let i = 0; i < b.length; i++) {
            if (b.start(i) <= t + 0.5 && b.end(i) > t && b.end(i) - t > AHEAD) {
              throw new DOMException('Float: buffer ahead limit', 'QuotaExceededError');
            }
          }
        }
      } catch (e) {
        if (e instanceof DOMException && e.name === 'QuotaExceededError') throw e;
      }
      return append.call(this, data);
    };
  }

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
  const RELAY = /^(?:drag|menu|grow|shrink|fit:[01]|aspect:\d{1,5}:\d{1,5})$/;

  window.addEventListener('message', (e) => {
    const d = e.data;
    if (!d || typeof d !== 'object' || typeof d.__float !== 'string') return;
    e.stopImmediatePropagation();
    if (d.__float === 'up') {
      if (!isChild(e.source) || typeof d.msg !== 'string' || !RELAY.test(d.msg)) return;
      if (S.frame && e.source === S.frame && d.msg === 'fit:0') { stop(); }
      send(d.msg);
    } else if (d.__float === 'down' && e.source === window.parent) {
      if (d.cmd === 'fit') fit(!!d.on, true);
      else if (d.cmd === 'key' && typeof d.key === 'string' && S.on) media(d.key);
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
    on: false, el: null, video: null, frame: null, chain: [],
    controls: false, aspect: '', tries: 0, retry: 0, timer: 0, lost: 0, idle: 0,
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
    if (a !== S.aspect) { S.aspect = a; send(a); }
  }

  function apply(el) {
    release();
    S.el = el;
    S.video = el.tagName === 'VIDEO' ? el : null;
    S.frame = el.tagName === 'IFRAME' ? el.contentWindow : null;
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
    if (S.video) {
      S.controls = S.video.controls;
      S.video.controls = true;   // native controls: seek bar, volume, etc.
      S.video.addEventListener('resize', onVideoSize);
      S.video.addEventListener('loadedmetadata', onVideoSize);
      S.aspect = '';
      onVideoSize();
      send('fit:1');
    } else if (S.frame) {
      S.frame.postMessage({ __float: 'down', cmd: 'fit', on: true }, '*');
    }
  }

  function release() {
    if (S.video) {
      S.video.controls = S.controls;
      S.video.removeEventListener('resize', onVideoSize);
      S.video.removeEventListener('loadedmetadata', onVideoSize);
    }
    if (S.frame) {
      try { S.frame.postMessage({ __float: 'down', cmd: 'fit', on: false }, '*'); } catch (_) {}
    }
    if (S.el) S.el.removeAttribute(TARGET);
    for (const n of S.chain) n.removeAttribute(CHAIN);
    document.documentElement.removeAttribute(FIT);
    document.documentElement.removeAttribute(IDLE);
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
  }

  // Keeps following the page: players get replaced, SPAs swap documents.
  function tick() {
    if (!S.on) return;
    const el = S.el;
    if (el && el.isConnected && el.getClientRects().length) {
      S.lost = 0;
      adopt(document, DOC_CSS);   // some pages reset adoptedStyleSheets
      if (!document.documentElement.hasAttribute(FIT)) document.documentElement.setAttribute(FIT, '');
      if (S.video && !S.video.controls) S.video.controls = true;
      return;
    }
    const next = pick();
    if (next) { apply(next); return; }
    if (++S.lost > 5) { stop(); send('fit:0'); }
  }

  function attempt(wait) {
    if (!S.on) return;
    const el = pick();
    if (el) {
      apply(el);
      if (!S.timer) S.timer = setInterval(tick, 1000);
      return;
    }
    if (wait && ++S.tries < 25) { S.retry = setTimeout(() => attempt(true), 400); return; }
    stop();
    if (TOP) osd('動画が見つかりません');
    send('fit:0');
  }

  function fit(on, wait) {
    if (!on) { stop(); return; }
    clearTimeout(S.retry);
    S.on = true;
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

  Object.defineProperty(window, '__float', {
    value: Object.freeze({
      fit: (on, wait) => fit(!!on, !!wait),
      state: () => ({ on: S.on, target: S.el ? S.el.tagName : null }),
    }),
  });
})();
