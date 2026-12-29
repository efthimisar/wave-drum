// Runs only inside the plugin: the page renders the hits, the plugin plays them.
(() => {
  const J = window.__JUCE__; if (!J) return;
  let id = 0; const waiting = new Map();
  J.backend.addEventListener('__juce__complete', ({promiseId, result}) => { waiting.get(promiseId)?.(result); waiting.delete(promiseId); });
  const call = (name, ...params) => new Promise(res => { const n = id++; waiting.set(n, res); J.backend.emitEvent('__juce__invoke', {name, params, resultId: n}); });

  const sent = new Map(); // parameter key -> sample id
  let nextId = 1, last = '', ready = false, pushedAt = 0;
  const b64 = u8 => { let s = ''; for (let i = 0; i < u8.length; i += 0x8000) s += String.fromCharCode.apply(null, u8.subarray(i, i + 0x8000)); return btoa(s); };

  // the page must stay silent: all sound comes from the plugin
  const unlockPage = unlock;
  unlock = () => { unlockPage(); if (out) out.gain.value = 0; };
  const hitOn = (k, p, v) => { pulse(k, v); if (k === sel) { wpos = p.wave; hit = performance.now(); } };
  play = (k, p, when, v = 1) => { call('audition', KEYS.indexOf(k)); if (p) hitOn(k, p, v * (p.vol ?? 1)); };

  function sample(k, p, news) {
    const key = k + JSON.stringify(p) + (WTU[p.wt] ? WTU[p.wt].length : '');
    let n = sent.get(key);
    if (!n) {
      const a = get(k, p).a, len = a.length, i16 = new Int16Array(len * 2);
      for (let c = 0; c < 2; c++) { const d = a.getChannelData(c); for (let i = 0; i < len; i++) i16[i * 2 + c] = Math.round(Math.max(-1, Math.min(1, d[i])) * 32767); }
      n = nextId++; sent.set(key, n); news.push({id: n, data: b64(new Uint8Array(i16.buffer))});
    }
    return {id: n, key};
  }

  function push() {
    if (!ready) return;
    const sig = JSON.stringify([S.P, S.seq, S.vel, S.mod, S.mute, S.solo, S.master, S.note, S.bpm, S.pre, Object.keys(WTU).length]);
    if (sig === last || Date.now() - pushedAt < 300) return;
    pushedAt = Date.now();
    last = sig; unlock();
    const news = [], used = new Set(), base = [], baseGain = [], steps = [];
    KEYS.forEach(k => {
      const p = params(k, -1), s = sample(k, p, news); used.add(s.key); base.push(s.id); baseGain.push(p.vol ?? 1);
      const row = [];
      for (let i = 0; i < 16; i++) {
        if (!S.seq[k][i] || !audible(k)) { row.push(null); continue; }
        const q = params(k, i), t = sample(k, q, news); used.add(t.key); row.push([t.id, vel(k, i) * (q.vol ?? 1)]);
      }
      steps.push(row);
    });
    for (const key of [...sent.keys()]) if (!used.has(key)) sent.delete(key);
    cache.clear(); // the plugin holds the samples; the page need not keep them
    call('bank', JSON.stringify({sr: ctx.sampleRate, samples: news, base, baseGain, steps, master: S.master ?? 1, state: JSON.stringify(S)}));
  }

  // Play button: switches the plugin's sequencer on and off, in time with the host
  let playing = false;
  const playBtn = document.getElementById('play');
  playBtn.onclick = () => { playing = !playing; call('play', playing); playBtn.setAttribute('aria-pressed', playing); };

  // space bar and Rec must not start the page's own sequencer
  addEventListener('keydown', e => { if (e.code !== 'Space' || e.repeat || e.target.matches('input,select,textarea')) return; e.preventDefault(); e.stopImmediatePropagation(); playBtn.click(); }, true);
  const recBtn = document.getElementById('rec');
  recBtn.onclick = () => { rec = !rec; recBtn.setAttribute('aria-pressed', rec); if (rec && !playing) playBtn.click(); };

  J.backend.addEventListener('transport', ({step: i, bpm, running, on}) => {
    if (on !== undefined && on !== playing) { playing = on; playBtn.setAttribute('aria-pressed', on); } // e.g. window reopened
    if (bpm && Math.round(bpm) !== S.bpm) { S.bpm = Math.round(bpm); document.getElementById('bpm').children[1].textContent = S.bpm; }
    if (running && i >= 0) {
      timer = -1; shown = i; step = i + 1; // the page's own flag for "playing"
      if (rec && held) (S.mod[sel][held] || (S.mod[sel][held] = Array(16).fill(null)))[i] = heldV;
      mseq(); mark();
      for (const k of KEYS) if (S.seq[k][i] && audible(k)) { const q = params(k, i); hitOn(k, q, vel(k, i) * (q.vol ?? 1)); }
    } else if (shown !== -1) { timer = null; shown = -1; mseq(); mark(); }
  });

  call('load').then(state => {
    if (state) { try { Object.assign(S, JSON.parse(state)); grow(); ui(); } catch (e) {} }
    ready = true; push();
  });
  setInterval(push, 120);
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
    {"q": "#rnd", "f": "ic_17bd7795.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:baseline;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:20px;height:20px;display:block", "m": 1},
    {"q": "#rnd1", "f": "ic_17bd7795.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:baseline;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:18px;height:18px;display:block", "m": 1},
    {"q": "#rndseq", "f": "ic_dcbf1c87.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:baseline;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:20px;height:20px;display:block", "m": 1},
    {"q": "#clr", "f": "ic_7ddad028.svg", "s": "position:static;top:auto;left:auto;right:auto;bottom:auto;transform:none;margin:0px;vertical-align:baseline;flex:0 1 auto;order:0;z-index:auto;opacity:1;border-radius:0px;box-shadow:none;width:20px;height:20px;display:block", "m": 1}
  ];
  const css = document.createElement('style');
  css.textContent = '[data-nib]::before{display:none!important}.ni{pointer-events:none;box-sizing:border-box;overflow:visible}#ver{position:fixed;right:4px;bottom:1px;font:10px sans-serif;color:#7d828d;pointer-events:none}';
  document.head.appendChild(css);
  const ver = document.createElement('div');
  ver.id = 'ver'; ver.textContent = 'v2';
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
