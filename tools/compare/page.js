// Renders random settings with the page's own render() and saves them: node page.js <index.html> <out folder> <count>
const {chromium} = require(process.env.PLAYWRIGHT || 'playwright'), fs = require('fs');
(async () => {
  const [, , page, dir, count] = process.argv, b = await chromium.launch(), p = await b.newPage();
  await p.goto('file://' + page); fs.mkdirSync(dir, {recursive: true});
  const lines = [];
  for (let id = 0; id < +count; id++) {
    const r = await p.evaluate(id => {
      unlock(); sel = KEYS[id % 8]; const q = Object.assign(cur(), init(sel));
      if (id >= 8) { for (const m of ['src', 'out', 'wav', 'mat', 'fil']) DICE[m](q); q.vol = 1; if (id % 5 == 0) S.note = id % 12; else S.note = null; }
      const x = params(sel, -1), a = render(sel, x).a, n = a.length, f = new Float32Array(n * 2);
      f.set(a.getChannelData(0)); f.set(a.getChannelData(1), n);
      const u = new Uint8Array(f.buffer); let s = ''; for (let i = 0; i < u.length; i += 32768) s += String.fromCharCode.apply(null, u.subarray(i, i + 32768));
      return {l: [id, sel, ctx.sampleRate, x.wt || 'Basic', x.wave, x.pitch, x.mod, x.decay, x.atk, x.fm, x.rm, x.noise, x.drive, x.bright, x.punch, x.crush, x.chorus, x.pan, x.res, x.string, x.mal, x.cut, x.env, x.q, x.level, x.note ?? -1, x.mat, x.ft].join(' '), d: btoa(s)};
    }, id);
    lines.push(r.l); fs.writeFileSync(dir + '/' + id + '.f32', Buffer.from(r.d, 'base64'));
  }
  fs.writeFileSync(dir + '/cases.txt', lines.join('\n') + '\n'); await b.close();
})();
