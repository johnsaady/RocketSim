// ============================================================
//  app.js : user interface + drawing for the Rocket Mission Simulator
// ============================================================
const P = window.Phys;
const { BODIES, SUN, EARTH, MOON, G, G0 } = P;
const $ = (id) => document.getElementById(id);
const AU = 1.495978707e11;
const HIROSHIMA_J = 5e13;                       // from the board: 1 Hiroshima ~ 5 x 10^13 J

// ---------- rocket parts (pick-a-size) ----------
// thrust in kN. Booster Isp 295 s (kerosene at liftoff). Upper stages: kerosene 345 s or hydrogen 450 s.
const PARTS = {
  stages: { 1: { name: '1 stage' }, 2: { name: '2 stages' }, 3: { name: '3 stages' } },
  booster: { S: { name: 'Small', dry: 2500, fuel: 25000, thrust: 450, d: 1.5 },
             M: { name: 'Medium', dry: 12000, fuel: 160000, thrust: 3300, d: 3.5 },
             L: { name: 'Large', dry: 15000, fuel: 250000, thrust: 5000, d: 4 },
             XL: { name: 'Huge', dry: 30000, fuel: 600000, thrust: 11000, d: 6 } },
  s2: { S: { name: 'Small', dry: 500, fuel: 4500, thrust: 60 },
        M: { name: 'Medium', dry: 3000, fuel: 40000, thrust: 500 },
        L: { name: 'Large', dry: 4000, fuel: 60000, thrust: 800 },
        XL: { name: 'Huge', dry: 8000, fuel: 120000, thrust: 1500 } },
  s3: { S: { name: 'Small', dry: 900, fuel: 12000, thrust: 90 },
        M: { name: 'Medium', dry: 1500, fuel: 15000, thrust: 110 },
        L: { name: 'Large', dry: 2000, fuel: 25000, thrust: 150 } },
  engine: { kero: { name: 'Kerosene', isp: 345 }, hydro: { name: 'Hydrogen', isp: 450 } },
  payload: { probe: { name: 'Probe', kg: 500 }, sat: { name: 'Satellite', kg: 1500 }, lander: { name: 'Lander', kg: 5000 }, crew: { name: 'Crew capsule', kg: 10000 } },
  hoh: { a: { name: '500 km', km: 500 }, b: { name: '2,000 km', km: 2000 }, c: { name: '10,000 km', km: 10000 }, d: { name: '35,786 km (geostationary)', km: 35786 } },
};
const PRESETS = {
  small: { stages: '2', booster: 'S', s2: 'S', s3: 'S', engine: 'kero', payload: 'probe' },
  moon:  { stages: '3', booster: 'M', s2: 'M', s3: 'S', engine: 'kero', payload: 'sat' },
  heavy: { stages: '3', booster: 'L', s2: 'L', s3: 'M', engine: 'hydro', payload: 'sat' },
  super: { stages: '3', booster: 'XL', s2: 'XL', s3: 'L', engine: 'hydro', payload: 'probe' },
  ssto:  { stages: '1', booster: 'S', s2: 'M', s3: 'S', engine: 'kero', payload: 'probe' },
};
// the picks that matter for a build: stage 2, stage 3 and the top engine only count once there are enough stages
const usedKeys = (b) => ['stages', 'booster', 'payload'].concat(+b.stages >= 2 ? ['s2', 'engine'] : [], +b.stages >= 3 ? ['s3'] : []);
let build = Object.assign({}, PRESETS.moon), hohKey = 'b';
const SF = ['dry', 'fuel', 'thrust', 'isp'];

// ---------- formatting ----------
const num = (x, d = 0) => x.toLocaleString('en-US', { maximumFractionDigits: d, minimumFractionDigits: d });
function dist(m) {
  const a = Math.abs(m);
  if (a >= 0.05 * AU) return num(m / AU, 2) + ' AU';
  if (a >= 1e9) return num(m / 1e9, 2) + ' million km';
  if (a >= 1e6) return num(m / 1e3) + ' km';
  return num(m / 1e3, 1) + ' km';
}
const spd = (v) => num(v) + ' m/s';
const kg = (m) => num(m) + ' kg';
function sci(x, unit = '') {
  if (!isFinite(x)) return '∞';
  if (x === 0) return '0 ' + unit;
  const e = Math.floor(Math.log10(Math.abs(x)));
  const sup = String(e).split('').map((c) => '⁻⁰¹²³⁴⁵⁶⁷⁸⁹'['-0123456789'.indexOf(c)]).join('');
  return (x / Math.pow(10, e)).toFixed(2) + '×10' + sup + ' ' + unit;
}
function dur(t) {
  if (!isFinite(t)) return '∞';
  if (t > 2 * 365.25 * 86400) return num(t / (365.25 * 86400), 1) + ' years';
  if (t > 2 * 86400) return num(t / 86400, 1) + ' days';
  const h = Math.floor(t / 3600), m = Math.floor((t % 3600) / 60), s = Math.floor(t % 60);
  return (h ? h + 'h ' : '') + (h || m ? m + 'm ' : '') + s + 's';
}
const dateStr = (t) => P.dateOf(t).toISOString().slice(0, 16).replace('T', ' ');
const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));

// ---------- build the stage table ----------
const tbody = document.querySelector('#stageTbl tbody');
tbody.innerHTML = [0, 1, 2].map((i) =>
  `<tr><td>${i + 1}</td>${SF.map((f) => `<td><input id="s${i}_${f}" type="number" min="0" step="${f === 'isp' ? 5 : f === 'thrust' ? 10 : 500}"></td>`).join('')}</tr>`).join('');

// turn the picks into exact numbers (written into the Advanced table)
function applyBuild() {
  const c = cfgOf(build), stages = c.stages.slice();
  while (stages.length < 3) stages.push({ dry: 0, fuel: 0, thrust: 0, isp: 0 });
  $('payload').value = c.payload;
  $('diameter').value = c.diameter;
  stages.forEach((st, i) => SF.forEach((f) => ($(`s${i}_${f}`).value = st[f])));
  renderChips();
}
function loadPreset(name) {
  if (!PRESETS[name]) return;
  build = Object.assign({}, PRESETS[name]);
  applyBuild();
}
function chipLabel(key, p) {
  if (key === 'booster' || key === 's2' || key === 's3') return `${p.name} <small>${num((p.dry + p.fuel) / 1000)} t</small>`;
  if (key === 'engine') return `${p.name} <small>Isp ${p.isp}</small>`;
  if (key === 'payload') return `${p.name} <small>${num(p.kg)} kg</small>`;
  return p.name;
}
function renderChips() {
  document.querySelectorAll('.chips').forEach((box) => {
    const key = box.dataset.key, cur = key === 'hoh' ? hohKey : build && build[key];
    box.innerHTML = Object.entries(PARTS[key]).map(([k, p]) =>
      `<button type="button" data-val="${k}" class="${k === cur ? 'on' : ''}">${chipLabel(key, p)}</button>`).join('');
  });
  // stage 2, stage 3 and the top stage engine only show up once you pick enough stages
  const n = build ? +build.stages : readCfg().stages.length;
  const row = (k) => document.querySelector(`.chips[data-key="${k}"]`).closest('.pick');
  row('s2').hidden = row('engine').hidden = n < 2;
  row('s3').hidden = n < 3;
}
document.querySelectorAll('.chips').forEach((box) => box.addEventListener('click', (e) => {
  const btn = e.target.closest('button');
  if (!btn || btn.disabled) return;
  const key = box.dataset.key;
  if (key === 'hoh') { hohKey = btn.dataset.val; renderChips(); if (popKey === 'hoh') renderInfo(true); return; }
  if (!build) build = Object.assign({}, PRESETS.moon);
  build[key] = btn.dataset.val;
  applyBuild();
  const match = Object.keys(PRESETS).find((n) => usedKeys(build).every((k) => PRESETS[n][k] === build[k]) && PRESETS[n].stages === build.stages);
  $('preset').value = match || 'custom';
  onBuildChange(false);
}));
function readCfg() {
  const v = (id) => Math.max(0, parseFloat($(id).value) || 0);
  return {
    payload: v('payload'),
    diameter: Math.max(0.3, v('diameter')),
    parkAlt: Math.min(1000, Math.max(150, v('parkAlt') || 200)) * 1000,
    target: parseInt($('target').value, 10),
    stages: [0, 1, 2].map((i) => ({ dry: v(`s${i}_dry`), fuel: v(`s${i}_fuel`), thrust: v(`s${i}_thrust`) * 1000, isp: Math.max(1, v(`s${i}_isp`)) }))
      .filter((s) => s.fuel > 0 || s.dry > 0),
  };
}

// ---------- what the rocket looks like: built from its real stages ----------
// Heights follow the tank sizes (1.5 px per metre); widths are squeezed a little so small rockets stay visible.
const LOOK_PX = 1.5;
const SHADE = {
  kero: ['#8e97a6', '#f5f7fb', '#737c8c'], hydro: ['#8a4f22', '#eda768', '#6a3a16'], gold: ['#7d5f17', '#f3d273', '#5e4710'],
  white: ['#9aa2ae', '#ffffff', '#7c8492'], dark: ['#262a31', '#7c8490', '#1b1e23'],
};
const PAY_NAME = { probe: 'Probe', sat: 'Satellite', lander: 'Lander', crew: 'Crew capsule' };
function rocketLook(stages, payload, diameter) {
  const d0 = Math.max(0.3, diameter || 3), m0 = stages.length ? stages[0].dry + stages[0].fuel : 1;
  let dPrev = d0;
  const parts = stages.map((s, i) => {
    const m = s.dry + s.fuel, hydro = s.isp >= 400;
    // upper stages keep the booster's width unless they're much lighter
    const d = i === 0 ? d0 : Math.min(dPrev, d0 * Math.min(1, Math.max(0.55, Math.cbrt(m / (0.25 * m0)))));
    dPrev = d;
    const w = 4 + 1.6 * d, area = (Math.PI * d * d) / 4;
    // tank length = propellant volume / cross-section (kerosene+LOX ~1030 kg/m³, hydrogen+LOX ~360 kg/m³)
    const len = Math.max(0.9 * w, LOOK_PX * (s.fuel / ((hydro ? 360 : 1030) * area) + 0.35 * d));
    const cols = i > 0 ? 1 : s.thrust <= 3e6 ? 1 : s.thrust <= 13e6 ? 3 : s.thrust <= 20e6 ? 4 : 5;   // more thrust, more engines
    const bellW = i > 0 ? w * (hydro ? 0.7 : 0.58) : Math.min(w * 0.62, (w * 0.95) / cols);
    const bellL = i > 0 ? bellW * 1.05 : Math.max(2.2, bellW * 0.9);
    return { i, w, len, hydro, cols, bellW, bellL, strap: i === 0 && d0 >= 5.5 };
  });
  const top = parts.length ? parts[parts.length - 1].w : 6;
  const type = payload <= 800 ? 'probe' : payload <= 2500 ? 'sat' : payload <= 7000 ? 'lander' : 'crew';
  return { parts, pay: { type, w: top, len: { probe: 1.1, sat: 2.2, lander: 2.7, crew: 1.75 }[type] * top } };
}
// lay the stack out along the body: engine exit at x = 0, nose toward +x
function lookStack(L, from, only) {
  const to = only ? from + 1 : L.parts.length, out = [];
  let x = L.parts[from] ? L.parts[from].bellL : 0;
  for (let i = from; i < to; i++) {
    const p = L.parts[i], q = i + 1 < to ? L.parts[i + 1] : null;
    const ad = q && p.w - q.w > 0.6 ? (p.w - q.w) * 0.7 : 0;
    out.push({ p, x, ad, q });
    x += p.len + ad;
  }
  return { out, payX: x, end: only ? x : x + L.pay.len };
}
function shadeFill(c, key, w) {
  const g = c.createLinearGradient(0, -w / 2, 0, w / 2), s = SHADE[key];
  g.addColorStop(0, s[0]); g.addColorStop(0.38, s[1]); g.addColorStop(1, s[2]);
  return g;
}
function bellYs(p) {
  const pitch = p.cols > 1 ? (p.w * 0.95 - p.bellW) / (p.cols - 1) : 0;
  return Array.from({ length: p.cols }, (_, j) => (j - (p.cols - 1) / 2) * pitch);
}
function drawBells(c, ys, bw, bl, x0) {
  c.fillStyle = '#3b4049';
  for (const y of ys) {
    c.beginPath(); c.moveTo(x0 + bl, y - bw * 0.22); c.lineTo(x0, y - bw / 2); c.lineTo(x0, y + bw / 2); c.lineTo(x0 + bl, y + bw * 0.22);
    c.closePath(); c.fill(); c.stroke();
  }
}
function drawFlames(c, ys, bw, hydro, x0) {
  const fl = (7 + bw * 1.8) * (0.85 + 0.3 * Math.random());
  const g = c.createLinearGradient(x0, 0, x0 - fl, 0);
  if (hydro) { g.addColorStop(0, 'rgba(235,245,255,.95)'); g.addColorStop(0.35, 'rgba(140,180,255,.65)'); g.addColorStop(1, 'rgba(90,120,255,0)'); }
  else { g.addColorStop(0, 'rgba(255,248,205,1)'); g.addColorStop(0.3, 'rgba(255,170,60,.95)'); g.addColorStop(1, 'rgba(255,70,20,0)'); }
  c.fillStyle = g;
  for (const y of ys) {
    c.beginPath(); c.moveTo(x0, y - bw * 0.42);
    c.quadraticCurveTo(x0 - fl * 0.35, y - bw * 0.7, x0 - fl, y);
    c.quadraticCurveTo(x0 - fl * 0.35, y + bw * 0.7, x0, y + bw * 0.42); c.fill();
  }
}
function drawPayload(c, P, x, maxW) {
  const w = P.w, h = w / 2, n = P.len;
  c.beginPath();
  if (P.type === 'probe') {
    c.fillStyle = shadeFill(c, 'gold', w);
    c.moveTo(x, -h * 0.9); c.lineTo(x + n, 0); c.lineTo(x, h * 0.9);
  } else if (P.type === 'sat') {
    c.fillStyle = shadeFill(c, 'white', w);
    c.moveTo(x, -h); c.lineTo(x + 0.35 * n, -h); c.quadraticCurveTo(x + 0.9 * n, -h, x + n, 0);
    c.quadraticCurveTo(x + 0.9 * n, h, x + 0.35 * n, h); c.lineTo(x, h);
  } else if (P.type === 'lander') {
    const hl = Math.min(w * 1.3, maxW) / 2, a = 0.25 * w;
    c.fillStyle = shadeFill(c, 'white', hl * 2);
    c.moveTo(x, -h); c.lineTo(x + a, -hl); c.lineTo(x + a + 1.15 * w, -hl); c.quadraticCurveTo(x + n - 0.15 * w, -hl, x + n, 0);
    c.quadraticCurveTo(x + n - 0.15 * w, hl, x + a + 1.15 * w, hl); c.lineTo(x + a, hl); c.lineTo(x, h);
  } else {
    // crew: capsule plus launch escape tower
    c.fillStyle = shadeFill(c, 'dark', w);
    c.moveTo(x, -h * 0.95); c.lineTo(x + 0.7 * w, -0.22 * w); c.lineTo(x + 0.7 * w, 0.22 * w); c.lineTo(x, h * 0.95);
    c.closePath(); c.fill(); c.stroke();
    c.fillStyle = '#c9ced6'; c.fillRect(x + 0.7 * w, -0.05 * w, 0.62 * w, 0.1 * w);
    c.fillStyle = '#e0552b'; c.beginPath();
    c.moveTo(x + 1.3 * w, -0.1 * w); c.lineTo(x + 1.55 * w, -0.1 * w); c.lineTo(x + n, 0); c.lineTo(x + 1.55 * w, 0.1 * w); c.lineTo(x + 1.3 * w, 0.1 * w);
  }
  c.closePath(); c.fill(); c.stroke();
}
// draw the stack from stage `from` up (or just that one stage when o.only); engine exit at the origin, nose toward +x
function drawRocket(c, L, from, o = {}) {
  const S = lookStack(L, from, o.only), P0 = L.parts[from];
  c.lineWidth = 0.6; c.strokeStyle = 'rgba(0,0,0,.6)';
  if (P0) {
    const ys = bellYs(P0);
    if (P0.strap) {
      // strap-on side boosters (drawn behind the core, they drop with stage 1)
      const sw = P0.w * 0.36, sl = P0.len * 0.78, sy = P0.w / 2 + sw / 2 - 0.5, x0 = P0.bellL;
      for (const s of [-1, 1]) {
        if (o.burning) drawFlames(c, [s * sy], sw * 0.8, false, x0 - sw * 0.7);
        drawBells(c, [s * sy], sw * 0.8, sw * 0.7, x0 - sw * 0.7);
        c.save(); c.translate(0, s * sy);
        c.fillStyle = shadeFill(c, 'kero', sw); c.fillRect(x0, -sw / 2, sl, sw); c.strokeRect(x0, -sw / 2, sl, sw);
        c.beginPath(); c.moveTo(x0 + sl, -sw / 2); c.lineTo(x0 + sl + sw * 1.2, 0); c.lineTo(x0 + sl, sw / 2); c.closePath(); c.fill(); c.stroke();
        c.restore();
      }
    }
    if (o.burning) drawFlames(c, ys, P0.bellW, P0.hydro, 0);
    drawBells(c, ys, P0.bellW, P0.bellL, 0);
  }
  for (const { p, x, ad, q } of S.out) {
    c.fillStyle = shadeFill(c, p.hydro ? 'hydro' : 'kero', p.w);
    c.fillRect(x, -p.w / 2, p.len, p.w); c.strokeRect(x, -p.w / 2, p.len, p.w);
    if (p.hydro) {
      // foam-insulated hydrogen tank: orange with thin rings
      c.strokeStyle = 'rgba(255,240,220,.55)';
      for (const f of [0.33, 0.66]) { c.beginPath(); c.moveTo(x + p.len * f, -p.w / 2); c.lineTo(x + p.len * f, p.w / 2); c.stroke(); }
      c.strokeStyle = 'rgba(0,0,0,.6)';
    } else {
      c.fillStyle = '#2a313d';
      c.fillRect(x + p.len * 0.84, -p.w / 2, p.len * 0.16, p.w);          // interstage band
      if (p.i === 0) c.fillRect(x, -p.w / 2, Math.min(p.len * 0.07, 2), p.w); // engine section
    }
    if (ad) {
      c.fillStyle = shadeFill(c, 'kero', p.w);
      c.beginPath(); c.moveTo(x + p.len, -p.w / 2); c.lineTo(x + p.len + ad, -q.w / 2); c.lineTo(x + p.len + ad, q.w / 2); c.lineTo(x + p.len, p.w / 2);
      c.closePath(); c.fill(); c.stroke();
    }
  }
  if (!o.only) drawPayload(c, L.pay, S.payX, L.parts.length ? L.parts[0].w : L.pay.w * 1.3);
  return S;
}
function drawExplosion(c, x, y) {
  const r = 14 + Math.random() * 4, g = c.createRadialGradient(x, y, 0, x, y, r);
  g.addColorStop(0, 'rgba(255,250,210,1)'); g.addColorStop(0.4, 'rgba(255,150,40,.9)'); g.addColorStop(1, 'rgba(200,40,20,0)');
  c.fillStyle = g; c.beginPath();
  for (let j = 0; j < 16; j++) { const a = (j * Math.PI) / 8, rr = j % 2 ? r * 0.55 : r; c.lineTo(x + rr * Math.cos(a), y + rr * Math.sin(a)); }
  c.closePath(); c.fill();
}
// builder preview: the whole rocket standing on the pad, labelled
function drawPreview() {
  const cv = $('rocketPreview');
  if (!cv || !cv.clientWidth) return;
  const cfg = readCfg(), dpr = window.devicePixelRatio || 1, w = cv.clientWidth, h = cv.clientHeight;
  cv.width = Math.round(w * dpr); cv.height = Math.round(h * dpr);
  const c = cv.getContext('2d');
  c.setTransform(dpr, 0, 0, dpr, 0, 0); c.clearRect(0, 0, w, h);
  if (!cfg.stages.length) return;
  const L = rocketLook(cfg.stages, cfg.payload, cfg.diameter), S = lookStack(L, 0), len = S.end;
  const k = Math.min(2, (h - 26) / len), half = Math.max(...L.parts.map((p) => p.w / 2 + (p.strap ? p.w * 0.36 : 0))) * k;
  const gx = Math.max(34, half + 16), gy = h - 10;
  c.strokeStyle = 'rgba(150,165,200,.35)'; c.lineWidth = 1;
  c.beginPath(); c.moveTo(8, gy + 0.5); c.lineTo(w - 8, gy + 0.5); c.stroke();
  c.save(); c.translate(gx, gy); c.rotate(-Math.PI / 2); c.scale(k, k); drawRocket(c, L, 0); c.restore();
  // labels, nudged apart so they never overlap
  const items = S.out.map(({ p, x }) => ({ y: gy - (x + p.len / 2) * k, hw: p.w / 2, t: `Stage ${p.i + 1}${p.hydro ? ' (hydrogen)' : ''}${p.strap ? ' + side boosters' : ''}` }));
  items.push({ y: gy - (S.payX + L.pay.len / 2) * k, hw: L.pay.w / 2, t: PAY_NAME[L.pay.type] });
  c.font = '600 13px system-ui'; c.textBaseline = 'middle';
  let prev = Infinity;
  const lx = gx + half + 14;
  for (const it of items) {
    const ty = Math.min(it.y, prev - 16);
    prev = ty;
    c.strokeStyle = 'rgba(150,165,200,.45)';
    c.beginPath(); c.moveTo(gx + it.hw * k + 2, it.y); c.lineTo(lx - 4, ty); c.stroke();
    c.fillStyle = '#e8eefa'; c.fillText(it.t, lx, ty);
  }
  c.fillStyle = '#aeb9d0'; c.textBaseline = 'top';
  c.fillText(`About ${Math.round(len / LOOK_PX)} m tall`, 8, 6);
}
let lastStage = 0, debris = [];

// ---------- "i" buttons: what each part of the build actually does ----------
const INFO = {
  stages: 'A rocket is built in pieces called stages, stacked on top of each other. When a stage runs out of fuel, it falls off, so the rocket doesn\'t have to drag an empty tank around. That\'s the trick that makes space travel possible. One stage can barely reach orbit. Two or three can go much farther.',
  booster: 'The booster is the bottom stage. It does the hardest job: lifting the whole rocket off the ground. A bigger booster has more fuel and more power, but it\'s also heavier. If it can\'t push harder than the rocket weighs, it sits on the pad burning fuel until it\'s light enough to lift off, which wastes a lot of fuel.',
  s2: 'Stage 2 takes over once the booster is empty and drops away. The rocket just got a lot lighter, so the same push now goes much further. A bigger stage 2 adds more speed, but the booster has to lift it first.',
  s3: 'Stage 3 does the same trick one more time. It\'s also the stage that flies the rest of the trip: leaving Earth, fixing the path along the way, and slowing down to stop at the end. The more fuel it has, the farther you can go.',
  engine: 'This picks the fuel for the top stage. Kerosene is simple and fits in a small tank. Hydrogen is about 30% more efficient, so the same amount of fuel takes you farther, but it needs a much bigger tank. The booster always uses kerosene, so this only shows up with 2 or 3 stages.',
  payload: 'The payload is what you\'re sending, like a probe or a crew capsule. Every stage has to carry it the whole way, so the heavier it is, the less far you\'ll get. A crew capsule weighs 20 times more than a probe. That\'s why only probes reach the far planets.',
  hoh: 'This moves you to a higher or lower orbit using as little fuel as possible. The engine fires once to start climbing, you coast halfway around the planet, then it fires again at the top so you stay up there. Fun fact: higher orbits are actually slower, because gravity is weaker up there.',
  manual: 'Hold a button to fire the engine yourself. Prograde pushes you forward: you speed up, and the other side of your orbit swings higher. Retrograde pushes backward: you slow down, and the other side drops lower. That\'s how you\'d come back down. As fuel burns off, the rocket gets lighter, so each second of burning pushes a bit harder.',
  adv: '<dl>' +
    '<dt>Payload (kg)</dt><dd>How heavy the thing you\'re sending is.</dd>' +
    '<dt>Diameter (m)</dt><dd>How wide the rocket is. Wider rockets have to push through more air.</dd>' +
    '<dt>Parking orbit (km)</dt><dd>How high your first orbit is. Higher takes a bit more fuel to reach, but there\'s less air up there.</dd>' +
    '<dt>Dry</dt><dd>The weight of a stage with empty tanks: metal, engines, everything but fuel. It gets dropped when the stage is done.</dd>' +
    '<dt>Fuel</dt><dd>How much fuel the stage holds. More fuel means more speed, but each extra ton helps a little less than the last.</dd>' +
    '<dt>Thrust (kN)</dt><dd>How hard the engines push. More push means a faster climb and less fuel wasted fighting gravity.</dd>' +
    '<dt>Isp (s)</dt><dd>How efficient the engine is. Higher means more push from the same fuel.</dd></dl>',
};
const outcomeCache = new Map();
// a build's numbers, without touching the page (thrust in kN, like the parts table)
function cfgOf(b) {
  const bo = PARTS.booster[b.booster], ups = [PARTS.s2[b.s2], PARTS.s3[b.s3]].slice(0, Math.max(0, +b.stages - 1));
  const topIsp = PARTS.engine[b.engine].isp;
  const stages = [{ dry: bo.dry, fuel: bo.fuel, thrust: bo.thrust, isp: 295 }]
    .concat(ups.map((p, i) => ({ dry: p.dry, fuel: p.fuel, thrust: p.thrust, isp: i === ups.length - 1 ? topIsp : 345 })));
  return { payload: PARTS.payload[b.payload].kg, diameter: bo.d, stages };
}
function flightCfg(b) {
  const c = cfgOf(b);
  return { payload: c.payload, diameter: c.diameter, parkAlt: Math.min(1000, Math.max(150, parseFloat($('parkAlt').value) || 200)) * 1000,
    target: parseInt($('target').value, 10), stages: c.stages.map((s) => Object.assign({}, s, { thrust: s.thrust * 1000 })) };
}
const liftTW = (c) => c.stages.length ? c.stages[0].thrust / ((c.payload + c.stages.reduce((m, s) => m + s.dry + s.fuel, 0)) * G0) : 0;
// how the selected mission would go with this build (test flight + Hohmann budget), cached
function outcomeOf(c) {
  const key = JSON.stringify(c);
  if (outcomeCache.has(key)) return outcomeCache.get(key);
  const asc = P.estimateAscent(c);
  let r;
  if (!asc.ok) r = { cls: 'bad', t: 'No orbit' };
  else if (c.target < 0) r = { cls: 'good', t: 'Orbit' };
  else {
    const pl = P.missionPlan(c.target, BODIES[EARTH].R + c.parkAlt), base = pl.dep + pl.tcm, left = asc.dvLeft;
    r = left >= base + pl.capCirc ? { cls: 'good', t: 'Orbits it' } : left >= base + pl.capBound ? { cls: 'warn', t: 'Captured' }
      : left >= base ? { cls: 'warn', t: 'Flyby' } : { cls: 'bad', t: 'Falls short' };
  }
  outcomeCache.set(key, r);
  return r;
}
const INFO_TITLE = { stages: 'Number of stages', booster: 'Booster (stage 1)', s2: 'Stage 2', s3: 'Stage 3', engine: 'Top stage engine', payload: 'Payload', adv: 'Advanced numbers', hoh: 'Hohmann transfer', manual: 'Manual burns' };
// one small pop-up beside the "i" that was tapped
const pop = document.createElement('div');
pop.id = 'infoPop'; pop.hidden = true; pop.setAttribute('role', 'dialog');
document.body.appendChild(pop);
let popKey = null, popBtn = null, popGen = 0;
function closeInfo() {
  popKey = null; popBtn = null; pop.hidden = true; popGen++;
  document.querySelectorAll('.ibtn').forEach((b) => b.setAttribute('aria-expanded', 'false'));
}
function placePop() {
  if (!popKey || !popBtn) return;
  const r = popBtn.getBoundingClientRect(), vw = innerWidth, vh = innerHeight;
  if (r.bottom < 0 || r.top > vh || !r.width) { closeInfo(); return; }   // its button scrolled away or its section was folded
  const pr = $('panel').getBoundingClientRect(), side = !isPhone() && pr.left > 380;
  pop.classList.toggle('side', side); pop.classList.toggle('below', !side);
  const pw = pop.offsetWidth, ph = pop.offsetHeight;
  let x, y;
  if (side) { x = pr.left - pw - 12; y = r.top + r.height / 2 - 28; }   // to the left of the panel, over the map
  else { x = Math.min(vw - pw - 8, Math.max(8, r.left + r.width / 2 - 40)); y = r.bottom + 10; }
  y = Math.max(8, Math.min(y, vh - ph - 8));
  pop.style.left = x + 'px'; pop.style.top = y + 'px';
  pop.style.setProperty('--ay', Math.max(14, Math.min(ph - 14, r.top + r.height / 2 - y)) + 'px');   // arrow points at the button
  pop.style.setProperty('--ax', Math.max(14, Math.min(pw - 14, r.left + r.width / 2 - x)) + 'px');
}
// the pop-up's body for each key (the in-flight ones are live and refresh while open)
const LIVE_INFO = new Set(['hoh', 'manual']);
let ascLeftKey = '', ascLeftVal = 0;
function dvAvailable() {                                   // Δv you'd have in orbit (before launch: from the test flight)
  if (sim.phase !== 'prelaunch') return sim.dvRemaining();
  const c = readCfg(), k = JSON.stringify(c);
  if (k !== ascLeftKey) { const a = P.estimateAscent(c); ascLeftKey = k; ascLeftVal = a.ok ? a.dvLeft : 0; }
  return ascLeftVal;
}
function infoBody(key) {
  let html = key === 'adv' ? INFO.adv : `<p>${INFO[key]}</p>`;
  if (key === 'hoh') {
    const el = sim.relElements(), inOrbit = sim.phase === 'orbit' && el.e < 0.05;
    const b = inOrbit ? BODIES[sim.ref] : BODIES[EARTH], r1 = inOrbit ? el.r : BODIES[EARTH].R + sim.cfg.parkAlt, have = dvAvailable();
    html += `<div class="ihead">${inOrbit ? `You're orbiting <b>${dist(r1 - b.R)}</b> above ${nm(b)}.`
      : `You're not in orbit yet, so this assumes your <b>${dist(r1 - b.R)}</b> starting orbit.`} Speed budget left: <b>${spd(have)}</b></div>`;
    html += '<table class="itbl"><tr><th>New height</th><th>Fuel cost</th><th>Trip time</th><th>Enough?</th></tr>';
    for (const [k, o] of Object.entries(PARTS.hoh)) {
      const hm = P.hohmann(b.GM, r1, b.R + o.km * 1000), need = Math.abs(hm.dv1) + Math.abs(hm.dv2), on = k === hohKey, ok = have >= need;
      html += `<tr class="${on ? 'on' : ''}"><td>${num(o.km)} km${on ? '<small>picked now</small>' : ''}</td><td>${spd(need)}</td>` +
        `<td>${dur(hm.tTransfer)}</td><td class="${ok ? 'good' : 'bad'}">${ok ? 'Yes' : `Need ${spd(need - have)} more`}</td></tr>`;
    }
    html += '</table><div class="ifoot">Fuel cost is measured as speed, the same way as your speed budget. Trip time is the coast between the two engine burns. This only works from a roughly round orbit.</div>';
  } else if (key === 'manual') {
    const el = sim.relElements(), b = BODIES[sim.ref], st = sim.stageInfo(), m = sim.mass(), a = st.thrust / m;
    const ok = ['orbit', 'free'].includes(sim.phase) && sim.hasFuel();
    const status = ok ? '<span class="good">Ready: hold a button to fire the engine.</span>' : !sim.hasFuel() ? '<span class="bad">Out of fuel.</span>'
      : 'These work once you\'re in orbit or coasting (not during launch or automatic burns).';
    const row = (k, v) => `<tr><td>${k}</td><td>${v}</td></tr>`;
    html += `<div class="ihead">${status}</div><table class="itbl kv">` +
      row(`Speed now (around ${nm(b)})`, spd(el.v)) +
      row(`Engine strength (stage ${sim.stage + 1})`, num(st.thrust / 1000) + ' kN') +
      row('Rocket weight now', kg(m)) +
      row('Speed gained per second held', `about ${spd(a)}`) +
      row('Speed budget left', spd(sim.dvRemaining())) +
      row('Fuel lasts if you keep holding', dur(sim.burnTimeAll())) + '</table>' +
      '<div class="ifoot">Hold a button and watch the weight drop while the speed gained per second goes up.</div>';
  } else if (key !== 'adv') {
    const base = build || PRESETS.moon;
    const cur = P.stagedDv(flightCfg(base)), tgt = parseInt($('target').value, 10);
    const where = tgt < 0 ? 'Earth orbit' : nm(BODIES[tgt]);
    html += `<div class="ihead">${build ? '' : 'Your numbers were edited by hand, so this compares the Moon rocket. '}How each option does (trip: <b>${esc(where)}</b>):</div>`;
    html += '<table class="itbl"><tr><th>Option</th><th>Speed budget</th><th>Lift-off push</th><th>Trip</th></tr>';
    for (const o of Object.keys(PARTS[key])) {
      const c = flightCfg(Object.assign({}, base, { [key]: o })), dv = P.stagedDv(c), tw = liftTW(c), d = dv - cur, on = base[key] === o;
      html += `<tr class="${on ? 'on' : ''}"><td>${chipLabel(key, PARTS[key][o])}${on ? '<small>picked now</small>' : ''}</td>` +
        `<td>${spd(dv)}${!on && Math.abs(d) >= 1 ? `<small class="${d > 0 ? 'good' : 'bad'}">${d > 0 ? '+' : '−'}${num(Math.abs(d))}</small>` : ''}</td>` +
        `<td class="${tw < 1 ? 'bad' : ''}">${tw.toFixed(2)}×${tw < 1 ? '<small>waits on pad</small>' : ''}</td><td data-o="${o}">…</td></tr>`;
    }
    html += '</table><div class="ifoot"><b>Speed budget</b> is how much speed the rocket can add using all its fuel (the Δv shown elsewhere in the app). <b>Lift-off push</b> above 1× means the engines push harder than the rocket weighs, so it lifts off right away; below 1×, it sits on the pad burning fuel until it\'s light enough. <b>Trip</b> comes from a quick practice flight.</div>';
  }
  return html;
}
let popRendered = 0;
function renderInfo(bodyOnly) {
  const key = popKey;
  if (!key) return;
  popRendered = performance.now();
  if (!bodyOnly || !pop.querySelector('.pbody')) {
    pop.innerHTML = `<div class="phead"><b>${INFO_TITLE[key]}</b><button type="button" class="pclose" aria-label="Close">×</button></div><div class="pbody"></div>`;
    pop.querySelector('.pclose').onclick = closeInfo;
  }
  pop.querySelector('.pbody').innerHTML = infoBody(key);
  pop.hidden = false;
  document.querySelectorAll('.ibtn').forEach((b) => b.setAttribute('aria-expanded', b.dataset.info === key));
  placePop();
  // fill in the mission column one row at a time so the page never freezes
  const base = build || PRESETS.moon, gen = ++popGen, cells = [...pop.querySelectorAll('td[data-o]')];
  let i = 0;
  const step = () => {
    if (popGen !== gen || popKey !== key || i >= cells.length) return;
    const td = cells[i++], r = outcomeOf(flightCfg(Object.assign({}, base, { [key]: td.dataset.o })));
    td.className = r.cls; td.textContent = r.t;
    setTimeout(step, 0);
  };
  setTimeout(step, 20);
}
function addInfo(labelEl, key) {
  const btn = document.createElement('button');
  btn.type = 'button'; btn.className = 'ibtn'; btn.dataset.info = key; btn.textContent = 'i';
  btn.title = 'What does this do?'; btn.setAttribute('aria-label', 'What does this do?'); btn.setAttribute('aria-expanded', 'false');
  labelEl.appendChild(btn);
  btn.addEventListener('click', (e) => {
    e.preventDefault(); e.stopPropagation();
    if (popKey === key) { closeInfo(); return; }
    popKey = key; popBtn = btn; renderInfo();
    // phones: if it won't fit under the button, scroll the button up so the pop-up opens right below it
    const r = btn.getBoundingClientRect();
    if (pop.classList.contains('below') && r.bottom + pop.offsetHeight + 18 > innerHeight) { (isPhone() ? $('panel') : window).scrollBy(0, r.top - 64); placePop(); }
  });
}
document.querySelectorAll('.pick').forEach((pk) => {
  const chips = pk.querySelector('.chips');
  if (chips && INFO[chips.dataset.key]) addInfo(pk.querySelector('.lbl'), chips.dataset.key);
});
addInfo(document.querySelector('details.adv > summary'), 'adv');
document.querySelectorAll('h3').forEach((h) => {
  if (/Hohmann/.test(h.textContent)) addInfo(h, 'hoh');
  else if (/Manual burns/.test(h.textContent)) addInfo(h, 'manual');
});
// tap anywhere else, or press Esc, to close it; keep it beside its button while scrolling
// using other controls keeps it open (so you can hold a burn and watch the numbers); tapping the map or empty space closes it
document.addEventListener('pointerdown', (e) => { if (popKey && !pop.contains(e.target) && !e.target.closest('.ibtn, button, select, input, summary')) closeInfo(); });
document.addEventListener('keydown', (e) => { if (e.key === 'Escape' && popKey) { e.preventDefault(); closeInfo(); } });
window.addEventListener('resize', placePop);
window.addEventListener('scroll', placePop, true);

$('parkAlt').value = 200;
applyBuild();
let sim = new P.Sim(readCfg());

// ---------- pre-launch prediction ----------
let verdictTimer = null;
function scheduleVerdict() { clearTimeout(verdictTimer); verdictTimer = setTimeout(updateVerdict, 250); }
function updateVerdict() {
  const cfg = readCfg();
  if (popKey) renderInfo();
  // build summary: TWR and dv per stage (rocket equation)
  let m = cfg.payload; cfg.stages.forEach((s) => (m += s.dry + s.fuel));
  const rows = [];
  let mm = m;
  cfg.stages.forEach((s, i) => {
    const dv = s.fuel > 0 ? s.isp * G0 * Math.log(mm / (mm - s.fuel)) : 0;
    const twr = s.thrust / (mm * G0);
    rows.push(`Stage ${i + 1}: Δv <b>${spd(dv)}</b>, thrust/weight <b class="${i === 0 && twr < 1 ? 'bad' : ''}">${twr.toFixed(2)}</b>`);
    mm -= s.dry + s.fuel;
  });
  drawPreview();
  $('build').innerHTML = `Liftoff mass <b>${kg(m)}</b> · total Δv <b>${spd(P.stagedDv(cfg))}</b><br>` + rows.join('<br>');

  if (!cfg.stages.length) { $('verdict').innerHTML = '<div class="head bad">Add at least one stage.</div>'; return; }
  const asc = P.estimateAscent(cfg);
  const tgt = cfg.target;
  let html = '';
  if (!asc.ok) {
    html = `<div class="head bad">Won't reach orbit</div>Runs out of fuel during launch after using ${spd(asc.dvUsed)}. Getting to orbit takes about 8,800 to 10,000 m/s. Try more fuel, more stages or a higher Isp.`;
  } else if (tgt < 0) {
    html = `<div class="head good">Reaches Earth orbit</div>Uses ${spd(asc.dvUsed)} to get to orbit (${dur(asc.time)}), with <b>${spd(asc.dvLeft)}</b> left over.`;
  } else {
    const b = BODIES[tgt], plan = P.missionPlan(tgt, BODIES[EARTH].R + cfg.parkAlt);
    const left = asc.dvLeft, base = plan.dep + plan.tcm;
    let head;
    if (left >= base + plan.capCirc) head = `<div class="head good">Should make it into a low orbit around ${nm(b)}</div>`;
    else if (left >= base + plan.capBound) head = `<div class="head warn">Should get captured into a long, stretched orbit around ${nm(b)} (not enough to make it round)</div>`;
    else if (left >= base) head = `<div class="head warn">Reaches ${nm(b)} but can't slow down: flyby</div>`;
    else head = `<div class="head bad">Not enough Δv to reach ${nm(b)} (short by ${spd(base - left)})</div>`;
    const tr = (a, v, c = '') => `<tr><td>${a}</td><td class="${c}">${v}</td></tr>`;
    html = head + '<table>' +
      tr('Launch to orbit (test flight)', spd(asc.dvUsed)) +
      tr(tgt === MOON ? 'Push toward the Moon' : `Escape Earth toward ${b.name}`, spd(plan.dep)) +
      tr('Course corrections (est.)', '~' + spd(plan.tcm)) +
      tr(`Stop at ${nm(b)}: round orbit / just captured`, `${spd(plan.capCirc)} / ${spd(plan.capBound)}`) +
      tr('<b>Your rocket</b>', '<b>' + spd(asc.dvUsed + asc.dvLeft) + '</b>') + '</table>';
    html += `<div class="note">Trip time about <b>${dur(plan.T)}</b> (half a Hohmann ellipse).`;
    if (tgt !== MOON) {
      const tw = P.nextWindow(tgt, sim.phase === 'prelaunch' ? sim.t : P.nowJ2000());
      html += ` Next launch window: <b>${dateStr(tw).slice(0, 10)}</b> (the sim jumps ahead to it).`;
    }
    html += '</div>';
  }
  $('verdict').innerHTML = html;
}

// ---------- controls ----------
function onBuildChange(markCustom) {
  if (markCustom) { $('preset').value = 'custom'; build = null; renderChips(); }
  if (sim.phase === 'prelaunch') sim.reset(readCfg());
  scheduleVerdict();
}
['payload', 'diameter', 'parkAlt'].forEach((id) => $(id).addEventListener('input', () => onBuildChange(id !== 'parkAlt')));
// parking orbit: snap back into 150 to 1,000 km when you leave the box, so what you see is what flies
$('parkAlt').addEventListener('change', () => { $('parkAlt').value = Math.min(1000, Math.max(150, parseFloat($('parkAlt').value) || 200)); onBuildChange(false); });
[0, 1, 2].forEach((i) => SF.forEach((f) => $(`s${i}_${f}`).addEventListener('input', () => onBuildChange(true))));
$('preset').addEventListener('change', (e) => { if (e.target.value !== 'custom') { loadPreset(e.target.value); onBuildChange(false); } });
$('target').addEventListener('change', () => onBuildChange(false));
$('launchBtn').onclick = () => {
  if (sim.phase !== 'prelaunch') sim.reset(readCfg());   // relaunch: start over (the route re-plans)
  sim.launch(); zoomMul = 1; sinceSnap = 0; lastSnapPhase = null;
};
$('resetBtn').onclick = () => { sim.reset(readCfg()); skipping = false; scheduleVerdict(); };
let flashMsg = '', flashUntil = 0;
function flash(msg) { flashMsg = msg; flashUntil = performance.now() + 5000; }
$('hohBtn').onclick = () => { const e = sim.startHohmann(PARTS.hoh[hohKey].km * 1000); if (e) { sim.log(e, 'bad'); flash(e); } };
function holdButton(btn, dir) {
  const on = (e) => { e.preventDefault(); if (btn.disabled) return; sim.manual = dir; btn.classList.add('active'); };
  const off = () => {
    if (sim.manual === dir) sim.manual = 0;
    if (btn.classList.contains('active')) sim.planGen = P.nextGen();   // the path changed: re-plan the route
    btn.classList.remove('active');
  };
  btn.addEventListener('pointerdown', on);
  ['pointerup', 'pointerleave', 'pointercancel'].forEach((ev) => btn.addEventListener(ev, off));
}
holdButton($('proBtn'), 1);
holdButton($('retroBtn'), -1);

// time warp
const WARPS = [1, 10, 100, 1e3, 1e4, 1e5, 1e6, 1e7];
let wi = 3, paused = false, skipping = false, effWarp = 1000;
let autoOn = true, autoW = 10;              // automatic time warp (on by default)
const fmtWarp = (w) => (w < 1e4 ? num(Math.round(w)) : w < 1e6 ? num(w / 1e3) + 'k' : num(w / 1e6, 1) + 'M') + '×';
// pause / play as matching icons (font symbols come out different sizes, and phones can turn them into emoji)
const PAUSE_ICON = '<svg viewBox="0 0 16 16" width="16" height="16" aria-hidden="true"><rect x="3" y="2" width="3.6" height="12" rx="1" fill="currentColor"/><rect x="9.4" y="2" width="3.6" height="12" rx="1" fill="currentColor"/></svg>';
const PLAY_ICON = '<svg viewBox="0 0 16 16" width="16" height="16" aria-hidden="true"><path d="M4 2.2v11.6c0 .6.7 1 1.2.6l8.6-5.8c.4-.3.4-1 0-1.3L5.2 1.6C4.7 1.3 4 1.6 4 2.2z" fill="currentColor"/></svg>';
function updateWarpUI() {
  $('pauseBtn').innerHTML = paused ? PLAY_ICON : PAUSE_ICON;
  $('pauseBtn').title = paused ? 'Play (Space)' : 'Pause (Space)';
  $('pauseBtn').setAttribute('aria-label', paused ? 'Play' : 'Pause');
  $('autoBtn').classList.toggle('on', autoOn);
  $('skipBtn').textContent = skipping ? 'Stop skip' : 'Next event »';
}
$('pauseBtn').onclick = () => { paused = !paused; updateWarpUI(); };

// pressing + or - switches to manual, starting from the speed Auto was using
function leaveAuto() {
  if (!autoOn) return;
  autoOn = false;
  wi = Math.max(0, Math.min(WARPS.length - 1, Math.round(Math.log10(Math.max(1, autoW)))));
}
$('autoBtn').onclick = () => { autoOn = !autoOn; if (autoOn) autoW = Math.min(autoW, WARPS[wi]); updateWarpUI(); };
$('slowBtn').onclick = () => { const was = autoOn; leaveAuto(); if (!was) wi = Math.max(0, wi - 1); skipping = false; updateWarpUI(); };
$('fastBtn').onclick = () => { const was = autoOn; leaveAuto(); if (!was) wi = Math.min(WARPS.length - 1, wi + 1); updateWarpUI(); };
const nm = (b) => (b.name === 'Moon' ? 'the Moon' : b.name);   // "around the Moon", "around Mars"
const halted = () => sim.phase === 'crashed' || sim.phase === 'stuck';   // nothing left to fly
$('skipBtn').onclick = () => { skipping = !skipping && sim.phase !== 'prelaunch' && !halted(); paused = false; updateWarpUI(); };

// rewind: hold the button, or drag the timeline
let rewinding = false, scrubbing = false, rewindAcc = 0, sinceSnap = 0, lastSnapPhase = null;
const rwBtn = $('rewindBtn'), tl = $('timeline');
rwBtn.addEventListener('pointerdown', (e) => { e.preventDefault(); rewinding = true; rewindAcc = 1; skipping = false; rwBtn.classList.add('active'); updateWarpUI(); });
['pointerup', 'pointerleave', 'pointercancel'].forEach((ev) => rwBtn.addEventListener(ev, () => { rewinding = false; rwBtn.classList.remove('active'); }));
tl.addEventListener('pointerdown', () => { scrubbing = true; skipping = false; });
['pointerup', 'pointercancel', 'change'].forEach((ev) => tl.addEventListener(ev, () => { scrubbing = false; }));
tl.addEventListener('input', () => { const i = +tl.value; if (i !== sim.snapIndex()) { sim.restoreSnapshot(i); lastLogLen = -1; } });

// camera + zoom
let viewMode = 'auto', zoomMul = 1;
$('viewSel').onchange = (e) => { if (e.target.value === 'free') { enterFree(); return; } viewMode = e.target.value; zoomMul = 1; };
const zoomBy = (f) => {
  if (viewMode === 'free') cam.freeSpan = Math.min(2e14, Math.max(2e3, cam.freeSpan * f));
  else zoomMul = Math.min(1e4, Math.max(1e-4, zoomMul * f));
};

// ---------- Free cam: drag to look around, scroll/pinch to zoom ----------
// The camera attaches to the nearest planet (or the Sun in deep space) and stays put
// while the rocket flies through the view.
function enterFree() {
  $('viewSel').value = 'free';
  if (viewMode === 'free') return;
  viewMode = 'free';
  const a = sim.ref;                                   // attach to the nearby body, keeping the exact same view
  const [ox, oy] = anchorPos(cam.anchor), [nx, ny] = anchorPos(a);
  cam.ox += ox - nx; cam.oy += oy - ny; cam.anchor = a;
  cam.freeSpan = cam.span; cam.freeRot = cam.rot; zoomMul = 1;   // keep the exact same view, including its turn
}
function rotateAt(da, X, Y) {                           // turn the view by da radians around a screen point
  const [bx, by] = fromS(X, Y);
  cam.rot += da; cam.freeRot = cam.rot; cam.c = Math.cos(cam.rot); cam.sn = Math.sin(cam.rot);
  const [ax, ay] = fromS(X, Y);
  cam.ox += bx - ax; cam.oy += by - ay; cam.x += bx - ax; cam.y += by - ay;
}
const ROT_STEP = Math.PI / 12;                          // 15 degrees per key press / button tap
$('rotL').onclick = () => { enterFree(); rotateAt(ROT_STEP, W / 2, VH / 2); };
$('rotR').onclick = () => { enterFree(); rotateAt(-ROT_STEP, W / 2, VH / 2); };
// screen point -> world point (inverse of toS)
function fromS(X, Y) {
  const s = scale(), u = (X - W / 2) / s, v = (VH / 2 - Y) / s;
  return [cam.x + u * cam.c + v * cam.sn, cam.y - u * cam.sn + v * cam.c];
}
function panBy(dxs, dys) {                              // move the view by a screen-space drag
  const s = scale(), u = dxs / s, v = -dys / s;
  cam.ox -= u * cam.c + v * cam.sn; cam.oy -= -u * cam.sn + v * cam.c;
  cam.x = anchorPos(cam.anchor)[0] + cam.ox; cam.y = anchorPos(cam.anchor)[1] + cam.oy;
}
function zoomAt(f, X, Y) {                              // zoom keeping the point under the cursor fixed
  const [bx, by] = fromS(X, Y);
  zoomBy(f);
  cam.span = cam.freeSpan;
  const [ax, ay] = fromS(X, Y);
  cam.ox += bx - ax; cam.oy += by - ay; cam.x += bx - ax; cam.y += by - ay;
}
document.addEventListener('keydown', (e) => {
  if (/INPUT|SELECT|TEXTAREA/.test(document.activeElement.tagName)) return;
  if (e.code === 'Space') {                               // Space: pause / play
    e.preventDefault();
    if (/BUTTON|SUMMARY/.test(document.activeElement.tagName)) document.activeElement.blur();
    paused = !paused; updateWarpUI(); return;
  }
  if (e.key === 'q' || e.key === 'Q' || e.key === 'e' || e.key === 'E') {   // Q / E: rotate
    enterFree(); rotateAt(/q/i.test(e.key) ? ROT_STEP : -ROT_STEP, W / 2, VH / 2); return;
  }
  const k = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] }[e.key];
  if (!k) return;
  e.preventDefault(); enterFree();
  panBy(k[0] * W * 0.12, k[1] * VH * 0.12);
});
$('zoomIn').onclick = () => zoomBy(1 / 1.6);
$('zoomOut').onclick = () => zoomBy(1.6);
const cv = $('view'), ctx = cv.getContext('2d');
cv.addEventListener('wheel', (e) => {
  e.preventDefault();
  const f = Math.exp(e.deltaY * 0.0015);
  viewMode === 'free' ? zoomAt(f, e.offsetX, e.offsetY) : zoomBy(f);
}, { passive: false });
const pts = new Map();
let pinch0 = null, twist0 = null, twistAcc = 0, dragDist = 0, turning = false;
const local = (x, y) => { const r = cv.getBoundingClientRect(); return [x - r.left, y - r.top]; };
cv.addEventListener('contextmenu', (e) => e.preventDefault());       // right-drag rotates instead
cv.addEventListener('pointerdown', (e) => {
  pts.set(e.pointerId, [e.clientX, e.clientY]); dragDist = 0; cv.setPointerCapture(e.pointerId);
  turning = e.button === 2 || e.shiftKey;               // right-drag or Shift+drag: rotate
});
cv.addEventListener('pointermove', (e) => {
  if (!pts.has(e.pointerId)) return;
  const [px, py] = pts.get(e.pointerId);
  pts.set(e.pointerId, [e.clientX, e.clientY]);
  if (pts.size === 1) {                                 // one finger / mouse drag: look around (switches to Free cam)
    dragDist += Math.hypot(e.clientX - px, e.clientY - py);
    if (dragDist > 5) {
      enterFree();
      if (turning) {                                    // circle the cursor around the center: the view spins the opposite way
        const [ax, ay] = local(px, py), [bx, by] = local(e.clientX, e.clientY), cx = W / 2, cy = VH / 2;
        if (Math.hypot(ax - cx, ay - cy) > 20 && Math.hypot(bx - cx, by - cy) > 20) {   // ignore the jumpy middle
          const a0 = Math.atan2(cy - ay, ax - cx), a1 = Math.atan2(cy - by, bx - cx);
          rotateAt(-(((a1 - a0 + 3 * Math.PI) % (2 * Math.PI)) - Math.PI), cx, cy);
        }
      }
      else panBy(e.clientX - px, e.clientY - py);
    }
  }
  if (pts.size === 2) {                                 // two fingers: pinch to zoom, twist to rotate
    const [a, b] = [...pts.values()], d = Math.hypot(a[0] - b[0], a[1] - b[1]);
    const ang = Math.atan2(b[1] - a[1], b[0] - a[0]), [mx, my] = local((a[0] + b[0]) / 2, (a[1] + b[1]) / 2);
    if (pinch0) viewMode === 'free' ? zoomAt(pinch0 / d, mx, my) : zoomBy(pinch0 / d);
    if (twist0 !== null) {
      const da = ((ang - twist0 + 3 * Math.PI) % (2 * Math.PI)) - Math.PI;
      twistAcc += da;
      if (viewMode === 'free' || Math.abs(twistAcc) > 0.2) { enterFree(); rotateAt(-da, mx, my); }
    }
    pinch0 = d; twist0 = ang;
  }
});
['pointerup', 'pointercancel', 'pointerleave'].forEach((ev) => cv.addEventListener(ev, (e) => {
  if (ev === 'pointerup' && pts.size === 1 && dragDist < 5) {   // tap on the compass: turn back to the original orientation
    const [x, y] = local(e.clientX, e.clientY);
    if (viewMode === 'free' && Math.hypot(x - (W - 30), y - (VH - 52)) < 20) cam.freeRot = 0;
  }
  pts.delete(e.pointerId); pinch0 = null; twist0 = null; twistAcc = 0;
}));

// ---------- canvas ----------
let W = 0, H = 0, DPR = 1;
function resize() {
  const r = cv.getBoundingClientRect();
  DPR = window.devicePixelRatio || 1;
  W = r.width; H = r.height;
  cv.width = Math.round(W * DPR); cv.height = Math.round(H * DPR);
}
window.addEventListener('resize', resize);
// the side panel: on phones it's a drawer that slides in over the full-screen map;
// on a PC it can be hidden so the map takes the whole window
const PHONE_MQ = '(max-width: 820px), (max-height: 500px)';   // narrow, or a phone turned sideways
const isPhone = () => matchMedia(PHONE_MQ).matches;
const panelOpen = () => (isPhone() ? document.body.classList.contains('drawer') : !document.body.classList.contains('collapsed'));
function setDrawer(open) {
  if (isPhone()) document.body.classList.toggle('drawer', open);
  else { document.body.classList.toggle('collapsed', !open); resize(); }   // the map grows into the freed space
  $('drawerBtn').setAttribute('aria-expanded', open);
  if (!open && typeof popKey !== 'undefined' && popKey) closeInfo();
  if (open) drawPreview();
}
$('drawerBtn').onclick = () => setDrawer(!panelOpen());
// P shows or hides the panel
document.addEventListener('keydown', (e) => {
  if ((e.key === 'p' || e.key === 'P') && !/INPUT|SELECT|TEXTAREA/.test(document.activeElement.tagName)) setDrawer(!panelOpen());
});
$('drawerClose').onclick = () => setDrawer(false);
$('scrim').onclick = () => setDrawer(false);
// launching or starting a transfer closes the drawer so you can watch it happen
['launchBtn', 'hohBtn'].forEach((id) => $(id).addEventListener('click', () => { if (isPhone()) setDrawer(false); }));
document.addEventListener('keydown', (e) => { if (e.key === 'Escape' && !e.defaultPrevented && document.body.classList.contains('drawer')) setDrawer(false); });   // Esc closes one layer at a time
window.addEventListener('resize', drawPreview);
document.querySelectorAll('details').forEach((dt) => dt.addEventListener('toggle', drawPreview));
resize();

const stars = Array.from({ length: 260 }, () => ({ x: Math.random(), y: Math.random(), b: Math.random() }));
const cam = { anchor: 'rocket', ox: 0, oy: 0, span: 60e3, x: 0, y: 0, rot: 0, c: 1, sn: 0 };
const anchorPos = (a) => (a === 'rocket' ? [sim.s.x, sim.s.y] : [sim.B.px[a], sim.B.py[a]]);

function camTarget() {
  if (viewMode === 'free') return { anchor: cam.anchor, span: cam.freeSpan, rot: cam.freeRot || 0, free: true };
  const ref = sim.ref, rel = sim.rel(), r = Math.hypot(rel.x, rel.y), M = sim.mission;
  const relE = sim.rel(EARTH), altE = Math.hypot(relE.x, relE.y) - BODIES[EARTH].R;
  let mode = viewMode;
  if (mode === 'auto') {
    if ((sim.phase === 'prelaunch' || sim.phase === 'ascent') && altE < 150e3) mode = 'rocket';
    else if (M && !sim.outcome && ['parking', 'depart', 'cruise', 'tcm'].includes(sim.phase)) mode = 'follow';   // middle of the trip
    else mode = ref === SUN ? 'system' : 'local';
  }
  if (mode === 'follow') {
    // keep the rocket in the middle, zoomed out enough to show the nearby body and where we're headed
    const d = (i) => Math.hypot(sim.s.x - sim.B.px[i], sim.s.y - sim.B.py[i]);
    let ext = Math.max(d(ref), BODIES[ref].R * 3);
    if (M) ext = Math.max(ext, d(M.target) * 1.05);
    return { anchor: 'rocket', span: ext * 2.6 };
  }
  if (mode === 'local' && ref === SUN) mode = 'system';
  if (mode === 'rocket') return { anchor: 'rocket', span: Math.max(40e3, (r - BODIES[ref].R) * 3), rot: Math.PI / 2 - Math.atan2(rel.y, rel.x) };
  if (mode === 'local') {
    const b = BODIES[ref], el = sim.relElements();
    let ext = Math.max(r, b.R * 1.6);
    if (el.e < 1 && el.ra < b.soi) ext = Math.max(ext, el.ra);
    if (M && M.target === MOON && ref === EARTH && sim.phase !== 'ascent') ext = Math.max(ext, BODIES[MOON].a * 1.08);
    return { anchor: ref, span: Math.min(ext * 2.6, b.soi * 2.4) };
  }
  let ext = Math.max(Math.hypot(sim.s.x, sim.s.y), BODIES[EARTH].a * 1.1);
  if (M) ext = Math.max(ext, BODIES[M.target === MOON ? EARTH : M.target].a * 1.08);
  return { anchor: SUN, span: ext * 2.6 };
}
function updateCam() {
  const t = camTarget();
  if (t.anchor !== cam.anchor) {
    const [ax, ay] = anchorPos(cam.anchor), [bx, by] = anchorPos(t.anchor);
    cam.ox += ax - bx; cam.oy += ay - by; cam.anchor = t.anchor;
  }
  if (!t.free) { cam.ox *= 0.8; cam.oy *= 0.8; }       // free cam keeps where you dragged it
  const ts = t.free ? t.span : t.span * zoomMul;
  cam.span = t.free ? ts : Math.exp(Math.log(cam.span) + (Math.log(ts) - Math.log(cam.span)) * 0.18);
  // in rocket view, turn the camera so "up" (away from the planet) points up the screen
  const tr = t.rot || 0;
  let dr = ((tr - cam.rot + Math.PI) % (2 * Math.PI) + 2 * Math.PI) % (2 * Math.PI) - Math.PI;
  cam.rot += Math.abs(dr) < 1e-3 ? dr : dr * 0.25;
  cam.c = Math.cos(cam.rot); cam.sn = Math.sin(cam.rot);
  const [ax, ay] = anchorPos(cam.anchor);
  cam.x = ax + cam.ox; cam.y = ay + cam.oy;
}
// VH = height of the view not covered by the toolbar; the camera centers in that area
let VH = 400;
const scale = () => Math.min(W, VH) / cam.span;
const toS = (x, y) => {
  const s = scale(), dx = x - cam.x, dy = y - cam.y;
  return [W / 2 + (dx * cam.c - dy * cam.sn) * s, VH / 2 - (dx * cam.sn + dy * cam.c) * s];
};
const screenAngle = (dx, dy) => Math.atan2(-(dx * cam.sn + dy * cam.c), dx * cam.c - dy * cam.sn);

// circle that stays smooth even when it is millions of pixels wide
function circlePath(cx, cy, R, closed) {
  const s = scale(), pr = R * s, [sx, sy] = toS(cx, cy), diag = Math.hypot(W, H);
  const dc = Math.hypot(sx - W / 2, sy - VH / 2);
  if (dc - pr > diag) return false;                                   // off screen
  if (pr - dc > diag) {                                               // screen is entirely inside it
    if (!closed) return false;
    ctx.beginPath(); ctx.rect(0, 0, W, H); return true;
  }
  ctx.beginPath();
  if (pr < 20000) { ctx.arc(sx, sy, pr, 0, 2 * Math.PI); return true; }
  const ac = Math.atan2(VH / 2 - sy, W / 2 - sx);       // screen angle from its center toward the view
  const half = Math.min(Math.PI, Math.sqrt((4 * diag) / pr) + diag / pr);
  const n = 360;
  for (let i = 0; i <= n; i++) {
    const a = ac - half + (2 * half * i) / n;
    const px = sx + pr * Math.cos(a), py = sy + pr * Math.sin(a);
    i ? ctx.lineTo(px, py) : ctx.moveTo(px, py);
  }
  if (closed) ctx.closePath();
  return true;
}

function drawBody(i, isTarget) {
  const b = BODIES[i], s = scale(), [x, y] = toS(sim.B.px[i], sim.B.py[i]);
  const minPx = i === SUN ? 6 : i === MOON ? 2 : 3;
  const pr = Math.max(b.R * s, minPx);
  if (i === SUN) {
    const g = ctx.createRadialGradient(x, y, 0, x, y, pr * 4);
    g.addColorStop(0, 'rgba(255,210,90,.55)'); g.addColorStop(1, 'rgba(255,210,90,0)');
    ctx.fillStyle = g; ctx.beginPath(); ctx.arc(x, y, pr * 4, 0, 7); ctx.fill();
  }
  if (b.R * s >= minPx) {
    if (!circlePath(sim.B.px[i], sim.B.py[i], b.R, true)) return;
  } else { ctx.beginPath(); ctx.arc(x, y, pr, 0, 7); }
  if (pr < 20000) {
    const g = ctx.createRadialGradient(x - pr * 0.3, y - pr * 0.3, pr * 0.1, x, y, pr);
    g.addColorStop(0, shade(b.color, 1.25)); g.addColorStop(1, shade(b.color, 0.6));
    ctx.fillStyle = g;
  } else ctx.fillStyle = b.color;
  ctx.fill();
  if (i === EARTH && b.R * s > 40) {     // Karman line (100 km): edge of space
    if (circlePath(sim.B.px[i], sim.B.py[i], b.R + 100e3, false)) { ctx.strokeStyle = 'rgba(140,190,255,.35)'; ctx.lineWidth = 1; ctx.stroke(); }
  }
  const [ex, ey] = toS(sim.B.px[EARTH], sim.B.py[EARTH]);
  const crowded = i === MOON && Math.hypot(x - ex, y - ey) < 16;      // Moon label would overlap Earth's
  if (pr < 40 && !crowded && x > -50 && x < W + 50 && y > -50 && y < H + 50) {
    haloText(b.name, x + pr + 5, y - pr - 3, isTarget ? '#ffb85c' : '#e8eefa', (isTarget ? '700 ' : '600 ') + '14px system-ui');
    if (isTarget) { ctx.strokeStyle = '#ffb347'; ctx.lineWidth = 1.2; ctx.beginPath(); ctx.arc(x, y, pr + 6, 0, 7); ctx.stroke(); }
  }
}
// text with a dark outline so labels stay readable on top of orbit lines and stars
function haloText(t, x, y, color, font) {
  ctx.font = font; ctx.lineJoin = 'round'; ctx.lineWidth = 3.5; ctx.strokeStyle = 'rgba(4,6,12,.92)';
  ctx.strokeText(t, x, y); ctx.fillStyle = color; ctx.fillText(t, x, y);
}
function shade(hex, f) {
  const n = parseInt(hex.slice(1), 16), c = (v) => Math.max(0, Math.min(255, Math.round(v * f)));
  return `rgb(${c(n >> 16)},${c((n >> 8) & 255)},${c(n & 255)})`;
}

// ---------- the predicted route (blue line) ----------
// A hidden copy of the rocket flies the whole mission ahead of time; its path is the route.
// It re-plans only when the path changes (after a burn, a manual burn, a new build).
let route = null, nextRoute = null;
const anchorBuf = P.makeBuf();
function updateRoute() {
  if (nextRoute && nextRoute.gen !== sim.planGen) nextRoute = null;
  if (!nextRoute && (!route || route.gen !== sim.planGen)) nextRoute = new P.RoutePredictor(sim);
  if (nextRoute && nextRoute.work(6)) { route = nextRoute; nextRoute = null; }
  // flew past the end of the drawn route (e.g. many laps of a final orbit): extend it
  if (route && route.done && !nextRoute && route.gen === sim.planGen && route.pts.length &&
      sim.phase !== 'prelaunch' && !halted() && sim.t > route.pts[route.pts.length - 1].t) sim.planGen = P.nextGen();
}
// Which point of view to draw paths from (shared by the blue route and the orange trail,
// so they always line up):
//  - arrived at the target: everything as seen from the target
//  - near the body we're at now: around that body (moves with it, like an orbit should)
//  - everything else: along the "backbone" (fixed to the Sun on planet trips, to Earth on Moon trips)
function viewFrame() {
  const M = sim.mission;
  const helio = route ? route.segs.some((sg) => sg.ref === SUN) : !!(M && M.target !== MOON);
  // Free cam: one fixed point of view (the body the camera rides with) that never switches
  if (viewMode === 'free') return { free: true, A: cam.anchor, F: cam.anchor, Tg: route ? route.target : M ? M.target : -1, helio, pre: false, earthFrame: false };
  const pre = sim.phase === 'prelaunch' && helio;     // on the pad: show the trip where it will really happen
  const F = pre ? SUN : sim.ref;
  const Tg = route ? route.target : M ? M.target : -1;
  return { F, Tg, helio, pre, earthFrame: !helio && F === EARTH };
}
// Free cam: each stretch of a path (route or trail) is drawn the way it looks from the body it's near: one smooth arc
// around the Sun while cruising, clean orbits around a planet. The stretches are joined end to end, and the one the
// rocket is in sits around its body's current position, so the rocket is always on the line. (Drawing a years-long trip
// as seen from Earth instead makes it loop once a year, because Earth keeps circling the Sun.)
// runs = [{ref, i0, i1}] in time order; returns { C: one offset per run (point p of run k goes at p.x + C[k]), c: the rocket's run }
function freeOffsets(pts, runs) {
  const B = sim.B, n = runs.length, C = new Array(n);
  const gap = (r) => (sim.t < pts[r.i0].t ? pts[r.i0].t - sim.t : sim.t > pts[r.i1].t ? sim.t - pts[r.i1].t : 0);
  let c = -1, best = Infinity;
  for (const pass of [true, false]) {                  // the rocket's own body first, else just the nearest in time
    runs.forEach((r, k) => { if ((!pass || r.ref === sim.ref) && gap(r) < best) { best = gap(r); c = k; } });
    if (c >= 0) break;
  }
  C[c] = [B.px[runs[c].ref], B.py[runs[c].ref]];
  const seenFrom = (k, q) => { const [bx, by] = P.bodyPos(runs[k].ref, q.t); return [q.X - bx, q.Y - by]; };
  for (let k = c + 1; k < n; k++) { const q = pts[runs[k - 1].i1], [ux, uy] = seenFrom(k, q); C[k] = [q.x + C[k - 1][0] - ux, q.y + C[k - 1][1] - uy]; }
  for (let k = c - 1; k >= 0; k--) { const q = pts[runs[k + 1].i0], [ux, uy] = seenFrom(k, q); C[k] = [q.x + C[k + 1][0] - ux, q.y + C[k + 1][1] - uy]; }
  return { C, c };
}
function trailRuns(t) {
  const runs = [];
  t.forEach((p, i) => { const r = runs[runs.length - 1]; if (r && r.ref === p.ref) r.i1 = i; else runs.push({ ref: p.ref, i0: i, i1: i }); });
  return runs;
}
function place(p, vf) {
  const B = sim.B;
  if (vf.Tg >= 0 && vf.F === vf.Tg) return [B.px[vf.Tg] + p.X - p.tx, B.py[vf.Tg] + p.Y - p.ty];
  if (p.ref === vf.F) return [B.px[vf.F] + p.x, B.py[vf.F] + p.y];
  if (vf.earthFrame) return [B.px[EARTH] + p.X - p.ex, B.py[EARTH] + p.Y - p.ey];
  return [p.X, p.Y];
}
function drawRoute() {
  if (!route || route.pts.length < 2) return false;
  const vf = viewFrame(), { F, Tg, pre } = vf, B = sim.B, pts = route.pts;
  const last = route.segs[route.segs.length - 1];
  let ax = 0, ay = 0;                                 // the final orbit is parked where we'll meet that body
  if (!vf.free && last.ref !== F && last.ref !== SUN) {
    P.computeBodies(last.ta, anchorBuf);
    if (vf.earthFrame) { ax = B.px[EARTH] + anchorBuf.px[last.ref] - anchorBuf.px[EARTH]; ay = B.py[EARTH] + anchorBuf.py[last.ref] - anchorBuf.py[EARTH]; }
    else { ax = anchorBuf.px[last.ref]; ay = anchorBuf.py[last.ref]; }
  }
  const fo = vf.free ? freeOffsets(pts, route.segs) : null;
  if (fo) {
    // the real flight and its predicted copy take slightly different time steps, so on a years-long trip they can drift
    // a hair apart (about 0.02% of the distance); shift the line by that hair so it runs exactly through the rocket at any zoom
    const sg = route.segs[fo.c];
    if (sim.t >= pts[sg.i0].t && sim.t <= pts[sg.i1].t) {
      let i = sg.i0;
      while (i < sg.i1 && pts[i + 1].t <= sim.t) i++;
      const a = pts[i], b = pts[Math.min(i + 1, sg.i1)], u = b.t > a.t ? (sim.t - a.t) / (b.t - a.t) : 0;
      const ex = sim.s.x - B.px[sg.ref] - (a.x + (b.x - a.x) * u), ey = sim.s.y - B.py[sg.ref] - (a.y + (b.y - a.y) * u);
      for (const c of fo.C) { c[0] += ex; c[1] += ey; }
    }
  }
  ctx.beginPath();
  let pen = false;
  route.segs.forEach((sg, k) => {
    for (let i = sg.i0; i <= sg.i1; i++) {
      const p = pts[i];
      const parked = !vf.free && sg === last && p.t >= sg.ta && !(Tg >= 0 && F === Tg) && p.ref !== F;
      const [x, y] = fo ? [p.x + fo.C[k][0], p.y + fo.C[k][1]] : parked ? [ax + p.x, ay + p.y] : place(p, vf);
      const [px, py] = toS(x, y);
      if (Math.abs(px) > 2e5 || Math.abs(py) > 2e5) { pen = false; continue; }
      pen ? ctx.lineTo(px, py) : ctx.moveTo(px, py);
      pen = true;
    }
  });
  ctx.strokeStyle = 'rgba(90,176,255,.85)'; ctx.lineWidth = 1.5; ctx.stroke();
  // markers: where we'll meet the destination, and (before launch) where Earth will be at launch
  const ghostMark = (x, y, label) => {
    const [px, py] = toS(x, y);
    if (px < -50 || px > W + 50 || py < -50 || py > VH + 50) return;
    ctx.setLineDash([3, 3]); ctx.strokeStyle = 'rgba(255,179,71,.9)'; ctx.lineWidth = 1.2;
    ctx.beginPath(); ctx.arc(px, py, 7, 0, 7); ctx.stroke(); ctx.setLineDash([]);
    haloText(label, px + 11, py + 16, '#ffc06e', '600 13px system-ui');
  };
  if (fo) {                                            // the arrival stretch is drawn around where the destination will be
    const k = route.segs.length - 1;
    if (Tg >= 0 && last.ref === Tg && fo.c !== k) ghostMark(fo.C[k][0], fo.C[k][1], `${BODIES[Tg].name} on arrival`);
  } else {
    if (last.ref === Tg && F !== Tg) ghostMark(ax, ay, `${BODIES[Tg].name} on arrival`);
    if (pre) ghostMark(pts[0].ex, pts[0].ey, 'Earth at launch');
  }
  return true;
}

function drawConic(haveRoute) {
  if (sim.phase === 'prelaunch' || sim.phase === 'crashed') return;
  const ref = sim.ref, b = BODIES[ref], el = sim.relElements();
  if (el.p < 1000) return;
  const cx = sim.B.px[ref], cy = sim.B.py[ref];
  const rMax = ref === SUN ? 60 * AU : b.soi * 1.15;
  const maxNu = el.e < 1 ? Math.PI : Math.acos(-1 / el.e) * 0.995;
  ctx.beginPath();
  let pen = false;
  const n = 500;
  for (let i = 0; i <= n; i++) {
    const nu = -maxNu + (2 * maxNu * i) / n, r = el.p / (1 + el.e * Math.cos(nu));
    if (r > rMax || r < 0) { pen = false; continue; }
    const a = el.omega + nu * Math.sign(el.h || 1);
    const [px, py] = toS(cx + r * Math.cos(a), cy + r * Math.sin(a));
    pen ? ctx.lineTo(px, py) : ctx.moveTo(px, py);
    pen = true;
  }
  if (!haveRoute) { ctx.strokeStyle = 'rgba(90,176,255,.9)'; ctx.lineWidth = 1.5; ctx.stroke(); }
  const mark = (r, ang, label, color) => {
    const [px, py] = toS(cx + r * Math.cos(ang), cy + r * Math.sin(ang));
    ctx.fillStyle = color; ctx.beginPath(); ctx.arc(px, py, 3.5, 0, 7); ctx.fill();
    const [bx, by] = toS(cx, cy);
    if (Math.hypot(px - bx, py - by) < 30) return;          // too close to the planet's own label
    haloText(`${label} ${dist(r - b.R)}`, px + 7, py - 7, color, '600 13px system-ui');
  };
  if (el.e > 0.003) {
    if (el.rp > b.R) mark(el.rp, el.omega, 'Pe', '#9be7ff');
    if (el.e < 1 && el.ra < rMax) mark(el.ra, el.omega + Math.PI, 'Ap', '#ffd27a');
  }
}

function draw() {
  VH = Math.max(120, H - $('toolbar').offsetHeight - 24);
  updateCam();
  ctx.setTransform(DPR, 0, 0, DPR, 0, 0);
  ctx.fillStyle = '#04060c'; ctx.fillRect(0, 0, W, H);
  stars.forEach((st) => { ctx.fillStyle = `rgba(255,255,255,${0.2 + st.b * 0.6})`; ctx.fillRect(st.x * W, st.y * H, 1.2, 1.2); });
  const s = scale(), M = sim.mission, tgt = M ? M.target : -1;

  // orbits of the planets and the Moon
  ctx.lineWidth = 1;
  for (let i = 1; i <= 8; i++) {
    if (circlePath(0, 0, BODIES[i].a, false)) { ctx.strokeStyle = i === tgt ? 'rgba(255,179,71,.45)' : 'rgba(150,165,200,.16)'; ctx.stroke(); }
  }
  if (BODIES[MOON].a * s > 8 && circlePath(sim.B.px[EARTH], sim.B.py[EARTH], BODIES[MOON].a, false)) {
    ctx.strokeStyle = tgt === MOON ? 'rgba(255,179,71,.45)' : 'rgba(150,165,200,.22)'; ctx.stroke();
  }
  // parking orbit target
  if (sim.phase === 'prelaunch' || sim.phase === 'ascent') {
    ctx.setLineDash([5, 6]);
    if (circlePath(sim.B.px[EARTH], sim.B.py[EARTH], BODIES[EARTH].R + sim.cfg.parkAlt, false)) { ctx.strokeStyle = 'rgba(46,204,113,.5)'; ctx.stroke(); }
    ctx.setLineDash([]);
  }

  const haveRoute = drawRoute();                       // blue: the whole predicted route (future)
  drawConic(haveRoute);                                 // still adds the Ap / Pe markers
  // orange trail on top: where we've been, drawn from the same point of view as the route so they line up
  if (sim.trail.length) {
    const vf = viewFrame(), runs = vf.free ? trailRuns(sim.trail) : null, fo = runs ? freeOffsets(sim.trail, runs) : null;
    ctx.beginPath();
    let pen = false, k = 0;
    for (let i = 0; i < sim.trail.length; i++) {
      const p = sim.trail[i];
      if (runs && i > runs[k].i1) k++;
      const [x, y] = fo ? [p.x + fo.C[k][0], p.y + fo.C[k][1]] : place(p, vf);
      const [px, py] = toS(x, y);
      if (Math.abs(px) > 2e5 || Math.abs(py) > 2e5) { pen = false; continue; }
      pen ? ctx.lineTo(px, py) : ctx.moveTo(px, py);
      pen = true;
    }
    const [rx, ry] = toS(sim.s.x, sim.s.y);
    if (pen) ctx.lineTo(rx, ry);
    ctx.strokeStyle = 'rgba(255,179,71,.85)'; ctx.lineWidth = 1.4; ctx.stroke();
  }

  for (let i = 0; i < P.N; i++) drawBody(i, i === tgt);

  // rocket: drawn from its real stages; spent stages tumble away when they separate
  const [rx, ry] = toS(sim.s.x, sim.s.y);
  const rel = sim.rel(), v = Math.hypot(rel.vx, rel.vy);
  let d = sim.thrustDir;
  if (!sim.burning && v > 1 && sim.phase !== 'prelaunch') d = { x: rel.vx / v, y: rel.vy / v };
  const ang = screenAngle(d.x, d.y), RK = 0.85, look = rocketLook(sim.stages, sim.cfg.payload, sim.cfg.diameter);
  const nowS = performance.now() / 1000;
  if (sim.stage < lastStage || sim.phase === 'prelaunch') debris = [];
  else for (let i = lastStage; i < sim.stage; i++) debris.push({ i, t0: nowS, spin: (Math.random() < 0.5 ? -1 : 1) * (1 + Math.random()), side: Math.random() - 0.5 });
  lastStage = sim.stage;
  debris = debris.filter((b) => nowS - b.t0 < 1.8);
  for (const b of debris) {
    const age = nowS - b.t0, S = lookStack(look, b.i, true), back = (S.end / 2 + 4 + age * 26) * RK, side = b.side * age * 18;
    ctx.save(); ctx.globalAlpha = 1 - age / 1.8;
    ctx.translate(rx - Math.cos(ang) * back - Math.sin(ang) * side, ry - Math.sin(ang) * back + Math.cos(ang) * side);
    ctx.rotate(ang + b.spin * age * 1.6); ctx.scale(RK * (1 - 0.6 * age / 1.8), RK * (1 - 0.6 * age / 1.8)); ctx.translate(-S.end / 2, 0);
    drawRocket(ctx, look, b.i, { only: true });
    ctx.restore();
  }
  if (sim.phase === 'crashed') drawExplosion(ctx, rx, ry);
  else {
    ctx.save(); ctx.translate(rx, ry); ctx.rotate(ang); ctx.scale(RK, RK);
    drawRocket(ctx, look, sim.stage, { burning: sim.burning });
    ctx.restore();
  }

  // compass (free cam, when turned): the needle points to the sim's "up" direction; tap it to reset
  if (viewMode === 'free' && Math.abs(Math.sin((cam.freeRot || 0) / 2)) > 0.01) {
    const cx = W - 30, cy = VH - 52, a = screenAngle(0, 1);
    ctx.fillStyle = 'rgba(10,14,24,.8)'; ctx.strokeStyle = 'rgba(140,160,200,.6)'; ctx.lineWidth = 1;
    ctx.beginPath(); ctx.arc(cx, cy, 16, 0, 7); ctx.fill(); ctx.stroke();
    ctx.save(); ctx.translate(cx, cy); ctx.rotate(a);
    ctx.fillStyle = '#ffb347'; ctx.beginPath(); ctx.moveTo(12, 0); ctx.lineTo(0, -4); ctx.lineTo(0, 4); ctx.fill();
    ctx.fillStyle = 'rgba(220,230,250,.6)'; ctx.beginPath(); ctx.moveTo(-12, 0); ctx.lineTo(0, -4); ctx.lineTo(0, 4); ctx.fill();
    ctx.restore();
  }

  // scale bar
  const target = W * 0.22 / s, pow = Math.pow(10, Math.floor(Math.log10(target)));
  const nice = [1, 2, 5, 10].map((k) => k * pow).filter((k) => k <= target).pop() || pow;
  const bw = nice * s;
  ctx.strokeStyle = 'rgba(220,230,250,.7)'; ctx.fillStyle = 'rgba(220,230,250,.8)'; ctx.lineWidth = 1.5;
  ctx.beginPath(); ctx.moveTo(W - 16 - bw, VH - 6); ctx.lineTo(W - 16, VH - 6); ctx.stroke();
  ctx.textAlign = 'right'; haloText(dist(nice), W - 16, VH - 13, '#e8eefa', '600 13px system-ui'); ctx.textAlign = 'left';
}


// ---------- panels ----------
const eq = (title, f, v, n) => `<div class="eq"><div class="t">${title}</div><div class="f">${f}</div><div class="v">${v}</div>${n ? `<div class="n">${n}</div>` : ''}</div>`;
let lastLogLen = -1;

function updatePanels() {
  if (popKey && LIVE_INFO.has(popKey) && performance.now() - popRendered > 500) renderInfo(true);
  const ref = sim.ref, b = BODIES[ref], rel = sim.rel(), el = sim.relElements();
  const m = sim.mass(), M = sim.mission, st = sim.stageInfo();
  const alt = el.r - b.R;
  const flying = sim.phase !== 'prelaunch';

  $('hud').innerHTML =
    `<div class="phase">${esc(P.PHASES[sim.phase])}${ref !== EARTH || sim.phase !== 'ascent' ? ` · near ${nm(b)}` : ''}</div>` +
    `<span class="k">Time</span><span class="v">${dateStr(sim.t)} <span class="mult">· ${paused ? 'paused' : skipping ? 'skipping' : fmtWarp(autoOn ? autoW : WARPS[wi])}</span></span>` +
    `<span class="k">Altitude</span><span class="v">${dist(Math.abs(alt) < 1 ? 0 : alt)}</span>` +
    `<span class="k">Speed</span><span class="v">${spd(el.v)}</span>` +
    `<span class="k">Δv left</span><span class="v">${spd(sim.dvRemaining())}</span>` +
    (viewMode === 'free' ? '<span class="wide">Free cam: drag to look around</span>' : '');
  $('rotL').hidden = $('rotR').hidden = viewMode !== 'free';
  $('warpLbl').textContent = skipping ? 'skipping' : fmtWarp(autoOn ? autoW : WARPS[wi]);
  // Auto picks the speed itself, so its − / + and number hide; the multiplier always shows next to the time in the HUD
  $('warpLbl').hidden = $('slowBtn').hidden = $('fastBtn').hidden = autoOn;

  const bn = $('banner');
  if (performance.now() < flashUntil) { bn.hidden = false; bn.className = 'bad'; bn.textContent = flashMsg; }
  else if (sim.outcome) { bn.hidden = false; bn.className = sim.outcome.good ? '' : 'bad'; bn.textContent = sim.outcome.text; }
  else bn.hidden = true;

  const rows = [
    ['Date', dateStr(sim.t)],
    ['Mission time', flying && sim.tLaunch ? dur(sim.t - sim.tLaunch) : '–'],
    ['Nearest big body', b.name],
    [`Altitude above ${nm(b)}`, dist(Math.abs(alt) < 1 ? 0 : alt)],
    [`Speed relative to ${nm(b)}`, spd(el.v)],
  ];
  if (M) rows.push([`Distance to ${nm(BODIES[M.target])}`, dist(Math.hypot(sim.s.x - sim.B.px[M.target], sim.s.y - sim.B.py[M.target]))]);
  rows.push(
    ['Stage', `${sim.stage + 1} of ${sim.stages.length}`],
    ['Mass (fuel in this stage)', `${kg(m)} (${kg(sim.fuelLeft[sim.stage])})`],
    ['Δv used / left', `${spd(sim.dvUsed)} / ${spd(sim.dvRemaining())}`],
    ['Periapsis', flying && el.p > 1000 ? dist(el.rp - b.R) + (el.rp < b.R ? ' (below surface!)' : '') : '–'],
    ['Apoapsis', flying && el.p > 1000 ? (el.e < 1 ? dist(el.ra - b.R) : 'escaping') : '–'],
    ['Eccentricity', flying ? el.e.toFixed(4) : '–'],
    ['Orbital period', flying && el.e < 1 ? dur(el.period) : '–'],
  );
  $('stats').innerHTML = rows.map((r) => `<tr><td>${r[0]}</td><td>${r[1]}</td></tr>`).join('');

  // ---- live equations ----
  const thrust = sim.thrust, ve = st.isp * G0;
  const pulls = [];
  for (let i = 0; i < P.N; i++) {
    const r = Math.hypot(sim.s.x - sim.B.px[i], sim.s.y - sim.B.py[i]);
    pulls.push([BODIES[i].name, (G * (BODIES[i].GM / G) * m) / (r * r)]);
  }
  pulls.sort((a, c) => c[1] - a[1]);
  const Ek = 0.5 * m * el.v * el.v, Ep = -(b.GM * m) / el.r;
  let h = '';
  h += eq("Newton's 2nd law", 'F = m a',
    `thrust ${sci(thrust, 'N')} ÷ ${kg(m)} = ${(thrust / m / G0).toFixed(2)} g` + (sim.dragAcc > 0.01 ? `<br>air drag slowing us: ${(sim.dragAcc / G0).toFixed(2)} g` : ''),
    'Same thrust, less mass (fuel burning off) = more acceleration.');
  h += eq("Newton's 3rd law", 'F₁₂ = −F₂₁',
    `exhaust: ${num(st.thrust / ve)} kg/s at v_exh = I<sub>sp</sub>g₀ = ${spd(ve)}`,
    'Gas shoved backward pushes the rocket forward with an equal force.');
  h += eq('Momentum', 'p = m v', `p = ${sci(m * el.v, 'kg·m/s')} (relative to ${nm(b)})`);
  h += eq('Rocket equation', 'Δv = I<sub>sp</sub> g₀ ln(M<sub>i</sub>/M<sub>f</sub>)',
    `whole rocket: ${spd(sim.dvBudget())}, left now: ${spd(sim.dvRemaining())}`,
    'Applied stage by stage. Dropping empty tanks is why staging wins.');
  h += eq('Gravity, from every body at once', 'F = G M m / r²',
    pulls.slice(0, 3).map((p) => `${p[0]}: ${sci(p[1], 'N')}`).join('<br>'),
    `"Sphere of influence" (r_SOI = a(m/M)<sup>2/5</sup>): inside ${dist(b.soi === Infinity ? 0 : b.soi)} of ${b.name}, ${b.name} rules the orbit.`);
  h += eq('Energy', 'E<sub>k</sub> = ½ m v²,  E<sub>p</sub> = −G M m / r',
    `E<sub>k</sub> = ${sci(Ek, 'J')}, E<sub>p</sub> = ${sci(Ep, 'J')}<br>E = ${sci(Ek + Ep, 'J')} ${Ek + Ep < 0 ? `(trapped by ${b.name})` : `(escaping ${b.name})`}<br>escape speed here √(2GM/r) = ${spd(Math.sqrt((2 * b.GM) / el.r))}`,
    `Kinetic energy ≈ ${num(Ek / HIROSHIMA_J, 2)} Hiroshimas`);
  h += eq('Angular momentum', 'L = r × p', `L = ${sci(m * Math.abs(el.h), 'kg·m²/s')}`,
    sim.burning ? 'Engine on: thrust changes L.' : `Coasting: ${b.name}'s gravity pulls straight inward (no torque), so L stays constant.`);
  if (M || sim.cfg.target > 0) {
    const tg = M ? M.target : sim.cfg.target, pl = P.missionPlan(tg, BODIES[EARTH].R + sim.cfg.parkAlt);
    const ctr = tg === MOON ? 'Earth' : 'Sun';
    h += eq(`Hohmann transfer to ${BODIES[tg].name}`, `T = π √(a³ / GM<sub>${ctr}</sub>),  a = (r₁ + r₂)/2`,
      `trip ${dur(pl.T)}<br>departure ${spd(pl.dep)}${pl.vInfDep ? ` (leaves Earth at v∞ = ${spd(pl.vInfDep)})` : ''}<br>arrives at v∞ = ${spd(pl.vInfArr)}, round orbit needs ${spd(pl.capCirc)}`,
      'Half an ellipse that touches both orbits: the cheapest path. Speed from E<sub>k</sub> + E<sub>p</sub> staying constant.');
  }
  $('eqs').innerHTML = h;

  // in-flight controls
  if (!scrubbing) { tl.max = Math.max(0, sim.snaps.length - 1); tl.value = Math.max(0, sim.snapIndex()); }
  tl.disabled = rwBtn.disabled = sim.snaps.length < 2;
  const inOrbit = sim.phase === 'orbit';
  $('hohBtn').disabled = !inOrbit;
  if (inOrbit && el.e < 0.05) {
    const r2 = b.R + PARTS.hoh[hohKey].km * 1000, hm = P.hohmann(b.GM, el.r, r2);
    $('hohInfo').innerHTML = `Around ${b.name}: needs <b>${spd(Math.abs(hm.dv1) + Math.abs(hm.dv2))}</b>, takes <b>${dur(hm.tTransfer)}</b>. You have <b>${spd(sim.dvRemaining())}</b>.`;
  } else $('hohInfo').textContent = 'Available when in a roughly circular orbit.';
  const manualOk = ['orbit', 'free'].includes(sim.phase) && sim.hasFuel();
  $('proBtn').disabled = $('retroBtn').disabled = !manualOk;
  $('launchBtn').textContent = sim.phase === 'prelaunch' ? 'Launch' : 'Relaunch';

  if (sim.events.length !== lastLogLen) {
    lastLogLen = sim.events.length;
    $('log').innerHTML = sim.events.map((e) => `<li class="${e.kind}"><span>${dateStr(e.t)}</span> ${esc(e.msg)}</li>`).join('');
  }
}

// ---------- main loop ----------
let last = performance.now(), lastUI = 0;
function frame(now) {
  const real = Math.max(1e-3, Math.min(0.1, (now - last) / 1000));
  last = now;
  let done = 0;
  const flying = sim.phase !== 'prelaunch';
  if (rewinding && sim.snaps.length) {
    rewindAcc += real;
    while (rewindAcc >= 1 / 12) { rewindAcc -= 1 / 12; sim.restoreSnapshot(Math.max(0, sim.snapIndex() - 1)); lastLogLen = -1; }
  }
  const frozen = rewinding || scrubbing;
  // save a moment to rewind to: every half second of playback, and whenever the phase changes
  if (flying && !frozen && !paused && sim.snapCursor < 0 && !halted() &&
      (!sim.snaps.length || sinceSnap >= 0.5 || sim.phase !== lastSnapPhase)) {
    sim.saveSnapshot(); sinceSnap = 0; lastSnapPhase = sim.phase;
  }
  sinceSnap += real;
  if (autoOn) autoW = sim.autoWarp();                    // steady speed, no ramping
  if (!frozen && (!paused || skipping) && sim.phase !== 'prelaunch' && !halted()) {
    let left = skipping ? 1e12 : real * (autoOn ? autoW : WARPS[wi]);
    const ev0 = sim.events.length, ph0 = sim.phase, sg0 = sim.autoSeg(), t0 = performance.now();
    outer: while (left > 1e-9 && performance.now() - t0 < 20) {
      for (let k = 0; k < 40; k++) {
        const d = sim.step(left);
        left -= d; done += d;
        if (left <= 1e-9 || halted()) break outer;
        if (skipping && (sim.events.length !== ev0 || sim.phase !== ph0)) { skipping = false; updateWarpUI(); break outer; }
        if (autoOn && (sim.phase !== ph0 || sim.autoSeg() !== sg0)) break outer;   // new stretch: pick its speed next frame
      }
    }
  } else if (skipping) { skipping = false; updateWarpUI(); }
  effWarp = effWarp * 0.9 + (done / real) * 0.1;
  updateRoute();
  draw();
  if (now - lastUI > 150) { updatePanels(); lastUI = now; }
  requestAnimationFrame(frame);
}
updateWarpUI();
updateVerdict();
updatePanels();
requestAnimationFrame(frame);
