// Runs only inside the plugin: the page renders the hits, the plugin plays them.
(() => {
  const J = window.__JUCE__; if (!J) return;
  let id = 0; const waiting = new Map();
  J.backend.addEventListener('__juce__complete', ({promiseId, result}) => { waiting.get(promiseId)?.(result); waiting.delete(promiseId); });
  const call = (name, ...params) => new Promise(res => { const n = id++; waiting.set(n, res); J.backend.emitEvent('__juce__invoke', {name, params, resultId: n}); });

  const sent = new Map(); // parameter key -> sample id
  let nextId = 1, last = '', ready = false;
  const b64 = u8 => { let s = ''; for (let i = 0; i < u8.length; i += 0x8000) s += String.fromCharCode.apply(null, u8.subarray(i, i + 0x8000)); return btoa(s); };

  // the page must stay silent: all sound comes from the plugin
  const unlockPage = unlock;
  unlock = () => { unlockPage(); if (out) out.gain.value = 0; };
  play = (k) => { call('audition', KEYS.indexOf(k)); };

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
    if (sig === last) return;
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

  // Play button: the plugin's own transport, used when the host is stopped
  let playing = false;
  const playBtn = document.getElementById('play');
  playBtn.onclick = () => { playing = !playing; call('play', playing); playBtn.setAttribute('aria-pressed', playing); };

  // space bar and Rec must not start the page's own sequencer
  addEventListener('keydown', e => { if (e.code !== 'Space' || e.repeat || e.target.matches('input,select,textarea')) return; e.preventDefault(); e.stopImmediatePropagation(); playBtn.click(); }, true);
  const recBtn = document.getElementById('rec');
  recBtn.onclick = () => { rec = !rec; recBtn.setAttribute('aria-pressed', rec); if (rec && !playing) playBtn.click(); };

  J.backend.addEventListener('transport', ({step: i, bpm, running}) => {
    if (bpm && Math.round(bpm) !== S.bpm) { S.bpm = Math.round(bpm); document.getElementById('bpm').children[1].textContent = S.bpm; }
    if (running && i >= 0) {
      if (rec && held) (S.mod[sel][held] || (S.mod[sel][held] = Array(16).fill(null)))[i] = heldV;
      shown = i; mseq(); mark();
    } else if (shown !== -1) { shown = -1; mseq(); mark(); }
  });

  call('load').then(state => {
    if (state) { try { Object.assign(S, JSON.parse(state)); grow(); ui(); } catch (e) {} }
    ready = true; push();
  });
  setInterval(push, 120);
  setInterval(() => call('alive'), 1000);
})();

// Inside the plugin CSS images (mask / background url) do not show on macOS, so every
// such icon is drawn as a real inline <svg> with the same size and place.
(() => {
  if (!window.__JUCE__ || !window.WDICONS) return;
  const css = document.createElement('style');
  css.textContent = '[data-nib]::before{display:none!important}.ni{pointer-events:none;box-sizing:border-box;overflow:visible}';
  document.head.appendChild(css);
  const name = v => (/icons\/(ic_[0-9a-f]+\.svg)/.exec(v || '') || [])[1];
  const PROPS = ['display', 'position', 'top', 'left', 'right', 'bottom', 'transform', 'margin', 'vertical-align', 'flex', 'order', 'z-index', 'opacity', 'border-radius', 'box-shadow', 'width', 'height'];
  const drawn = new Map(); // element -> {svg, sig}

  function make(file, style, sig, old) {
    if (old && old.sig === sig) return old;
    old?.svg.remove();
    const t = document.createElement('template');
    t.innerHTML = window.WDICONS[file].trim();
    const svg = t.content.firstChild;
    svg.classList.add('ni'); svg.setAttribute('aria-hidden', 'true'); svg.setAttribute('style', style);
    return {svg, sig};
  }

  function paint() {
    for (const el of document.querySelectorAll('body *')) {
      if (el.namespaceURI !== 'http://www.w3.org/1999/xhtml') continue;
      const old = drawn.get(el);

      if (el.tagName === 'SELECT') { // cannot hold children: lay the icon over it
        const s = getComputedStyle(el), file = name(s.backgroundImage);
        if (!file) continue;
        const size = parseFloat(s.backgroundSize) || 18;
        const style = `position:absolute;left:${el.offsetLeft + (el.offsetWidth - size) / 2}px;top:${el.offsetTop + (el.offsetHeight - size) / 2}px;width:${size}px;height:${size}px;z-index:2;display:${s.display === 'none' ? 'none' : 'block'}`;
        const n = make(file, style, file + style, old);
        if (n !== old || !n.svg.isConnected) { el.after(n.svg); drawn.set(el, n); }
        continue;
      }

      el.removeAttribute('data-nib');
      const s = getComputedStyle(el, '::before');
      const mask = name(s.webkitMaskImage) || name(s.maskImage), bg = name(s.backgroundImage), file = mask || bg;
      if (!file || s.content === 'none') { if (old) { old.svg.remove(); drawn.delete(el); } continue; }

      let style = PROPS.map(p => `${p}:${s.getPropertyValue(p)}`).join(';');
      if (s.display === 'inline' || s.display === 'inline-block') style += ';display:inline-block';
      if (mask) {
        // black in the drawing stands for the icon colour
        style += `;color:${s.backgroundColor}`;
      } else {
        const size = parseFloat(s.backgroundSize) || 26, pad = Math.max(0, (parseFloat(s.width) - size) / 2);
        style += `;background:${s.backgroundColor};padding:${pad}px`;
      }
      const n = make(file, style, file + style, old);
      if (mask) {
        if (!n.svg.hasAttribute('fill')) n.svg.setAttribute('fill', 'currentColor');
        for (const e of [n.svg, ...n.svg.querySelectorAll('*')])
          for (const a of ['stroke', 'fill']) if (['black', '#000'].includes(e.getAttribute(a))) e.setAttribute(a, 'currentColor');
      }
      el.setAttribute('data-nib', '');
      if (n !== old || !n.svg.isConnected) {
        // #bpm is read by child index, so its icon goes last and is ordered first
        if (el.id === 'bpm') { n.svg.style.order = '-1'; el.appendChild(n.svg); } else el.prepend(n.svg);
        drawn.set(el, n);
      }
    }
  }
  paint();
  setInterval(paint, 200);
})();
