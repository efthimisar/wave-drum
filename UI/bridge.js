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
// such icon is drawn once, at load, as a real inline <svg>. Nothing reads styles later.
(() => {
  if (!window.__JUCE__ || !window.WDICONS) return;
  const css = document.createElement('style');
  css.textContent = '[data-nib]::before{display:none!important}.ni{pointer-events:none;box-sizing:border-box;overflow:visible}';
  document.head.appendChild(css);
  const name = v => (/icons\/(ic_[0-9a-f]+\.svg)/.exec(v || '') || [])[1];
  const PROPS = ['position', 'top', 'left', 'right', 'bottom', 'transform', 'margin', 'vertical-align', 'flex', 'order', 'z-index', 'opacity', 'border-radius', 'box-shadow', 'width', 'height'];
  const drawn = []; // [element, svg]
  const make = (file, style) => {
    const t = document.createElement('template');
    t.innerHTML = window.WDICONS[file].trim();
    const svg = t.content.firstChild;
    svg.classList.add('ni'); svg.setAttribute('aria-hidden', 'true'); svg.setAttribute('style', style);
    return svg;
  };
  function draw() {
    for (const el of document.querySelectorAll('body *')) {
      if (el.namespaceURI !== 'http://www.w3.org/1999/xhtml' || el.hasAttribute('data-nib') || el.tagName === 'SELECT') continue;
      const s = getComputedStyle(el, '::before');
      const mask = name(s.webkitMaskImage) || name(s.maskImage), bg = name(s.backgroundImage), file = mask || bg;
      if (!file || s.content === 'none' || s.content === 'normal') continue;
      let style = PROPS.map(p => `${p}:${s.getPropertyValue(p)}`).join(';') + ';display:' + (s.display === 'block' || s.display === 'flex' ? s.display : 'inline-block');
      if (!mask) {
        const size = parseFloat(s.backgroundSize) || 26, pad = Math.max(0, (parseFloat(s.width) - size) / 2);
        style += `;background:${s.backgroundColor};padding:${pad}px`;
      }
      const svg = make(file, style);
      if (mask) { // black in the drawing stands for the text colour
        if (!svg.hasAttribute('fill')) svg.setAttribute('fill', 'currentColor');
        for (const e of [svg, ...svg.querySelectorAll('*')])
          for (const a of ['stroke', 'fill']) if (['black', '#000'].includes(e.getAttribute(a))) e.setAttribute(a, 'currentColor');
      }
      el.setAttribute('data-nib', '');
      // #bpm is read by child index, so its icon goes last and is ordered first
      if (el.id === 'bpm') { svg.style.order = '-1'; el.appendChild(svg); } else el.prepend(svg);
      drawn.push([el, svg]);
    }
    for (const el of document.querySelectorAll('select')) {
      const s = getComputedStyle(el), file = name(s.backgroundImage);
      if (!file || el.hasAttribute('data-nib') || !el.offsetWidth) continue;
      const size = parseFloat(s.backgroundSize) || 18;
      el.setAttribute('data-nib', '');
      el.after(make(file, `position:absolute;left:${el.offsetLeft + (el.offsetWidth - size) / 2}px;top:${el.offsetTop + (el.offsetHeight - size) / 2}px;width:${size}px;height:${size}px;z-index:2`));
    }
  }
  draw(); setTimeout(draw, 1000);
  // setting a button's text removes its icon: put the same drawing back
  setInterval(() => { for (const [el, svg] of drawn) if (!svg.isConnected && el.isConnected) el.prepend(svg); }, 250);
})();
