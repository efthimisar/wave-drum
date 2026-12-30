// Draws the S88 screens of Wave Drum into S88/ (read by Flow: Source/S88Art.h there).
//   PLAYWRIGHT=/path/to/playwright node tools/s88/make.js
// The files in the repository were then reduced to 128 colours, to be smaller.
// <name>.png: 64 frames of 110 x 124, the ring in white. <name>.tint.png: only the ring, to be painted with the colour of the sound.
const {chromium} = require(process.env.PLAYWRIGHT || 'playwright'), fs = require('fs'), path = require('path');
const root = path.join(__dirname, '../..'), out = path.join(root, 'S88');
const src = fs.readFileSync(path.join(root, 'UI/index.html'), 'utf8');
const PI = eval('(' + src.match(/const PI=(\{[\s\S]*?\});/)[1] + ')');
PI.wt = 'M-8 0C-5 -9 -3 -9 0 0S5 9 8 0'; PI.mat = 'M-8 -2L-5 -7H5L8 -2L0 8ZM-8 -2H8M-3 -2L0 8L3 -2'; PI.ft = 'M-8 -3H-1C3 -3 4 2 6 7M-8 7C-6 2 -5 -3 -1 -3';
const K = {Position: 'wave', Pitch: 'pitch', Bend: 'mod', Decay: 'decay', Attack: 'atk', FM: 'fm', RM: 'rm', Noise: 'noise', Wave: 'wt', Volume: 'vol', Dist: 'drive', Tone: 'bright', Punch: 'punch',
  Crush: 'crush', Chorus: 'chorus', Pan: 'pan', Material: 'mat', Reso: 'res', String: 'string', Mallet: 'mal', Type: 'ft', Cutoff: 'cut', Env: 'env', Q: 'q'};
const steps = {Material: 9, Type: 4}, near = ['Wave', 'Pitch', 'Decay', 'Volume'], n = Object.keys(K);
const pages = [['Source', n.slice(0, 8)], ['Character', n.slice(8, 16)], ['Matter', [...n.slice(16, 20), ...near]], ['Filter', [...n.slice(20), ...near]]];

const at = x => { const t = (-135 + 270 * x) * Math.PI / 180; return (55 + 45 * Math.sin(t)).toFixed(2) + ' ' + (52 - 45 * Math.cos(t)).toFixed(2); };
const arc = (x, c) => `<path d="M${at(0)}A45 45 0 ${x > 2 / 3 ? 1 : 0} 1 ${at(x)}" stroke="${c}" fill="none" stroke-width="11" stroke-linecap="round"/>`;
const frame = (name, i, tint) => {
  let v = i / 63; if (steps[name]) v = Math.round(v * (steps[name] - 1)) / (steps[name] - 1);
  const ring = v > .005 ? arc(v, '#fff') : '';
  if (tint) return ring;
  if (!PI[K[name]]) throw Error('no symbol for ' + name);
  return arc(1, '#2a2e38') + ring + `<path transform="translate(55 52) scale(2.8)" d="${PI[K[name]]}" fill="none" stroke="#fff" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"/>`
    + `<text x="55" y="119" text-anchor="middle" font-family="Carlito" font-weight="700" font-size="18" fill="#aeb4c2">${name.toUpperCase()}</text>`;
};
(async () => {
  fs.rmSync(out, {recursive: true, force: true}); fs.mkdirSync(out);
  const b = await chromium.launch(), p = await b.newPage({viewport: {width: 110, height: 124 * 64}});
  const shot = async (file, w, h, svg) => { await p.setViewportSize({width: w, height: h}); await p.setContent(`<style>body{margin:0}svg{display:block}</style><svg width="${w}" height="${h}">${svg}</svg>`); await p.screenshot({path: path.join(out, file), omitBackground: true}); };
  for (const name of n) for (const tint of [0, 1])
    await shot(name + (tint ? '.tint' : '') + '.png', 110, 124 * 64, Array.from({length: 64}, (_, i) => `<g transform="translate(0 ${i * 124})">${frame(name, i, tint)}</g>`).join(''));
  await shot('back.png', 480, 237, '<rect width="480" height="237" fill="#0d0f14"/>');
  fs.writeFileSync(path.join(out, 's88.json'), JSON.stringify({format: 1, match: 'name', valueY: 208,
    // for a Flow that knows them (older ones skip these): colour of the sound, buttons 5-8, encoder, numbers at the bottom
    live: {select: 'Sound', colours: ['#d9774b', '#d6a544', '#8c9f5a', '#4f9a8c', '#5b80a6', '#8a6f9e', '#b8636f', '#a89b7d'], keys: 36, stripY: 54, valueY: 195, valueSize: 26, numbersY: 253,
      buttons: [{icon: 'prev', step: -1}, {icon: 'next', step: 1}, {icon: 'die', press: 'Random {page}'}, {icon: 'rec', toggle: 'Rec'}]},
    pages: pages.map(([name, params]) => ({name, left: 'back.png', right: 'back.png', params}))}, null, 1));
  await b.close();
})();
