// Runs src/float.js in headless Chromium against local test pages served
// from two origins (cross-origin iframe case). Usage: node tests/fit/run.js
const { chromium } = require('playwright');
const fs = require('fs');
const http = require('http');
const path = require('path');

const ROOT = path.resolve(__dirname, '../..');
const FLOAT_JS = fs.readFileSync(path.join(ROOT, 'src/float.js'), 'utf8');
const OUT = process.env.FIT_SCREENSHOTS || '';
const shot = (page, name) => OUT ? page.screenshot({ path: path.join(OUT, name) }) : null;

// selftest.html comes from src/, the rest from tests/fit/site/.
function serve(port) {
  const server = http.createServer((req, res) => {
    const name = path.basename(new URL(req.url, 'http://x').pathname);
    const file = name === 'selftest.html' ? path.join(ROOT, 'src', name) : path.join(__dirname, 'site', name);
    if (!fs.existsSync(file)) { res.writeHead(404); res.end(); return; }
    const type = name.endsWith('.css') ? 'text/css' : name.endsWith('.webm') ? 'video/webm' : 'text/html; charset=utf-8';
    const headers = { 'Content-Type': type };
    // csp.html: inline <style> is forbidden, Float must still be able to style the page.
    if (name === 'csp.html') headers['Content-Security-Policy'] = "style-src 'self'; script-src 'self' 'unsafe-inline'";
    res.writeHead(200, headers);
    fs.createReadStream(file).pipe(res);
  });
  return new Promise((ok) => server.listen(port, '127.0.0.1', () => ok(server)));
}

const STUB = `if (window === window.top) { window.__msgs = []; window.chrome = window.chrome || {};
  window.chrome.webview = { postMessage: (m) => window.__msgs.push(m) }; }`;
const results = [];
const check = (name, cond, detail) => { results.push({ name, pass: !!cond, detail }); };
const sleep = (ms) => new Promise(r => setTimeout(r, ms));

(async () => {
  const servers = [await serve(8801), await serve(8802)];
  const browser = await chromium.launch({ args: ['--autoplay-policy=no-user-gesture-required'] });
  const ctx = await browser.newContext({ viewport: { width: 640, height: 360 } });
  await ctx.addInitScript(STUB);
  await ctx.addInitScript(FLOAT_JS);
  const page = await ctx.newPage();
  page.on('pageerror', e => console.log('PAGEERROR', e.message));
  const fit = (wait = false) => page.evaluate(wait => __float.fit(true, wait, '1'), wait);

  const fitState = `(() => { const t = document.querySelector('[data-float-target]');
    const r = t ? t.getBoundingClientRect() : null; const hdr = document.querySelector('header');
    return { target: t && t.tagName, rect: r && [r.left, r.top, r.width, r.height], vp: [innerWidth, innerHeight],
      hit: (document.elementFromPoint(innerWidth/2, innerHeight/2) || {}).tagName,
      header: hdr && getComputedStyle(hdr).visibility, msgs: window.__msgs, controls: t && t.controls,
      fitAttr: document.documentElement.hasAttribute('data-float-fit') }; })()`;
  const full = (s) => s.rect && Math.abs(s.rect[0]) < 1 && Math.abs(s.rect[1]) < 1 && Math.abs(s.rect[2] - s.vp[0]) < 1 && Math.abs(s.rect[3] - s.vp[1]) < 1;

  // 1. plain page with transformed / translucent / overflow-hidden ancestors + overlay
  await page.goto('http://127.0.0.1:8801/selftest.html'); await sleep(800);
  check('basic: page css has transform trap', await page.evaluate(() => getComputedStyle(document.querySelector('.player')).transform !== 'none'));
  await fit(); await sleep(300);
  let s = await page.evaluate(fitState);
  check('basic: video fills viewport', full(s) && s.target === 'VIDEO', s);
  check('basic: video is top hit target', s.hit === 'VIDEO', s.hit);
  check('basic: rest hidden', s.header === 'hidden', s.header);
  check('basic: native controls on', s.controls === true, s.controls);
  check('basic: messages', s.msgs.includes('1:fit:1') && s.msgs.includes('1:aspect:960:720'), s.msgs);
  await shot(page, 'basic-fit.png');
  // Float's notice (a newer version): shown over the fitted video, wrapped, not in the way of clicks
  await page.setViewportSize({ width: 320, height: 180 });
  await page.evaluate(() => __float.notice('Float の新しいバージョン v2.0.0-beta.2 があります（右クリックのメニューから）'));
  const note = await page.evaluate(() => {
    const el = [...document.documentElement.children].find(e => e.textContent.includes('v2.0.0-beta.2'));
    if (!el) return null;
    const r = el.getBoundingClientRect();
    return { visible: getComputedStyle(el).visibility === 'visible' && getComputedStyle(el).opacity === '1',
      pe: getComputedStyle(el).pointerEvents, left: r.left, right: r.right, bottom: r.bottom, lines: Math.round(r.height / 21),
      vw: innerWidth, vh: innerHeight, hit: (document.elementFromPoint(r.left + r.width / 2, r.top + r.height / 2) || {}).tagName };
  });
  check('notice: visible over the fitted video, inside a 320 px window (wrapped)', note && note.visible &&
    note.left >= 0 && note.right <= note.vw && note.bottom < note.vh && note.lines >= 2, note);
  check('notice: clicks go through to the page', note && note.pe === 'none' && note.hit === 'VIDEO', note);
  await page.setViewportSize({ width: 640, height: 360 }); await sleep(300);
  // keyboard while fitted
  const vol0 = await page.evaluate(() => { const v = document.querySelector('video'); v.volume = 0.5; return v.volume; });
  await page.keyboard.press('ArrowUp');
  const vol1 = await page.evaluate(() => document.querySelector('video').volume);
  check('keys: ArrowUp raises volume', Math.abs(vol1 - 0.55) < 0.001, [vol0, vol1]);
  await page.keyboard.press('Space');
  const paused = await page.evaluate(() => document.querySelector('video').paused);
  check('keys: Space pauses', paused === true, paused);
  await page.keyboard.press('k');
  const paused2 = await page.evaluate(() => document.querySelector('video').paused);
  check('keys: k resumes', paused2 === false, paused2);
  // unfit
  await page.evaluate(() => __float.fit(false)); await sleep(200);
  s = await page.evaluate(fitState);
  const left = await page.evaluate(() => document.querySelectorAll('[data-float-chain],[data-float-target]').length);
  check('unfit: restored', !s.fitAttr && s.header === 'visible' && left === 0 &&
    (await page.evaluate(() => document.querySelector('video').controls)) === false, { s, left });
  // keys are not intercepted when not fitted
  await page.evaluate(() => { window.__k = 0; document.addEventListener('keydown', () => window.__k++); });
  await page.keyboard.press('ArrowUp');
  check('unfit: page keeps its keys', (await page.evaluate(() => window.__k)) === 1);
  // a text field clicked is reported to Float (SteamVR's keyboard, when the click came from the laser)
  await page.evaluate(() => {
    window.__msgs = [];
    const d = document.createElement('div');
    d.innerHTML = '<input id=vt value="lofi"><input id=vp type=password value=x><textarea id=va>a\nb</textarea>' +
      '<input id=vc type=checkbox><input id=vr value=r readonly>';
    d.style.cssText = 'position:fixed;left:0;top:0;z-index:2147483647;background:#fff';
    document.body.appendChild(d);
  });
  for (const id of ['#vt', '#vp', '#va', '#vc', '#vr']) await page.click(id);
  await page.evaluate(() => document.getElementById('vt').click());  // not trusted: not reported
  const edits = await page.evaluate(() => { const e = window.__msgs.filter(m => m.startsWith('edit:'));
    document.getElementById('vt').parentNode.remove(); return e; });
  check('edit: text fields clicked are reported, not passwords, checkboxes or read-only',
    JSON.stringify(edits) === JSON.stringify(['edit:1:lofi', 'edit:0:a\nb']), edits);

  await page.evaluate(() => {
    window.__msgs = [];
    document.querySelector('video').style.setProperty('width', '300px', 'important');
  });
  await fit();
  s = await page.evaluate(fitState);
  check('inline layout conflict: restores the page and reports failure',
    !s.fitAttr && s.header === 'visible' && s.msgs.includes('1:fit:0') && !s.msgs.includes('1:fit:1'), s);

  const setVideoWidth = (width) => page.evaluate(width => {
    document.querySelector('video').style.setProperty('width', width, 'important');
  }, width);
  await setVideoWidth('');
  await fit();
  await setVideoWidth('300px');
  await sleep(1300);
  await setVideoWidth('');
  s = await page.evaluate(fitState);
  check('fit: tolerates a short layout change', s.fitAttr && full(s), s);
  await sleep(1200);
  await setVideoWidth('300px');
  await page.waitForFunction(() => !document.documentElement.hasAttribute('data-float-fit'),
    null, {timeout: 5500});
  s = await page.evaluate(fitState);
  check('fit: persistent layout conflict restores the page', !s.fitAttr && s.header === 'visible', s);

  // 2. cross-origin iframe holding the video
  await page.goto('http://127.0.0.1:8801/parent.html'); await sleep(1200);
  await fit(); await sleep(1500);
  s = await page.evaluate(fitState);
  const frame = page.frames().find(f => f.url().includes(':8802'));
  const fs2 = frame && await frame.evaluate(fitState);
  check('iframe: iframe fills viewport + hit', full(s) && s.target === 'IFRAME' && s.hit === 'IFRAME', s);
  check('iframe: child video fills iframe + hit', fs2 && full(fs2) && fs2.target === 'VIDEO' && fs2.hit === 'VIDEO', fs2);
  check('iframe: relayed messages', s.msgs.includes('1:fit:1') && s.msgs.some(m => m.startsWith('1:aspect:')), s.msgs);
  await shot(page, 'iframe-fit.png');
  // key forwarded from top to child
  await page.evaluate(() => document.body.focus());
  const pv0 = await frame.evaluate(() => document.querySelector('video').paused);
  await page.evaluate(() => window.dispatchEvent(new KeyboardEvent('keydown', { key: ' ', bubbles: true })));
  await sleep(200);
  const pv1 = await frame.evaluate(() => document.querySelector('video').paused);
  check('iframe: key forwarded to child', pv0 === false && pv1 === true, [pv0, pv1]);
  await frame.goto(frame.url() + '?reload');
  await frame.waitForFunction(() => window.__float?.state().target === 'VIDEO');
  const reloaded = await frame.evaluate(fitState);
  check('iframe: reapplies fit after child navigation', full(reloaded) && reloaded.hit === 'VIDEO', reloaded);
  await page.evaluate(() => __float.fit(false)); await sleep(300);
  const childLeft = await frame.evaluate(() => document.documentElement.hasAttribute('data-float-fit'));
  check('iframe: unfit propagates', !childLeft, childLeft);

  await page.goto('http://127.0.0.1:8801/parent.html');
  await page.evaluate(() => {
    const child = document.querySelector('iframe');
    child.setAttribute('sandbox', '');
    child.srcdoc = '<!doctype html><p>Sandboxed player</p>';
    window.__msgs = [];
  });
  await fit();
  await page.waitForFunction(() => window.__msgs.includes('1:fit:1'), null, {timeout: 16000});
  s = await page.evaluate(fitState);
  check('sandboxed iframe: fits outer box without a child response',
    s.target === 'IFRAME' && full(s) && !s.msgs.includes('1:fit:0'), s);
  await page.evaluate(() => __float.fit(false));

  // 3. video in open shadow DOM under transformed hosts
  await page.goto('http://127.0.0.1:8801/shadow.html'); await sleep(800);
  await fit(); await sleep(300);
  const sh = await page.evaluate(() => { const v = document.getElementById('host').shadowRoot.querySelector('video');
    const r = v.getBoundingClientRect(); return { rect: [r.left, r.top, r.width, r.height], vp: [innerWidth, innerHeight], target: v.hasAttribute('data-float-target') ? 'VIDEO' : null, vis: getComputedStyle(v).visibility, hit: document.elementFromPoint(innerWidth/2, innerHeight/2).id,
      header: getComputedStyle(document.querySelector('header')).visibility }; });
  check('shadow: video fills viewport + visible', full(sh) && sh.target === 'VIDEO' && sh.header === 'hidden' && sh.vis === 'visible' && sh.hit === 'host', sh);
  await shot(page, 'shadow-fit.png');

  // 4. strict CSP (style-src 'self') must not block the fit stylesheet
  await page.goto('http://127.0.0.1:8801/csp.html'); await sleep(800);
  await fit(); await sleep(300);
  s = await page.evaluate(fitState);
  check('csp: still fits + hit', full(s) && s.header === 'hidden' && s.hit === 'VIDEO', s);
  check('csp: page css applied (transform trap present)', await page.evaluate(() => getComputedStyle(document.querySelector('.player'), null).overflow === 'hidden'));

  // 5. wait mode finds a late video; 6. no video reports fit:0
  await page.goto('http://127.0.0.1:8801/late.html');
  await fit(true); await sleep(2500);
  s = await page.evaluate(fitState);
  check('late: waits for video', full(s) && s.hit === 'VIDEO' && s.msgs.includes('1:fit:1'), s);
  await page.goto('http://127.0.0.1:8801/novideo.html');
  await fit(); await sleep(300);
  s = await page.evaluate(fitState);
  check('none: reports fit:0', s.msgs.includes('1:fit:0') && !s.fitAttr, s);
  await shot(page, 'novideo.png');

  // 7. gestures: Alt+drag / Alt+wheel / Shift+right-click post messages and are swallowed
  await page.evaluate(() => { window.__seen = 0; document.addEventListener('mousedown', (e) => { if (e.button === 0) window.__seen++; }); document.addEventListener('contextmenu', () => window.__seen++); });
  await page.keyboard.down('Alt'); await page.mouse.move(100, 100); await page.mouse.down(); await page.mouse.up();
  await page.mouse.wheel(0, -100); await sleep(100); await page.keyboard.up('Alt');
  await page.keyboard.down('Shift'); await page.mouse.click(100, 100, { button: 'right' }); await page.keyboard.up('Shift');
  s = await page.evaluate(() => ({ msgs: window.__msgs, seen: window.__seen }));
  check('gestures: drag/grow/menu sent, page not notified', s.msgs.includes('drag') && s.msgs.includes('grow') && s.msgs.includes('menu') && s.seen === 0, s);

  // 8. HardwareDecodeOnly: headless Chromium has no GPU video decoder, so VP9 /
  //    AV1 must be reported as unsupported; H.264 fallback and audio untouched
  const codecProbe = async (pg) => pg.evaluate(async () => {
    const t = (c) => MediaSource.isTypeSupported(c);
    const di = await navigator.mediaCapabilities.decodingInfo({ type: 'media-source',
      video: { contentType: 'video/webm; codecs="vp09.00.10.08"', width: 1280, height: 720, bitrate: 2e6, framerate: 30 } });
    return { vp9: t('video/webm; codecs="vp9"'), vp09: t('video/webm; codecs="vp09.00.10.08"'),
      av1: t('video/mp4; codecs="av01.0.05M.08"'), vp8: t('video/webm; codecs="vp8"'),
      opus: t('audio/webm; codecs="opus"'), canPlay: document.createElement('video').canPlayType('video/webm; codecs="vp9"'),
      decoding: di.supported };
  });
  const plain = await codecProbe(page);
  check('codec: default leaves VP9 alone', plain.vp9 && plain.vp09 && plain.decoding, plain);
  const ctx2 = await browser.newContext({ viewport: { width: 640, height: 360 } });
  await ctx2.addInitScript(STUB);
  await ctx2.addInitScript(FLOAT_JS.replace('/*{{HWONLY}}*/false', 'true'));
  const p2 = await ctx2.newPage();
  await p2.goto('http://127.0.0.1:8801/selftest.html'); await sleep(300);
  const hwInfo = await p2.evaluate(async () => {
    const r = await MediaCapabilities.prototype.decodingInfo.call(navigator.mediaCapabilities, { type: 'media-source',
      video: { contentType: 'video/webm; codecs="vp8"', width: 640, height: 360, bitrate: 1e6, framerate: 30 } });
    return r.supported; });
  const h = await codecProbe(p2);
  check('codec: hw-only hides VP9/AV1 without a GPU decoder', !h.vp9 && !h.vp09 && !h.av1 && h.canPlay === '' && !h.decoding, h);
  check('codec: hw-only keeps VP8, Opus and other queries', h.vp8 && h.opus && hwInfo, h);
  await ctx2.close();

  // 8b. MaxVideoHeight: streams taller than the cap are "unsupported", others untouched
  const ctx2b = await browser.newContext({ viewport: { width: 640, height: 360 } });
  await ctx2b.addInitScript(STUB);
  await ctx2b.addInitScript(FLOAT_JS.replace('/*{{MAXH}}*/0', '720'));
  const p2b = await ctx2b.newPage();
  await p2b.goto('http://127.0.0.1:8801/selftest.html'); await sleep(300);
  const cap = await p2b.evaluate(async () => {
    const ts = (t) => MediaSource.isTypeSupported(t);
    const di = async (w, h) => (await navigator.mediaCapabilities.decodingInfo({ type: 'media-source',
      video: { contentType: 'video/webm; codecs="vp8"', width: w, height: h, bitrate: 1e6, framerate: 30 } })).supported;
    return {
      h1080: ts('video/webm; codecs="vp8"; width=1920; height=1080'),
      h720: ts('video/webm; codecs="vp8"; width=1280; height=720'),
      portrait1080: ts('video/webm; codecs="vp8"; width=1080; height=1920'),
      portrait720: ts('video/webm; codecs="vp8"; width=720; height=1280'),
      plain: ts('video/webm; codecs="vp8"'),
      di1080: await di(1920, 1080), di720: await di(1280, 720),
    };
  });
  check('cap: 1080p hidden (MSE and MediaCapabilities), 720p and plain queries kept',
    !cap.h1080 && cap.h720 && !cap.portrait1080 && cap.portrait720 && cap.plain && !cap.di1080 && cap.di720, cap);
  await ctx2b.close();

  // 10. ThrottleInFit: hidden page's animation frames run about once a second while fitted
  for (const throttle of [false, true]) {
    const c4 = await browser.newContext();
    await c4.addInitScript(STUB);
    await c4.addInitScript(throttle ? FLOAT_JS.replace('/*{{THROTTLE}}*/false', 'true') : FLOAT_JS);
    const p4 = await c4.newPage();
    await p4.goto('http://127.0.0.1:8801/selftest.html'); await sleep(500);
    await p4.evaluate(() => {
      window.__raf = 0;
      const loop = () => { window.__raf++; requestAnimationFrame(loop); };
      requestAnimationFrame(loop);
    });
    const count = async (ms) => {
      await p4.evaluate(() => { window.__raf = 0; });
      await sleep(ms);
      return p4.evaluate(() => window.__raf);
    };
    const before = await count(1000);
    await p4.evaluate(() => __float.fit(true, false, '1')); await sleep(200);
    const fitted = await count(2500);
    const cancelled = await p4.evaluate(() => new Promise((done) => {
      let ran = false;
      cancelAnimationFrame(requestAnimationFrame(() => { ran = true; }));
      setTimeout(() => done(!ran), 1500);
    }));
    const state = await p4.evaluate(() => __float.state());
    await p4.evaluate(() => __float.fit(false)); await sleep(200);
    const after = await count(1000);
    if (throttle) {
      check('raf: throttle on: about 1/s while fitted, full rate before and after',
        before > 20 && fitted >= 1 && fitted <= 4 && after > 20 && state.slow === true, { before, fitted, after, state });
      check('raf: throttle on: cancelAnimationFrame still cancels', cancelled, cancelled);
    } else {
      check('raf: throttle off: full rate while fitted', before > 20 && fitted > 50 && state.slow === false, { before, fitted, state });
    }
    await c4.close();
  }

  // 9. BufferAhead: past the limit, appendBuffer fails like a full buffer (QuotaExceededError)
  const clip = path.join(__dirname, 'site', 'clip.webm');
  let ffmpegOk = fs.existsSync(clip);
  if (!ffmpegOk) {
    ffmpegOk = require('child_process').spawnSync('ffmpeg', ['-hide_banner', '-loglevel', 'error', '-y',
      '-f', 'lavfi', '-i', 'testsrc2=size=320x180:rate=15', '-t', '20', '-c:v', 'libvpx', '-b:v', '200k', clip]).status === 0;
  }
  if (!ffmpegOk) {
    console.log('SKIP buffer limit tests (no ffmpeg)');
  } else {
    for (const [ahead, want, q] of [
      [0, 'appended', ''], [10, 'QuotaExceededError', ''],
      [10, 'QuotaExceededError', '?paused'], [10, 'appended', '?two']
    ]) {
      const c3 = await browser.newContext();
      await c3.addInitScript(STUB);
      await c3.addInitScript(FLOAT_JS.replace('/*{{AHEAD}}*/0', String(ahead)));
      const p3 = await c3.newPage();
      await p3.goto('http://127.0.0.1:8801/mse.html' + q);
      await p3.waitForFunction(() => window.__mse && window.__mse.state !== 'start', null, { timeout: 15000 }).catch(() => {});
      const m = await p3.evaluate(() => window.__mse);
      check(`buffer: ahead=${ahead}${q} -> ${want}`, m.state === want, m);
      await c3.close();
    }
  }

  // 11. YouTubeClean: on youtube.com pages, ad slots and Shorts shelves are hidden
  //     and resting the mouse on a thumbnail starts no preview; clicks still work.
  const YT_PAGE = `<!doctype html><body style="margin:0">
    <ytd-ad-slot-renderer id="ad" style="display:block;height:50px">ad</ytd-ad-slot-renderer>
    <ytd-reel-shelf-renderer id="shorts" style="display:block;height:50px">shorts</ytd-reel-shelf-renderer>
    <ytd-rich-item-renderer style="display:block"><ytd-thumbnail id="thumb"
      style="display:block;width:200px;height:120px;background:#333"></ytd-thumbnail></ytd-rich-item-renderer>
    <div id="other" style="width:200px;height:50px">other</div>
    <script>
      window.hovers = 0; window.clicks = 0; window.otherHovers = 0;
      thumb.addEventListener('mouseenter', () => hovers++);
      thumb.addEventListener('pointerover', () => hovers++);
      thumb.addEventListener('click', () => clicks++);
      other.addEventListener('mouseenter', () => otherHovers++);
    </script></body>`;
  for (const clean of [false, true]) {
    const c5 = await browser.newContext();
    await c5.route('https://www.youtube.com/**', (r) => r.fulfill({ contentType: 'text/html', body: YT_PAGE }));
    await c5.addInitScript(STUB);
    await c5.addInitScript(clean ? FLOAT_JS.replace('/*{{YTCLEAN}}*/false', 'true') : FLOAT_JS);
    const p5 = await c5.newPage();
    await p5.goto('https://www.youtube.com/');
    const box = await p5.locator('#thumb').boundingBox();
    await p5.mouse.move(box.x + 50, box.y + 50);
    await p5.mouse.move(box.x + 60, box.y + 60);
    await p5.mouse.click(box.x + 60, box.y + 60);
    const ob = await p5.locator('#other').boundingBox();
    await p5.mouse.move(ob.x + 10, ob.y + 10);
    const r = await p5.evaluate(() => ({
      hovers, clicks, otherHovers,
      ad: getComputedStyle(document.getElementById('ad')).display,
      shorts: getComputedStyle(document.getElementById('shorts')).display,
    }));
    if (clean) {
      check('youtube clean: ads and Shorts shelves hidden', r.ad === 'none' && r.shorts === 'none', r);
      check('youtube clean: no hover events on thumbnails, clicks work', r.hovers === 0 && r.clicks === 1, r);
      check('youtube clean: hover elsewhere untouched', r.otherHovers === 1, r);
    } else {
      check('youtube clean off: page unchanged', r.ad === 'block' && r.hovers >= 2 && r.clicks === 1, r);
    }
    await c5.close();
  }
  {  // other sites are never touched
    const c6 = await browser.newContext();
    await c6.route('https://example.com/**', (r) => r.fulfill({ contentType: 'text/html', body: YT_PAGE }));
    await c6.addInitScript(STUB);
    await c6.addInitScript(FLOAT_JS.replace('/*{{YTCLEAN}}*/false', 'true'));
    const p6 = await c6.newPage();
    await p6.goto('https://example.com/');
    const box = await p6.locator('#thumb').boundingBox();
    await p6.mouse.move(box.x + 50, box.y + 50);
    const r = await p6.evaluate(() => ({ hovers, ad: getComputedStyle(document.getElementById('ad')).display }));
    check('youtube clean: other sites untouched', r.ad === 'block' && r.hovers >= 1, r);
    await c6.close();
  }

  // 12. Float's light YouTube page (ythome.html): lists what YouTube's API answers,
  //     old and new renderers alike, without ads or Shorts; more on request.
  {
    const LIGHT = fs.readFileSync(path.join(ROOT, 'src/ythome.html'), 'utf8');
    const vr = (id, title) => ({ videoRenderer: { videoId: id, title: { runs: [{ text: title }] },
      ownerText: { runs: [{ text: 'ch', navigationEndpoint: { browseEndpoint: { browseId: 'UC0123456789012345678901',
        canonicalBaseUrl: '/@ch' } } }] }, lengthText: { simpleText: '3:21' },
      shortViewCountText: { simpleText: '1万 回視聴' }, publishedTimeText: { simpleText: '1 日前' } } });
    const lockup = (id, title) => ({ lockupViewModel: { contentId: id, contentType: 'LOCKUP_CONTENT_TYPE_VIDEO',
      contentImage: { thumbnailViewModel: { overlays: [{ thumbnailBottomOverlayViewModel: { badges: [
        { thumbnailBadgeViewModel: { text: '10:00' } }] } }] } },
      metadata: { lockupMetadataViewModel: { title: { content: title }, metadata: { contentMetadataViewModel: {
        metadataRows: [{ metadataParts: [{ text: { content: 'ch2' } }] },
                       { metadataParts: [{ text: { content: '5 回視聴' } }, { text: { content: '2 日前' } }] }] } } } } } });
    const first = { contents: { twoColumnSearchResultsRenderer: { primaryContents: { sectionListRenderer: { contents: [
      { itemSectionRenderer: { contents: [
        { adSlotRenderer: { videoRenderer: { videoId: 'adadadadada', title: { simpleText: 'AD' } } } },
        vr('aaaaaaaaaaa', 'one'), lockup('bbbbbbbbbbb', 'two'),
        { reelShelfRenderer: { items: [vr('shortshorts', 'short')] } },
        { playlistRenderer: { playlistId: 'PLxyz123', title: { simpleText: 'list' }, videoCount: '12',
          navigationEndpoint: { watchEndpoint: { videoId: 'ccccccccccc' } } } },
        vr('aaaaaaaaaaa', 'one again') ] } },
      { continuationItemRenderer: { continuationEndpoint: { continuationCommand: { token: 'TOKEN1' } } } } ] } } } } };
    const second = { onResponseReceivedCommands: [{ appendContinuationItemsAction: { continuationItems: [
      { itemSectionRenderer: { contents: [vr('ddddddddddd', 'four')] } }] } }] };
    const bodies = [];
    const c7 = await browser.newContext();
    await c7.route('https://www.youtube.com/**', async (r) => {
      const u = r.request().url();
      if (u.includes('/youtubei/v1/search')) {
        const b = JSON.parse(r.request().postData());
        bodies.push(b);
        return r.fulfill({ contentType: 'application/json', body: JSON.stringify(b.continuation ? second : first) });
      }
      if (u.includes('/_float/home')) return r.fulfill({ contentType: 'text/html', body: LIGHT });
      return r.fulfill({ contentType: 'text/html', body: 'real youtube' });
    });
    await c7.route('https://i.ytimg.com/**', (r) => r.fulfill({ status: 404, body: '' }));
    await c7.addInitScript(STUB);
    await c7.addInitScript(FLOAT_JS.replace('/*{{YTCLEAN}}*/false', 'true'));
    const p7 = await c7.newPage();
    await p7.goto('https://www.youtube.com/_float/home?q=lofi+hip+hop');
    await p7.waitForSelector('[data-float-item]', { timeout: 5000 }).catch(() => {});
    const items = () => p7.evaluate(() => [...document.querySelectorAll('[data-float-item]')].map((a) =>
      [a.querySelector('a').getAttribute('href'), a.querySelector('h3').textContent, a.querySelector('.t span')?.textContent || '',
       a.querySelector('.m').textContent, a.querySelector('.m a')?.getAttribute('href') || '']));
    const r1 = await items();
    check('light: query sent to the search API', bodies[0] && bodies[0].query === 'lofi hip hop' &&
      bodies[0].context.client.clientName === 'WEB', bodies[0]);
    check('light: videos, lockups and playlists listed once; no ads or Shorts',
      JSON.stringify(r1.map((x) => x[0])) === JSON.stringify(['https://www.youtube.com/watch?v=aaaaaaaaaaa',
        'https://www.youtube.com/watch?v=bbbbbbbbbbb', 'https://www.youtube.com/watch?v=ccccccccccc&list=PLxyz123']), r1);
    check('light: duration and metadata shown', r1[0] && r1[0][2] === '3:21' && r1[0][3] === 'ch · 1万 回視聴 · 1 日前' &&
      r1[1][2] === '10:00' && r1[1][3] === 'ch2 · 5 回視聴 · 2 日前', r1);
    check('light: channel name links to the channel in the light page', r1[0] && r1[0][4] === '/_float/home?ch=%2F%40ch', r1);
    await p7.click('#more button');
    await p7.waitForFunction(() => document.querySelectorAll('[data-float-item]').length === 4, null, { timeout: 5000 }).catch(() => {});
    const r2 = await items();
    check('light: more loads the continuation', bodies[1] && bodies[1].continuation === 'TOKEN1' && r2.length === 4 &&
      r2[3][1] === 'four', { bodies, r2 });
    // A click is remembered for "recent" (the navigation itself goes to youtube.com/watch).
    await p7.evaluate(() => { document.querySelector('[data-float-item] a').click(); });
    await p7.waitForLoadState();
    const p8 = await c7.newPage();
    await p8.goto('https://www.youtube.com/_float/home');
    const r3 = await p8.evaluate(() => ({ tabs: [...document.querySelectorAll('#tabs a')].map((a) => a.textContent),
      items: [...document.querySelectorAll('[data-float-item] h3')].map((h) => h.textContent) }));
    check('light: signed out home shows recent videos', r3.tabs.join() === '最近見た' && r3.items.join() === 'one', r3);
    await c7.close();

    // A channel: resolved to its id, its tabs offered, the videos tab listed.
    const calls = [];
    const UCID = 'UC0123456789012345678901';
    const tab = (key, title, params) => ({ tabRenderer: { title, endpoint: { browseEndpoint: { browseId: UCID, params },
      commandMetadata: { webCommandMetadata: { url: `/@ch/${key}` } } } } });
    const c8 = await browser.newContext();
    await c8.route('https://www.youtube.com/**', async (r) => {
      const u = r.request().url();
      if (u.includes('/_float/home')) return r.fulfill({ contentType: 'text/html', body: LIGHT });
      const b = r.request().postData() ? JSON.parse(r.request().postData()) : {};
      calls.push([u.split('/youtubei/v1/')[1]?.split('?')[0], b.url || b.browseId, b.params || ''].concat(b.continuation ? [b.continuation] : []));
      if (u.includes('/navigation/resolve_url'))
        return r.fulfill({ contentType: 'application/json', body: JSON.stringify({ endpoint: { browseEndpoint: { browseId: UCID } } }) });
      const top = { metadata: { channelMetadataRenderer: { title: 'Channel One' } }, contents: { twoColumnBrowseResultsRenderer: {
        tabs: [tab('featured', 'ホーム', 'P0'), tab('videos', '動画', 'P1'), tab('shorts', 'ショート', 'P2'), tab('streams', 'ライブ', 'P3')] } } };
      // As YouTube answers: the grid's continuation, and one for the "about" panel in the header.
      const grid = { contents: { twoColumnBrowseResultsRenderer: { tabs: [{ tabRenderer: { content: { richGridRenderer: { contents: [
        { richItemRenderer: { content: vr('eeeeeeeeeee', b.params === 'P3' ? 'stream' : 'upload') } },
        { continuationItemRenderer: { continuationEndpoint: { continuationCommand: { token: 'GRID' } } } }] } } } }] } },
        header: { pageHeaderRenderer: { content: { attribution: { showEngagementPanelEndpoint: { engagementPanel: {
          continuationItemRenderer: { continuationEndpoint: { continuationCommand: { token: 'ABOUT' } } } } } } } } } };
      const page2 = { onResponseReceivedActions: [{ appendContinuationItemsAction: { continuationItems: [
        { richItemRenderer: { content: vr('fffffffffff', 'older') } }] } }] };
      if (b.continuation) return r.fulfill({ contentType: 'application/json', body: JSON.stringify(b.continuation === 'GRID' ? page2 : { about: 1 }) });
      return r.fulfill({ contentType: 'application/json', body: JSON.stringify(b.params ? grid : top) });
    });
    await c8.route('https://i.ytimg.com/**', (r) => r.fulfill({ status: 404, body: '' }));
    await c8.addInitScript(STUB);
    const p9 = await c8.newPage();
    await p9.goto('https://www.youtube.com/_float/home?ch=/@ch');
    await p9.waitForSelector('[data-float-item]', { timeout: 5000 }).catch(() => {});
    const r4 = await p9.evaluate(() => ({ name: document.querySelector('h2.ch')?.textContent, title: document.title,
      tabs: [...document.querySelectorAll('#tabs a')].map((a) => [a.textContent, a.getAttribute('href'), a.className]),
      items: [...document.querySelectorAll('[data-float-item] h3')].map((h) => h.textContent),
      by: document.querySelector('[data-float-item] .m')?.textContent }));
    check('light channel: resolved, named, videos tab listed', r4.name === 'Channel One' && r4.items.join() === 'upload' &&
      JSON.stringify(calls.slice(0, 3)) === JSON.stringify([['navigation/resolve_url', 'https://www.youtube.com/@ch', ''],
        ['browse', UCID, ''], ['browse', UCID, 'P1']]), { r4, calls });
    check('light channel: only video tabs offered', JSON.stringify(r4.tabs) === JSON.stringify([
      ['動画', '/_float/home?ch=%2F%40ch&tab=videos', 'on'], ['ライブ', '/_float/home?ch=%2F%40ch&tab=streams', '']]), r4.tabs);
    check('light channel: own name not repeated on its videos', r4.by === '1万 回視聴 · 1 日前', r4.by);
    await p9.click('#more button');
    await p9.waitForFunction(() => document.querySelectorAll('[data-float-item]').length === 2, null, { timeout: 5000 }).catch(() => {});
    const more2 = await p9.evaluate(() => [...document.querySelectorAll('[data-float-item] h3')].map((h) => h.textContent).join());
    check('light channel: more continues the list, not the header', more2 === 'upload,older' &&
      calls.some((c) => c[0] === 'browse' && c[3] === 'GRID') && !JSON.stringify(calls).includes('ABOUT'), { more2, calls });
    await p9.goto('https://www.youtube.com/_float/home?ch=%2F%40ch&tab=streams');
    await p9.waitForSelector('[data-float-item]', { timeout: 5000 }).catch(() => {});
    const r5 = await p9.evaluate(() => [...document.querySelectorAll('[data-float-item] h3')].map((h) => h.textContent).join());
    check('light channel: streams tab', r5 === 'stream', r5);
    await c8.close();
  }

  await browser.close();
  servers.forEach((s) => s.close());
  let fail = 0;
  for (const r of results) { if (!r.pass) fail++; console.log((r.pass ? 'PASS ' : 'FAIL ') + r.name + (r.pass ? '' : '  ' + JSON.stringify(r.detail))); }
  console.log(`${results.length - fail}/${results.length} passed`);
  process.exit(fail ? 1 : 0);
})();
