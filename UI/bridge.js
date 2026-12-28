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
})();
