// Runs only inside the plugin. The plugin makes and plays the sounds; the page shows the kit and changes it.
(() => {
  const J = window.__JUCE__; if (!J) return;
  let id = 0; const waiting = new Map();
  J.backend.addEventListener('__juce__complete', ({promiseId, result}) => { waiting.get(promiseId)?.(result); waiting.delete(promiseId); });
  const call = (name, ...params) => new Promise(res => { const n = id++; waiting.set(n, res); J.backend.emitEvent('__juce__invoke', {name, params, resultId: n}); });

  let last = '', lastSel = -1, seen = 0, ready = false;
  const b64 = u8 => { let s = ''; for (let i = 0; i < u8.length; i += 0x8000) s += String.fromCharCode.apply(null, u8.subarray(i, i + 0x8000)); return btoa(s); };

  // the page must stay silent: all sound comes from the plugin
  const unlockPage = unlock;
  unlock = () => { unlockPage(); if (out) out.gain.value = 0; };
  const hitOn = (k, p, v) => { pulse(k, v); if (k === sel) { wpos = p.wave; hit = performance.now(); } };
  play = (k, p, when, v = 1) => { push(); call('audition', KEYS.indexOf(k)); if (p) hitOn(k, p, v * (p.vol ?? 1)); };
  get = () => ({y: null}); // the page renders nothing itself

  // ---- waves: only names at start, data when the screen shows one ----
  const files = new Map(); // wave name -> files in the waves folder
  const loading = new Map(), recent = [], given = new Set();
  let db = null;
  const bytes = s => Uint8Array.from(atob(s), c => c.charCodeAt(0)).buffer;

  // same names as Import makes: long files are one wave each, single cycles of a folder make sets of 64
  function register(list) {
    const sets = new Map();
    const add = (n, l) => { if (WTB.includes(n)) n += ' 2'; files.set(n, l); WTU[n] = null; };
    list.sort((a, b) => a[0].localeCompare(b[0], undefined, {numeric: true}));
    for (const [path, single] of list) {
      const parts = path.split('/'), name = parts.pop().replace(/\.wav$/i, ''), dir = parts.join('/');
      if (name.startsWith('._')) continue;
      if (!single) add(dir ? dir + '/' + name : name, [path]);
      else { if (!sets.has(dir)) sets.set(dir, []); sets.get(dir).push([name, path]); }
    }
    for (const [dir, l] of sets) {
      const base = dir || (l.length > 1 ? l[0][0] + ' set' : l[0][0]);
      for (let i = 0; i < l.length; i += 64)
        add((dir ? dir + '/' : '') + (l.length > 64 ? base + ' ' + (i / 64 + 1) : base), l.slice(i, i + 64).map(x => x[1]));
    }
  }

  // no waves folder yet: the names of what was imported before
  const openDb = () => new Promise(res => {
    try {
      const rq = indexedDB.open('wavedrum', 1);
      rq.onupgradeneeded = () => rq.result.createObjectStore('t');
      rq.onerror = () => res();
      rq.onsuccess = () => {
        db = rq.result;
        const q = db.transaction('t').objectStore('t').getAllKeys();
        q.onsuccess = () => { for (const n of q.result) WTU[n] = WTU[n] || null; res(); };
        q.onerror = () => res();
      };
    } catch (e) { res(); }
  });

  async function read(name) {
    const list = files.get(name);
    if (!list) return db && new Promise(res => {
      const q = db.transaction('t').objectStore('t').get(name);
      q.onsuccess = () => res(q.result); q.onerror = () => res();
    });
    const frames = [];
    for (const path of list) {
      try { const f = wavFrames(bytes(await call('wave', path))); frames.push(...(list.length > 1 ? [f[0]] : f)); } catch (e) {}
    }
    if (!frames.length) return null;
    let peak = 1e-6; for (const f of frames) for (const x of f) peak = Math.max(peak, Math.abs(x));
    const v = new Int16Array(frames.length * WTN);
    frames.forEach((f, k) => { for (let i = 0; i < WTN; i++) v[k * WTN + i] = Math.round(f[i] / peak * 32767); });
    return v;
  }

  // the screen draws only the selected sound's wave; waves that are not files are given to the plugin
  const used = () => new Set([...KEYS.map(k => S.P[k].wt), cur().wt]);
  function load(name) {
    const p = read(name).catch(() => null).then(v => {
      WTU[name] = v || new Int16Array(WTN); // unreadable: silent, not tried again
      WTC.delete(name); WTG++;
      loading.delete(name);
      recent.push(name);
      while (recent.length > 24) { const old = recent.shift(); if (old !== cur().wt && !recent.includes(old) && (files.has(old) || db)) { WTU[old] = null; WTC.delete(old); } }
    });
    loading.set(name, p);
  }
  async function give() {
    for (const n of used()) {
      if (!(n in WTU) || files.has(n) || given.has(n)) continue;
      if (!WTU[n]) { if (!loading.has(n)) load(n); continue; }
      given.add(n);
      const v = WTU[n]; await call('import', n, b64(new Uint8Array(v.buffer, v.byteOffset, v.byteLength)));
      last = ''; // now it can be heard
    }
  }

  // tells the plugin when the kit changes
  const sign = () => JSON.stringify([S.P, S.seq, S.vel, S.mod, S.mute, S.solo, S.master, S.note, S.pre, (S.kits || []).length]);
  function push() {
    if (!ready) return;
    const w = cur().wt; if (w in WTU && !WTU[w] && !loading.has(w)) load(w);
    give();
    const now = sign();
    if (now !== last) { last = now; lastSel = sel; call('kit', JSON.stringify(S), KEYS.indexOf(sel), seen); }
    else if (sel !== lastSel) { lastSel = sel; call('select', KEYS.indexOf(sel)); }
  }

  // the host, a die or a recorded note changed the kit
  J.backend.addEventListener('kit', text => {
    if (!ready) return;
    const {sound, rev, ...kit} = JSON.parse(text);
    seen = rev;
    if (held) { S.seq = kit.seq; S.vel = kit.vel; mseq(); return; } // a knob is being turned here: only the notes come in
    Object.assign(S, kit); sel = lastSel = KEYS[sound]; last = sign();
    save(); ui();
  });
  const MODULES = ['src', 'out', 'mat', 'fil', 'wav', 'seq'];
  for (const b of document.querySelectorAll('.die')) b.onclick = () => { unlock(); push(); call('dice', MODULES.indexOf(b.dataset.r)); };

  // Play button: switches the plugin's sequencer on and off, in time with the host
  let playing = false;
  const playBtn = document.getElementById('play');
  playBtn.onclick = () => { playing = !playing; call('play', playing); playBtn.setAttribute('aria-pressed', playing); };

  // space bar and Rec must not start the page's own sequencer
  addEventListener('keydown', e => { if (e.code !== 'Space' || e.repeat || e.target.matches('input,select,textarea')) return; e.preventDefault(); e.stopImmediatePropagation(); playBtn.click(); }, true);
  // Rec writes knob movements (here) and the rhythm of the notes that are played (in the plugin)
  const recBtn = document.getElementById('rec');
  const showRec = on => { rec = on; recBtn.setAttribute('aria-pressed', on); };
  recBtn.onclick = () => { showRec(!rec); call('rec', rec); };

  J.backend.addEventListener('transport', ({step: i, bpm, on, rec: r}) => {
    if (on !== playing) { playing = on; playBtn.setAttribute('aria-pressed', on); } // e.g. window reopened
    if (r !== rec) showRec(r);
    if (bpm && Math.round(bpm) !== S.bpm) { S.bpm = Math.round(bpm); document.getElementById('bpm').children[1].textContent = S.bpm; }
    if (on && i >= 0) {
      timer = -1; if (shown === i) return;
      shown = i; step = i + 1; // the page's own flag for "playing"
      if (rec && held) (S.mod[sel][held] || (S.mod[sel][held] = Array(16).fill(null)))[i] = heldV;
      mseq(); mark();
      for (const k of KEYS) if (S.seq[k][i] && audible(k)) { const q = params(k, i); hitOn(k, q, vel(k, i) * (q.vol ?? 1)); }
    } else if (shown !== -1) { timer = null; shown = -1; mseq(); mark(); }
  });

  (async () => {
    let list = [];
    try { list = JSON.parse(await call('waves')) || []; } catch (e) {}
    if (list.length) register(list);
    await openDb();
    WTG++;
    const {state, sound, rev} = await call('load'); seen = rev;
    if (state) { try { Object.assign(S, JSON.parse(state)); grow(); } catch (e) {} last = sign(); }
    sel = lastSel = KEYS[sound] || 'k';
    ui(); ready = true; push();
  })();
  setInterval(push, 60);
  setInterval(() => call('alive'), 1000);
})();

// Inside the plugin CSS images (mask / background url) do not show on macOS, so every
// such icon is put in as a real inline <svg>, from a fixed list: q = element, f = drawing,
// s = style, m = takes the text colour, n = size of an icon laid over a <select>.
// Nothing is read from the page's styles, so it does not depend on when the window appears.
(() => {
  if (!window.__JUCE__ || !window.WDICONS) return;
  const PLACE = [
    {"q": "#bpm", "f": "ic_4a12ad77.svg", "s": "position: static; inset: auto; transform: none; margin: 0px; vertical-align: middle; flex: 0 1 auto; order: -1; z-index: auto; opacity: 1; border-radius: 0px; box-shadow: none; width: 16px; height: 16px; display: block;", "m": 1},
    {"q": "#pads>div:nth-child(1)>span:nth-child(2)>button:nth-child(1)", "f": "ic_5d74df5e.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(1)>span:nth-child(2)>button:nth-child(2)", "f": "ic_645a7914.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(2)>span:nth-child(2)>button:nth-child(1)", "f": "ic_5d74df5e.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(2)>span:nth-child(2)>button:nth-child(2)", "f": "ic_645a7914.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(3)>span:nth-child(2)>button:nth-child(1)", "f": "ic_5d74df5e.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(3)>span:nth-child(2)>button:nth-child(2)", "f": "ic_645a7914.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(4)>span:nth-child(2)>button:nth-child(1)", "f": "ic_5d74df5e.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(4)>span:nth-child(2)>button:nth-child(2)", "f": "ic_645a7914.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(5)>span:nth-child(2)>button:nth-child(1)", "f": "ic_5d74df5e.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(5)>span:nth-child(2)>button:nth-child(2)", "f": "ic_645a7914.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(6)>span:nth-child(2)>button:nth-child(1)", "f": "ic_5d74df5e.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(6)>span:nth-child(2)>button:nth-child(2)", "f": "ic_645a7914.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(7)>span:nth-child(2)>button:nth-child(1)", "f": "ic_5d74df5e.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(7)>span:nth-child(2)>button:nth-child(2)", "f": "ic_645a7914.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(8)>span:nth-child(2)>button:nth-child(1)", "f": "ic_5d74df5e.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pads>div:nth-child(8)>span:nth-child(2)>button:nth-child(2)", "f": "ic_645a7914.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:11px;height:11px;display:block", "m": 1},
    {"q": "#pre", "f": "ic_d4335ebf.svg", "n": 18},
    {"q": ".hr .lv", "f": "ic_4764fbaf.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:18px;height:18px;display:block", "m": 1},
    {"q": "main:nth-child(1)>div:nth-child(1)>div:nth-child(2)>div:nth-child(1)>section:nth-child(1)>h2:nth-child(1)", "f": "ic_4093b42f.svg", "s": "position:absolute;top:159.5px;left:150px;right:114px;bottom:123.5px;transform:matrix(1, 0, 0, 1, -18, -18);margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:2;opacity:1;border-radius:50%;box-shadow:none;width:36px;height:36px;display:block;background:rgb(244, 245, 248);padding:5px"},
    {"q": "main:nth-child(1)>div:nth-child(1)>div:nth-child(2)>div:nth-child(1)>section:nth-child(2)>h2:nth-child(1)", "f": "ic_8fe23c99.svg", "s": "position:absolute;top:159.5px;left:150px;right:114px;bottom:123.5px;transform:matrix(1, 0, 0, 1, -18, -18);margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:2;opacity:1;border-radius:50%;box-shadow:none;width:36px;height:36px;display:block;background:rgb(244, 245, 248);padding:5px"},
    {"q": "main:nth-child(1)>div:nth-child(1)>div:nth-child(2)>div:nth-child(3)>div:nth-child(1)>section:nth-child(1)>h2:nth-child(1)", "f": "ic_2b4e3d55.svg", "s": "position:absolute;top:159.5px;left:150px;right:114px;bottom:123.5px;transform:matrix(1, 0, 0, 1, -18, -18);margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:2;opacity:1;border-radius:50%;box-shadow:none;width:36px;height:36px;display:block;background:rgb(244, 245, 248);padding:5px"},
    {"q": "#mat", "f": "ic_560e1e41.svg", "n": 18},
    {"q": "main:nth-child(1)>div:nth-child(1)>div:nth-child(2)>div:nth-child(3)>div:nth-child(1)>section:nth-child(2)>h2:nth-child(1)", "f": "ic_d3faf0aa.svg", "s": "position:absolute;top:159.5px;left:150px;right:114px;bottom:123.5px;transform:matrix(1, 0, 0, 1, -18, -18);margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:2;opacity:1;border-radius:50%;box-shadow:none;width:36px;height:36px;display:block;background:rgb(244, 245, 248);padding:5px"},
    {"q": "#ftb>button:nth-child(1)", "f": "ic_9fd7b458.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:17px;height:17px;display:block", "m": 1},
    {"q": "#ftb>button:nth-child(2)", "f": "ic_64938e0f.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:17px;height:17px;display:block", "m": 1},
    {"q": "#ftb>button:nth-child(3)", "f": "ic_77b9f435.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:17px;height:17px;display:block", "m": 1},
    {"q": "#ftb>button:nth-child(4)", "f": "ic_f15d5255.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:17px;height:17px;display:inline-block", "m": 1},
    {"q": "#ftb>button:nth-child(5)", "f": "ic_fa419bb6.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:17px;height:17px;display:inline-block", "m": 1},
    {"q": "#ftb>button:nth-child(6)", "f": "ic_f849a980.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:17px;height:17px;display:inline-block", "m": 1},
    {"q": "#ftb>button:nth-child(7)", "f": "ic_524ab453.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:middle;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:17px;height:17px;display:block", "m": 1},
    {"q": "#play", "f": "ic_cd8abd5b.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:baseline;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:20px;height:20px;display:block", "m": 1},
    {"q": "#clr", "f": "ic_7ddad028.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:baseline;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:20px;height:20px;display:block", "m": 1}
  ];
  const css = document.createElement('style');
  css.textContent = '[data-nib]::before{display:none!important}.ni{pointer-events:none;box-sizing:border-box;overflow:visible}#ver{position:fixed;right:4px;bottom:1px;font:10px sans-serif;color:#7d828d;pointer-events:none}';
  document.head.appendChild(css);
  const ver = document.createElement('div');
  ver.id = 'ver'; ver.textContent = 'v5';
  document.body.appendChild(ver);
  const make = p => {
    const t = document.createElement('template');
    t.innerHTML = window.WDICONS[p.f].trim();
    const svg = t.content.firstChild;
    svg.classList.add('ni'); svg.setAttribute('aria-hidden', 'true');
    if (p.s) svg.setAttribute('style', p.s);
    if (p.m) { // black in the drawing stands for the text colour
      if (!svg.hasAttribute('fill')) svg.setAttribute('fill', 'currentColor');
      for (const e of [svg, ...svg.querySelectorAll('*')])
        for (const a of ['stroke', 'fill']) if (['black', '#000'].includes(e.getAttribute(a))) e.setAttribute(a, 'currentColor');
    }
    return svg;
  };
  const made = PLACE.map(() => null);
  function place() {
    PLACE.forEach((p, i) => {
      const el = document.querySelector(p.q);
      if (!el) return;
      const svg = made[i] || (made[i] = make(p));
      if (p.n) { // over a <select>, once it has been laid out
        if (!el.offsetWidth) return;
        svg.setAttribute('style', `position:absolute;left:${el.offsetLeft + (el.offsetWidth - p.n) / 2}px;top:${el.offsetTop + (el.offsetHeight - p.n) / 2}px;width:${p.n}px;height:${p.n}px;z-index:2`);
        if (el.nextSibling !== svg) el.after(svg);
      } else if (svg.parentNode !== el) {
        el.setAttribute('data-nib', '');
        // #bpm is read by child index, so its icon goes last and is ordered first
        if (el.id === 'bpm') { svg.style.order = '-1'; el.appendChild(svg); } else el.prepend(svg);
      }
    });
  }
  place(); setInterval(place, 250); // setting a button's text removes its icon: put it back
})();
