// ============================================================
//  physics.js : physics engine for the Rocket Simulator (AST120)
//
//  Equations from the board, and where they are used:
//    F = ma, p = mv          -> every time step: a = (sum of forces) / m
//    F12 = -F21              -> thrust = (mass flow) x (exhaust speed)
//    dv = Isp g0 ln(Mi/Mf)   -> fuel use, delta-v budget, burn lengths
//    F = -G M m / r^2        -> gravity from the Sun, all 8 planets and the Moon
//    Ep = -GMm/r, Ek = mv^2/2 -> orbit energy, escape, capture
//    L = r x p               -> orbit shape (angular momentum)
//    Hohmann transfer        -> trips to the Moon and planets
//
//  Model: 2D, all orbits in one plane. The Sun, planets and Moon move on
//  circular Kepler orbits (positions match the real sky for the current
//  date). The rocket feels the gravity of ALL 10 bodies at once.
// ============================================================
(function (root) {
  'use strict';

  // ---------- constants ----------
  const G = 6.674e-11;                 // gravitational constant
  const G0 = 9.80665;                  // standard gravity (for Isp)
  const DAY = 86400;
  const YEAR = 365.25 * DAY;
  const TWO_PI = 2 * Math.PI;
  const D2R = Math.PI / 180;
  const J2000_MS = Date.UTC(2000, 0, 1, 12, 0, 0);   // time zero for the planet tables
  const ETA = 0.01;                    // time step = ETA x local orbital timescale
  const EARTH_SPIN = TWO_PI / 86164.0905;             // Earth turns once per sidereal day
  const CD = 0.4;                      // drag coefficient of the rocket body
  // Auto speed: real seconds each stretch of a mission should take (total stays under 2.5 minutes)
  const AUTO_ASCENT_S = 22, AUTO_LEAVE_S = 18, AUTO_CRUISE_S = 70, AUTO_ARRIVE_S = 12;
  const AUTO_LEAVE = 6 * 3600;          // "leaving Earth" lasts until 6 h after the departure burn
  const AUTO_ARRIVE = 12 * 3600;        // "arriving" starts 12 h before the closest approach
  let GEN = 0;
  const nextGen = () => ++GEN;          // id for "the planned route changed"

  // 0 = Sun, 1-8 = planets, 9 = Moon.  a = orbit radius, L0 = mean longitude at J2000 (deg)
  const BODIES = [
    { name: 'Sun',     GM: 1.32712440018e20, R: 6.957e8,   color: '#ffcf4a' },
    { name: 'Mercury', GM: 2.2032e13,   R: 2.4397e6, a: 5.7909e10,     L0: 252.2503, color: '#a9a39b', arrAlt: 200e3 },
    { name: 'Venus',   GM: 3.24859e14,  R: 6.0518e6, a: 1.08209e11,    L0: 181.9791, color: '#e7c27b', arrAlt: 300e3 },
    { name: 'Earth',   GM: 3.986004418e14, R: 6.371e6, a: 1.495978707e11, L0: 100.4645, color: '#3d8bff', arrAlt: 200e3 },
    { name: 'Mars',    GM: 4.282837e13, R: 3.3895e6, a: 2.27939e11,    L0: 355.4533, color: '#d8603a', arrAlt: 300e3 },
    { name: 'Jupiter', GM: 1.26686534e17, R: 6.9911e7, a: 7.78479e11,  L0: 34.3964,  color: '#d9a56c', arrAlt: 1e8 },
    { name: 'Saturn',  GM: 3.7931187e16, R: 5.8232e7, a: 1.432041e12,  L0: 49.9549,  color: '#e6d290', arrAlt: 1e8 },
    { name: 'Uranus',  GM: 5.793939e15, R: 2.5362e7, a: 2.867043e12,   L0: 313.2381, color: '#9bdbe1', arrAlt: 5e7 },
    { name: 'Neptune', GM: 6.836529e15, R: 2.4622e7, a: 4.514953e12,   L0: 304.8800, color: '#5276ea', arrAlt: 5e7 },
    { name: 'Moon',    GM: 4.9048695e12, R: 1.7374e6, a: 3.844e8,      L0: 218.3165, color: '#cfcfcf', arrAlt: 100e3 },
  ];
  const SUN = 0, EARTH = 3, MOON = 9, N = BODIES.length;
  const GM_SUN = BODIES[SUN].GM;
  const GM_EM = BODIES[EARTH].GM + BODIES[MOON].GM;
  const F_MOON = BODIES[MOON].GM / GM_EM, F_EARTH = 1 - F_MOON;

  BODIES.forEach((b, i) => {
    b.index = i;
    if (i === SUN) { b.soi = Infinity; b.n = 0; return; }
    b.L0r = b.L0 * D2R;
    if (i === MOON) {
      b.parent = EARTH;
      b.n = Math.sqrt(GM_EM / Math.pow(b.a, 3));
      b.soi = b.a * Math.pow(BODIES[MOON].GM / BODIES[EARTH].GM, 0.4);   // r_SOI = a (m/M)^(2/5)
    } else {
      b.parent = SUN;
      b.n = Math.sqrt(GM_SUN / Math.pow(b.a, 3));                         // Kepler: n^2 a^3 = GM
      b.soi = b.a * Math.pow((i === EARTH ? GM_EM : b.GM) / GM_SUN, 0.4);
    }
  });
  const SOI2 = BODIES.map((b) => b.soi * b.soi);

  // Air density of Earth's atmosphere (US Standard Atmosphere), altitude km -> kg/m^3
  const ATM = [[0, 1.225], [10, 0.4135], [20, 0.08891], [30, 0.01841], [40, 0.003996], [50, 0.001027],
    [60, 3.097e-4], [70, 8.283e-5], [80, 1.846e-5], [90, 3.416e-6], [100, 5.604e-7], [110, 9.708e-8],
    [120, 2.222e-8], [130, 8.152e-9], [140, 3.831e-9], [150, 2.076e-9], [200, 2.541e-10]];
  function airDensity(hm) {
    const h = hm / 1000;
    if (h < 0) return ATM[0][1];
    if (h >= 200) return 0;
    for (let i = 1; i < ATM.length; i++) {
      if (h < ATM[i][0]) {
        const [h0, r0] = ATM[i - 1], [h1, r1] = ATM[i];
        return r0 * Math.pow(r1 / r0, (h - h0) / (h1 - h0));
      }
    }
    return 0;
  }

  const nowJ2000 = () => (Date.now() - J2000_MS) / 1000;
  const dateOf = (t) => new Date(J2000_MS + t * 1000);
  const mod2pi = (a) => ((a % TWO_PI) + TWO_PI) % TWO_PI;

  // ---------- where every body is at time t (position, velocity, acceleration) ----------
  function makeBuf() {
    const f = () => new Float64Array(N);
    return { px: f(), py: f(), vx: f(), vy: f(), ax: f(), ay: f() };
  }
  function computeBodies(t, B) {
    for (let i = 1; i <= 8; i++) {
      const b = BODIES[i], th = b.L0r + b.n * t, c = Math.cos(th), s = Math.sin(th);
      B.px[i] = b.a * c; B.py[i] = b.a * s;
      B.vx[i] = -b.a * b.n * s; B.vy[i] = b.a * b.n * c;
      B.ax[i] = -b.n * b.n * B.px[i]; B.ay[i] = -b.n * b.n * B.py[i];
    }
    // slot 3 currently holds the Earth-Moon barycenter; split it into Earth + Moon
    const m = BODIES[MOON], ph = m.L0r + m.n * t, c = Math.cos(ph), s = Math.sin(ph), n2 = m.n * m.n;
    const Dx = m.a * c, Dy = m.a * s, Dvx = -m.a * m.n * s, Dvy = m.a * m.n * c;
    const bx = B.px[3], by = B.py[3], bvx = B.vx[3], bvy = B.vy[3], bax = B.ax[3], bay = B.ay[3];
    B.px[9] = bx + F_EARTH * Dx; B.py[9] = by + F_EARTH * Dy;
    B.vx[9] = bvx + F_EARTH * Dvx; B.vy[9] = bvy + F_EARTH * Dvy;
    B.ax[9] = bax - F_EARTH * n2 * Dx; B.ay[9] = bay - F_EARTH * n2 * Dy;
    B.px[3] = bx - F_MOON * Dx; B.py[3] = by - F_MOON * Dy;
    B.vx[3] = bvx - F_MOON * Dvx; B.vy[3] = bvy - F_MOON * Dvy;
    B.ax[3] = bax + F_MOON * n2 * Dx; B.ay[3] = bay + F_MOON * n2 * Dy;
    B.px[0] = B.py[0] = B.vx[0] = B.vy[0] = B.ax[0] = B.ay[0] = 0;
  }

  // Position of one body at time t (same math as computeBodies, for just one body)
  function bodyPos(i, t) {
    if (i === SUN) return [0, 0];
    if (i !== EARTH && i !== MOON) { const b = BODIES[i], th = b.L0r + b.n * t; return [b.a * Math.cos(th), b.a * Math.sin(th)]; }
    const E = BODIES[EARTH], th = E.L0r + E.n * t, bx = E.a * Math.cos(th), by = E.a * Math.sin(th);
    const m = BODIES[MOON], ph = m.L0r + m.n * t, Dx = m.a * Math.cos(ph), Dy = m.a * Math.sin(ph);
    return i === MOON ? [bx + F_EARTH * Dx, by + F_EARTH * Dy] : [bx - F_MOON * Dx, by - F_MOON * Dy];
  }

  // Which body's "sphere of influence" is the rocket in?
  function refOf(x, y, B) {
    let dx = x - B.px[MOON], dy = y - B.py[MOON];
    if (dx * dx + dy * dy < SOI2[MOON]) return MOON;
    for (let i = 1; i <= 8; i++) {
      dx = x - B.px[i]; dy = y - B.py[i];
      if (dx * dx + dy * dy < SOI2[i]) return i;
    }
    return SUN;
  }

  // Gravity: sum of  -GM r_hat / r^2  from all 10 bodies.
  // Measured relative to the nearby reference body so its own motion is handled exactly.
  const ga = [0, 0];
  function gravAccel(x, y, ref, B, out) {
    let ax = B.ax[ref], ay = B.ay[ref];
    const rx = B.px[ref], ry = B.py[ref];
    for (let i = 0; i < N; i++) {
      const GM = BODIES[i].GM;
      let dx = B.px[i] - x, dy = B.py[i] - y, r2 = dx * dx + dy * dy, k = GM / (r2 * Math.sqrt(r2));
      ax += k * dx; ay += k * dy;
      if (i !== ref) {
        dx = B.px[i] - rx; dy = B.py[i] - ry; r2 = dx * dx + dy * dy; k = GM / (r2 * Math.sqrt(r2));
        ax -= k * dx; ay -= k * dy;
      }
    }
    out[0] = ax; out[1] = ay;
  }

  // Shortest orbital timescale sqrt(r^3/GM) among all bodies (sets the step size)
  function tauMin(x, y, B) {
    let best = Infinity;
    for (let i = 0; i < N; i++) {
      const dx = x - B.px[i], dy = y - B.py[i], r2 = dx * dx + dy * dy;
      const v = (r2 * Math.sqrt(r2)) / BODIES[i].GM;
      if (v < best) best = v;
    }
    return Math.sqrt(best);
  }

  // ---------- orbit shape from position + velocity relative to a body ----------
  function elements(x, y, vx, vy, mu) {
    const r = Math.hypot(x, y), v2 = vx * vx + vy * vy, rv = x * vx + y * vy, h = x * vy - y * vx;
    const k = v2 - mu / r;
    const ex = (k * x - rv * vx) / mu, ey = (k * y - rv * vy) / mu, e = Math.hypot(ex, ey);
    const energy = v2 / 2 - mu / r;                  // specific energy = Ek/m + Ep/m
    const a = -mu / (2 * energy), p = (h * h) / mu;
    const rp = p / (1 + e), ra = e < 1 ? p / (1 - e) : Infinity;
    const omega = Math.atan2(ey, ex);
    let nu = 0;
    if (e > 1e-9) {
      nu = Math.acos(Math.max(-1, Math.min(1, (ex * x + ey * y) / (e * r))));
      if (rv < 0) nu = -nu;
    }
    let period = Infinity, tToApo = Infinity, tToPeri = Infinity;
    if (e < 1) {
      const n = Math.sqrt(mu / (a * a * a));
      period = TWO_PI / n;
      const E = 2 * Math.atan2(Math.sqrt(1 - e) * Math.sin(nu / 2), Math.sqrt(1 + e) * Math.cos(nu / 2));
      let M = E - e * Math.sin(E);
      if (M < 0) M += TWO_PI;
      tToApo = (M <= Math.PI ? Math.PI - M : 3 * Math.PI - M) / n;
      tToPeri = (TWO_PI - M) / n;
    } else if (e > 1) {
      const n = Math.sqrt(mu / Math.pow(-a, 3));
      let q = Math.sqrt((e - 1) / (e + 1)) * Math.tan(nu / 2);
      q = Math.max(-0.999999, Math.min(0.999999, q));
      const F = 2 * Math.atanh(q), M = e * Math.sinh(F) - F;
      tToPeri = M < 0 ? -M / n : Infinity;
    }
    return { r, v: Math.sqrt(v2), rv, h, e, ex, ey, energy, a, p, rp, ra, omega, nu, period, tToApo, tToPeri, mu };
  }

  // ---------- RK4 integrator ----------
  // deriv(t, x, y, vx, vy) -> [ax, ay]
  function rk4(t, s, dt, acc) {
    const { x, y, vx, vy } = s;
    const a1 = acc(t, x, y, vx, vy);
    const x2 = x + vx * dt / 2, y2 = y + vy * dt / 2, vx2 = vx + a1[0] * dt / 2, vy2 = vy + a1[1] * dt / 2;
    const a2 = acc(t + dt / 2, x2, y2, vx2, vy2);
    const x3 = x + vx2 * dt / 2, y3 = y + vy2 * dt / 2, vx3 = vx + a2[0] * dt / 2, vy3 = vy + a2[1] * dt / 2;
    const a3 = acc(t + dt / 2, x3, y3, vx3, vy3);
    const x4 = x + vx3 * dt, y4 = y + vy3 * dt, vx4 = vx + a3[0] * dt, vy4 = vy + a3[1] * dt;
    const a4 = acc(t + dt, x4, y4, vx4, vy4);
    s.x += (dt / 6) * (vx + 2 * vx2 + 2 * vx3 + vx4);
    s.y += (dt / 6) * (vy + 2 * vy2 + 2 * vy3 + vy4);
    s.vx += (dt / 6) * (a1[0] + 2 * a2[0] + 2 * a3[0] + a4[0]);
    s.vy += (dt / 6) * (a1[1] + 2 * a2[1] + 2 * a3[1] + a4[1]);
  }

  // ---------- transfer math (Hohmann / patched conics) ----------
  function hohmann(mu, r1, r2) {
    const dv1 = Math.sqrt(mu / r1) * (Math.sqrt((2 * r2) / (r1 + r2)) - 1);
    const dv2 = Math.sqrt(mu / r2) * (1 - Math.sqrt((2 * r1) / (r1 + r2)));
    const tTransfer = Math.PI * Math.sqrt(Math.pow((r1 + r2) / 2, 3) / mu);
    return { dv1, dv2, tTransfer };
  }

  // Rough delta-v plan for a trip from a circular parking orbit (radius r0) around Earth
  function missionPlan(target, r0) {
    const tb = BODIES[target], muE = BODIES[EARTH].GM;
    const rp = tb.R + tb.arrAlt;
    let dep, vInfDep = 0, vInfArr, T;
    if (target === MOON) {
      const d = tb.a;
      T = Math.PI * Math.sqrt(Math.pow((r0 + d) / 2, 3) / muE);
      dep = Math.sqrt(muE * (2 / r0 - 2 / (r0 + d))) - Math.sqrt(muE / r0);
      const vApo = Math.sqrt(muE * (2 / d - 2 / (r0 + d)));
      vInfArr = Math.abs(tb.n * d - vApo);
    } else {
      const aE = BODIES[EARTH].a, aP = tb.a;
      const h = hohmann(GM_SUN, aE, aP);
      T = h.tTransfer;
      vInfDep = Math.abs(h.dv1);
      vInfArr = Math.abs(h.dv2);
      dep = Math.sqrt(vInfDep * vInfDep + (2 * muE) / r0) - Math.sqrt(muE / r0);   // from Ek + Ep conservation
    }
    const vPeri = Math.sqrt(vInfArr * vInfArr + (2 * tb.GM) / rp);
    const capCirc = vPeri - Math.sqrt(tb.GM / rp);
    const capBound = vPeri - Math.sqrt((2 * tb.GM) / rp);          // just enough to stop escaping
    const tcm = target === MOON ? 40 : 80;
    return { dep, vInfDep, vInfArr, T, capCirc, capBound, tcm, rp };
  }

  // Next launch window for a planet (Hohmann phase angle)
  function nextWindow(target, tNow) {
    if (target === MOON || target < 1 || target === EARTH) return tNow;
    const E = BODIES[EARTH], P = BODIES[target];
    const T = hohmann(GM_SUN, E.a, P.a).tTransfer;
    const need = Math.PI - P.n * T;                              // planet must lead Earth by this angle
    const phiNow = (P.L0r + P.n * tNow) - (E.L0r + E.n * tNow);
    const rate = P.n - E.n;
    const syn = TWO_PI / Math.abs(rate);
    let dt = (mod2pi(need - phiNow)) / rate;
    dt = ((dt % syn) + syn) % syn;
    return tNow + dt;
  }

  // ---------- trajectory prediction (for course corrections) ----------
  const predBuf = makeBuf();
  function predictArrival(s0, t0, tEnd, target) {
    const B = predBuf, s = { x: s0.x, y: s0.y, vx: s0.vx, vy: s0.vy }, tb = BODIES[target];
    let t = t0, steps = 0, ref = SUN, minD = Infinity, minSign = 1, vAtMin = 0;
    const acc = (tt, x, y) => { computeBodies(tt, B); gravAccel(x, y, ref, B, ga); return [ga[0], ga[1]]; };
    while (t < tEnd && steps++ < 300000) {
      computeBodies(t, B);
      ref = refOf(s.x, s.y, B);
      const dx = s.x - B.px[target], dy = s.y - B.py[target], dvx = s.vx - B.vx[target], dvy = s.vy - B.vy[target];
      const d = Math.hypot(dx, dy);
      if (ref === target) {
        const rv = dx * dvx + dy * dvy;
        if (rv >= 0 || d < 0.5 * tb.R) {
          const el = elements(dx, dy, dvx, dvy, tb.GM);
          const vinf2 = 2 * el.energy;
          return { inSOI: true, rp: el.rp, sign: Math.sign(el.h) || 1, b: vinf2 > 0 ? Math.abs(el.h) / Math.sqrt(vinf2) : el.rp, vinf: vinf2 > 0 ? Math.sqrt(vinf2) : 0, t };
        }
      }
      if (d < minD) { minD = d; minSign = Math.sign(dx * dvy - dy * dvx) || 1; vAtMin = Math.hypot(dvx, dvy); }
      const dt = Math.min(ETA * tauMin(s.x, s.y, B), tEnd - t);
      rk4(t, s, dt, acc);
      t += dt;
    }
    return { inSOI: false, rp: minD, sign: minSign, b: minD, vinf: vAtMin, t };
  }

  // Newton's method: find the small push (dvx, dvy) that makes us pass the target at radius rpGoal
  function planCorrection(s0, t0, tEnd, target, rpGoal) {
    const mu = BODIES[target].GM;
    const bDes = (vinf) => (vinf > 0 ? rpGoal * Math.sqrt(1 + (2 * mu) / (rpGoal * vinf * vinf)) : rpGoal);
    const run = (ax, ay) => predictArrival({ x: s0.x, y: s0.y, vx: s0.vx + ax, vy: s0.vy + ay }, t0, tEnd, target);
    const r0 = run(0, 0);
    const side = r0.sign;
    const err = (r) => r.sign * r.b - side * bDes(r.vinf);
    let dv = [0, 0], e = err(r0), res = r0;
    const tol = Math.max(3e3, 0.01 * rpGoal);
    for (let it = 0; it < 14 && Math.abs(e) > tol; it++) {
      const h = 0.5;
      const ex = err(run(dv[0] + h, dv[1])), ey = err(run(dv[0], dv[1] + h));
      const gx = (ex - e) / h, gy = (ey - e) / h, g2 = gx * gx + gy * gy;
      if (!(g2 > 0)) break;
      const sx = (-e * gx) / g2, sy = (-e * gy) / g2;
      let lam = 1, ok = false;
      for (let k = 0; k < 8; k++) {
        const nd = [dv[0] + lam * sx, dv[1] + lam * sy], rr = run(nd[0], nd[1]), ne = err(rr);
        if (Math.abs(ne) < Math.abs(e)) { dv = nd; e = ne; res = rr; ok = true; break; }
        lam *= 0.5;
      }
      if (!ok) break;
    }
    return { dvx: dv[0], dvy: dv[1], dv: Math.hypot(dv[0], dv[1]), pred: res, err: e };
  }

  // ============================================================
  //  The simulation
  // ============================================================
  const PHASES = {
    prelaunch: 'On the pad', ascent: 'Launch', stuck: 'Stuck on the pad', trim: 'Rounding the orbit', parking: 'Parking orbit (waiting to depart)',
    depart: 'Departure burn', cruise: 'Cruising', tcm: 'Course correction burn', capture: 'Capture burn',
    orbit: 'In orbit', free: 'Coasting', hoh1: 'Hohmann burn 1', hohcoast: 'Hohmann transfer', hoh2: 'Hohmann burn 2',
    crashed: 'Crashed',
  };
  const BURN_PHASES = ['ascent', 'depart', 'tcm', 'capture', 'trim', 'hoh1', 'hoh2'];

  class Sim {
    constructor(cfg, t0) { this.B = makeBuf(); this.reset(cfg, t0); }

    reset(cfg, t0) {
      this.cfg = JSON.parse(JSON.stringify(cfg));
      this.stages = this.cfg.stages.filter((s) => s.fuel > 0 || s.dry > 0);
      if (!this.stages.length) this.stages = [{ dry: 1, fuel: 0, thrust: 0, isp: 300 }];
      this.fuelLeft = this.stages.map((s) => s.fuel);
      this.stage = 0;
      this.t = t0 !== undefined ? t0 : nowJ2000();
      this.tLaunch = null;
      this.phase = 'prelaunch';
      this.ref = EARTH;
      this.s = { x: 0, y: 0, vx: 0, vy: 0 };
      this.placeOnPad();
      this.m0 = this.mass();
      this.dvUsed = 0;
      this.manual = 0;
      this.burning = false; this.thrust = 0; this.dragAcc = 0;
      this.prevE = Infinity;
      this.mission = null; this.outcome = null; this.burn = null; this.hoh = null;
      this.events = []; this.trail = []; this.trailDropped = 0;
      this.snaps = []; this.snapCursor = -1;          // rewind: saved moments, and which one we rewound to
      this.planGen = nextGen();                       // changes whenever the future route changes
      this.maxAlt = 0;
      this.nextIn = Infinity;
      this.awSeg = null; this.awWarp = 1;
    }

    // ---------- mass + rocket equation ----------
    mass() {
      let m = this.cfg.payload;
      for (let j = this.stage; j < this.stages.length; j++) m += this.stages[j].dry + this.fuelLeft[j];
      return m;
    }
    stageInfo() { return this.stages[this.stage]; }
    hasFuel() { for (let j = this.stage; j < this.stages.length; j++) if (this.fuelLeft[j] > 1e-9) return true; return false; }
    // dv = Isp g0 ln(Mi/Mf), added up stage by stage
    dvRemaining() {
      let m = this.mass(), dv = 0;
      for (let j = this.stage; j < this.stages.length; j++) {
        const s = this.stages[j], f = this.fuelLeft[j];
        if (f > 0) dv += s.isp * G0 * Math.log(m / (m - f));
        m -= s.dry + f;
      }
      return dv;
    }
    dvBudget() { return stagedDv(this.cfg); }
    burnTimeFor(dv) {
      let m = this.mass(), t = 0, left = Math.abs(dv);
      for (let j = this.stage; j < this.stages.length && left > 0; j++) {
        const s = this.stages[j], f = this.fuelLeft[j];
        if (f > 0 && s.thrust > 0) {
          const ve = s.isp * G0, mdot = s.thrust / ve, avail = ve * Math.log(m / (m - f));
          if (left <= avail) { t += (m - m * Math.exp(-left / ve)) / mdot; left = 0; break; }
          t += f / mdot; left -= avail;
        }
        m -= s.dry + f;
      }
      return t;
    }
    burnTimeAll() { return this.burnTimeFor(this.dvRemaining()); }

    log(msg, kind) { this.events.push({ t: this.t, msg, kind: kind || 'info' }); }

    // ---------- positions ----------
    placeOnPad() {
      computeBodies(this.t, this.B);
      const E = BODIES[EARTH], ang = Math.PI / 2 + EARTH_SPIN * this.t;
      const ux = Math.cos(ang), uy = Math.sin(ang);
      this.s.x = this.B.px[EARTH] + E.R * ux; this.s.y = this.B.py[EARTH] + E.R * uy;
      this.s.vx = this.B.vx[EARTH] - EARTH_SPIN * E.R * uy;     // Earth's spin carries the pad east
      this.s.vy = this.B.vy[EARTH] + EARTH_SPIN * E.R * ux;
      this.thrustDir = { x: ux, y: uy };
    }
    rel(i) {
      const B = this.B, k = i === undefined ? this.ref : i;
      return { x: this.s.x - B.px[k], y: this.s.y - B.py[k], vx: this.s.vx - B.vx[k], vy: this.s.vy - B.vy[k] };
    }
    relElements(i) {
      const k = i === undefined ? this.ref : i, r = this.rel(k);
      return elements(r.x, r.y, r.vx, r.vy, BODIES[k].GM);
    }

    // ---------- mission control ----------
    launch() {
      if (this.phase !== 'prelaunch') return;
      if (!this.cfg.probe) { const est = estimateAscent(this.cfg); this.ascentTime = est.ok ? est.time : 600; }
      const target = this.cfg.target;
      if (target > 0 && target !== EARTH) {
        const plan = missionPlan(target, BODIES[EARTH].R + this.cfg.parkAlt);
        this.mission = { target, plan, tcmTimes: [], tcmIdx: 0, minDist: Infinity, entered: false, soiFix: false };
        if (target !== MOON) {
          const tw = nextWindow(target, this.t);
          const wait = tw - 2 * 3600 - this.t;
          if (wait > DAY) {
            this.log(`Waiting for the ${nm(BODIES[target])} launch window: skipping ahead ${Math.round(wait / DAY)} days`);
            this.t += wait;
            this.placeOnPad();
          }
        }
      }
      this.tLaunch = this.t;
      this.phase = 'ascent';
      this.log('Liftoff!');
    }

    startHohmann(targetAlt) {
      if (this.phase !== 'orbit') return 'Get into orbit first.';
      const el = this.relElements(), b = BODIES[this.ref];
      if (el.e > 0.05) return 'Your orbit needs to be roughly circular first.';
      const r1 = el.r, r2 = b.R + targetAlt;
      if (r2 <= b.R) return 'That altitude is underground!';
      if (r2 > 0.8 * b.soi) return `That is outside ${nm(b)}'s sphere of influence.`;
      if (Math.abs(r2 - r1) < 2e3) return 'You are already there.';
      const h = hohmann(b.GM, r1, r2), need = Math.abs(h.dv1) + Math.abs(h.dv2), have = this.dvRemaining();
      if (need * 1.02 > have) return `Not enough fuel: this transfer needs about ${fmtSpeed(need)} and you have ${fmtSpeed(have)}.`;   // 2% for finite burns
      this.hoh = Object.assign({ r1, r2, up: r2 > r1, body: this.ref, dvStart: this.dvUsed, t0: this.t }, h);
      this.planGen = nextGen();
      this.phase = 'hoh1';
      this.log(`Hohmann burn 1 (predicted ${fmtSpeed(Math.abs(h.dv1))})`);
      return null;
    }

    finishOutcome(text, good) {
      if (!this.outcome) { this.outcome = { text, good }; this.log(text, good ? 'good' : 'bad'); }
    }

    // Autopilot: decides engine on/off and pointing each step
    guide(rel, el) {
      const ref = this.ref, mu = BODIES[ref].GM, M = this.mission, B = this.B;
      const r = el.r, ux = rel.x / r, uy = rel.y / r, hx = -uy, hy = ux;   // up, and "east" (counterclockwise)
      const pro = el.v > 1e-6 ? { x: rel.vx / el.v, y: rel.vy / el.v } : { x: ux, y: uy };
      const retro = { x: -pro.x, y: -pro.y };
      const out = { engine: false, dir: this.thrustDir, dtCap: Infinity, dvLeft: Infinity, next: Infinity };

      switch (this.phase) {
        case 'ascent': {
          const park = this.cfg.parkAlt, h = r - BODIES[EARTH].R;
          const vr = rel.vx * ux + rel.vy * uy, vh = rel.vx * hx + rel.vy * hy;
          const st = this.stageInfo(), aT = Math.max(0.1, st.thrust / this.mass());
          // 1) pitch program (gravity turn) low down
          const gProg = h < 500 ? Math.PI / 2 : (Math.PI / 2) * (1 - Math.min(1, Math.sqrt((h - 500) / 70e3)));
          // 2) higher up: simple "powered explicit guidance". Pick a vertical thrust plan a_v(t) = A + B t
          //    so that when horizontal speed reaches orbital speed we are at the parking altitude with
          //    zero climb rate. Net downward pull is gravity minus "centrifugal": g_eff = GM/r^2 - vh^2/r.
          const sg = Math.max(-0.5, Math.min(0.95, this.ascentSteer(r, h, vr, vh, park, mu)));
          const w = Math.max(0, Math.min(1, (h - 25e3) / 20e3));
          const gam = (1 - w) * gProg + w * Math.asin(sg);
          out.dir = { x: hx * Math.cos(gam) + ux * Math.sin(gam), y: hy * Math.cos(gam) + uy * Math.sin(gam) };
          out.engine = true;
          out.dtCap = 0.2;
          if (h > park - 40e3 && el.rp - BODIES[EARTH].R >= park - 15e3) {
            out.engine = false;
            this.log(`Orbit reached! ${fmtKm(el.rp - BODIES[EARTH].R).replace(' km', '')} × ${fmtKm(el.ra - BODIES[EARTH].R)}, ${fmtSpeed(this.dvRemaining())} of Δv left`, 'good');
            if (M) { this.phase = 'parking'; }
            else { this.phase = 'orbit'; this.finishOutcome(`Made it to Earth orbit with ${fmtSpeed(this.dvRemaining())} to spare`, true); }
          }
          break;
        }
        case 'parking': {
          const tgt = M.target, nR = Math.abs(el.h) / (r * r);
          let alpha, dv;
          if (tgt === MOON) {
            const d = BODIES[MOON].a, T = Math.PI * Math.sqrt(Math.pow((r + d) / 2, 3) / mu);
            alpha = BODIES[MOON].L0r + BODIES[MOON].n * (this.t + T) - Math.PI;   // meet the Moon at the far end
            dv = Math.sqrt(mu * (2 / r - 2 / (r + d))) - el.v;
            M.T = T;
          } else {
            const aE = BODIES[EARTH].a, aP = BODIES[tgt].a, hm = hohmann(GM_SUN, aE, aP);
            const vInf = Math.abs(hm.dv1);
            const eh = 1 + (r * vInf * vInf) / mu, nuInf = Math.acos(-1 / eh);   // escape hyperbola
            const thV = Math.atan2(B.vy[EARTH], B.vx[EARTH]) + (aP < aE ? Math.PI : 0);
            alpha = thV - nuInf;
            dv = Math.sqrt(vInf * vInf + (2 * mu) / r) - el.v;
            M.T = hm.tTransfer;
          }
          const tTo = mod2pi(alpha - Math.atan2(rel.y, rel.x)) / nR;
          const tb = this.burnTimeFor(dv);
          if (tTo <= tb / 2) {
            // stop condition is physical, not "dv spent": reach the Moon's distance, or for planets
            // reach the escape energy Ek/m + Ep/m = v_inf^2 / 2 (gravity losses get made up automatically)
            this.burn = tgt === MOON ? { dv, done: 0, stopRa: BODIES[MOON].a } : { dv, done: 0, stopEnergy: 0.5 * Math.pow(Math.abs(hohmann(GM_SUN, BODIES[EARTH].a, BODIES[tgt].a).dv1), 2) };
            this.phase = 'depart';
            this.log(`Departure burn for ${nm(BODIES[tgt])}: ${fmtSpeed(dv)}`);
          } else { out.dtCap = Math.max(0.05, (tTo - tb / 2) * 0.5); out.next = tTo - tb / 2; }
          break;
        }
        case 'depart': {
          out.engine = true; out.dir = pro;
          const bn = this.burn;
          const done = bn.stopRa ? el.e < 1 && el.ra >= bn.stopRa : el.energy >= bn.stopEnergy;
          if (done) { out.engine = false; this.startCruise(); }
          break;
        }
        case 'cruise': {
          const tgt = M.target, tb = BODIES[tgt];
          const d = Math.hypot(this.s.x - B.px[tgt], this.s.y - B.py[tgt]);
          if (d < M.minDist) M.minDist = d;
          if (ref === tgt) {
            if (!M.entered) { M.entered = true; this.planGen = nextGen(); this.log(`Entered ${nm(tb)}'s sphere of influence`); }   // re-plan the approach
            if (!M.soiFix && this.hasFuel()) { M.soiFix = true; this.courseCorrection('Approach correction'); if (this.phase !== 'cruise') break; }
            if (el.rv < 0) {
              if (this.hasFuel() && el.rp > tb.R) {
                const vp = Math.sqrt(2 * (el.energy + mu / el.rp)), dvC = vp - Math.sqrt(mu / el.rp);
                const tbn = Math.min(this.burnTimeFor(dvC), this.burnTimeAll());
                if (el.tToPeri <= tbn / 2) {
                  this.phase = 'capture'; this.prevE = Infinity;
                  this.log(`Capture burn at ${nm(tb)} (up to ${fmtSpeed(dvC)})`);
                } else { out.dtCap = Math.max(0.05, (el.tToPeri - tbn / 2) * 0.5); out.next = el.tToPeri - tbn / 2; }
              } else out.next = el.tToPeri;
            } else {
              this.finishOutcome(`Flew past ${nm(tb)} at ${fmtKm(el.rp - tb.R)} altitude, but had no fuel left to stop`, false);
              this.phase = 'free';
            }
          } else {
            if (ref === SUN && !M.reachChecked) {
              // Out of Earth's pull: does our orbit around the Sun even reach the planet's orbit?
              M.reachChecked = true;
              const aP = tb.a, AU = 1.495978707e11;
              if (!this.hasFuel() && ((aP > BODIES[EARTH].a && el.ra < 0.97 * aP) || (aP < BODIES[EARTH].a && el.rp > 1.03 * aP))) {
                const reach = aP > BODIES[EARTH].a ? el.ra : el.rp;
                this.finishOutcome(`Not enough speed to reach ${nm(tb)}. Your orbit around the Sun only gets to ${(reach / AU).toFixed(2)} AU, ${nm(tb)} is at ${(aP / AU).toFixed(2)} AU`, false);
                this.phase = 'free';
                break;
              }
            }
            if (M.tcmIdx < M.tcmTimes.length) {
              const tn = M.tcmTimes[M.tcmIdx];
              if (this.t >= tn) { M.tcmIdx++; if (this.hasFuel()) this.courseCorrection(`Course correction ${M.tcmIdx}`); }
              else { out.dtCap = tn - this.t; out.next = tn - this.t; }
            }
            if (!M.entered) out.next = Math.min(out.next, Math.max(M.tArr - this.t, 0.03 * (M.tArr - M.tDep)));
            if (!M.entered && this.t > M.tArr + 0.25 * (M.tArr - M.tDep)) {
              this.finishOutcome(`Missed ${nm(tb)}. Closest approach was ${fmtKm(M.minDist)} away`, false);
              this.phase = 'free';
            }
          }
          break;
        }
        case 'tcm': {
          out.engine = true; out.dir = this.burn.dir;
          out.dvLeft = this.burn.dv - this.burn.done;
          if (out.dvLeft <= 0.01) { out.engine = false; this.phase = 'cruise'; }
          break;
        }
        case 'trim': {                                  // wait for the closest point, then burn backward until the orbit is round
          if (!M.trimBurning) {
            const tbn = this.burnTimeFor(Math.max(0, Math.sqrt(2 * (el.energy + mu / el.rp)) - Math.sqrt(mu / el.rp)));
            if (el.rv < 0 && el.tToPeri <= tbn / 2) { M.trimBurning = true; this.prevE = Infinity; }
            else { out.dtCap = Math.max(0.05, (el.tToPeri - tbn / 2) * 0.5); out.next = el.tToPeri - tbn / 2; break; }
          }
          out.engine = true; out.dir = retro;
          if (el.e < 0.002 || el.e > this.prevE) { out.engine = false; this.endCapture(el); }
          this.prevE = el.e;
          break;
        }
        case 'capture': {
          out.engine = true; out.dir = retro;
          if (el.e < 0.002 || el.e > this.prevE) { out.engine = false; this.endCapture(el); }
          this.prevE = el.e;
          break;
        }
        case 'hoh1': {
          const H = this.hoh;
          out.engine = true; out.dir = H.up ? pro : retro;
          if ((H.up && el.ra >= H.r2) || (!H.up && el.rp <= H.r2)) {
            out.engine = false;
            H.dv1Actual = this.dvUsed - H.dvStart; H.dvMid = this.dvUsed;
            this.phase = 'hohcoast';
            this.log(`Burn 1 done (${fmtSpeed(H.dv1Actual)}). Coasting on the transfer ellipse`);
          }
          break;
        }
        case 'hohcoast': {
          const H = this.hoh, tTo = H.up ? el.tToApo : el.tToPeri, rA = H.up ? el.ra : el.rp;
          const dv = Math.abs(Math.sqrt(mu / rA) - Math.abs(el.h) / rA), tb = this.burnTimeFor(dv);
          if (tTo <= tb / 2 || tTo > el.period - 2) { this.phase = 'hoh2'; this.prevE = Infinity; }
          else { out.dtCap = Math.max(0.05, (tTo - tb / 2) * 0.5); out.next = tTo - tb / 2; }
          break;
        }
        case 'hoh2': {
          const H = this.hoh;
          out.engine = true; out.dir = H.up ? pro : retro;
          if (el.e < 5e-4 || el.e > this.prevE) {
            out.engine = false;
            H.dv2Actual = this.dvUsed - H.dvMid;
            this.phase = 'orbit';
            this.log(`Hohmann complete: ${fmtKm(el.r - BODIES[ref].R)} orbit (burn 2 used ${fmtSpeed(H.dv2Actual)})`, 'good');
          }
          this.prevE = el.e;
          break;
        }
        default: {
          if (this.manual !== 0) { out.engine = true; out.dir = this.manual > 0 ? pro : retro; }
        }
      }
      return out;
    }

    // ---------- rewind: save and restore complete moments of the flight ----------
    snapshot() {
      const c = (o) => (o ? structuredClone(o) : o);
      return {
        t: this.t, s: { ...this.s }, phase: this.phase, ref: this.ref, stage: this.stage, fuelLeft: this.fuelLeft.slice(),
        dvUsed: this.dvUsed, thrustDir: { ...this.thrustDir }, dragAcc: this.dragAcc, maxAlt: this.maxAlt,
        nextIn: this.nextIn, prevE: this.prevE, awSeg: this.awSeg, awWarp: this.awWarp,
        mission: c(this.mission), outcome: c(this.outcome), burn: c(this.burn), hoh: c(this.hoh),
        nEvents: this.events.length, trailTotal: this.trail.length + this.trailDropped, planGen: this.planGen,
      };
    }
    saveSnapshot() {
      this.snaps.push(this.snapshot());
      if (this.snaps.length > 3000) this.snaps = this.snaps.filter((_, k) => k >= 1500 || k % 2 === 0);   // thin out old ones
    }
    restoreSnapshot(i) {
      const sn = this.snaps[i];
      if (!sn) return;
      this.applySnapshot(sn);
      this.events.length = Math.min(this.events.length, sn.nEvents);
      this.trail.length = Math.max(0, Math.min(this.trail.length, sn.trailTotal - this.trailDropped));
      this.snapCursor = i;
    }
    applySnapshot(sn) {
      const c = (o) => (o ? structuredClone(o) : o);
      Object.assign(this, {
        t: sn.t, s: { ...sn.s }, phase: sn.phase, ref: sn.ref, stage: sn.stage, fuelLeft: sn.fuelLeft.slice(),
        dvUsed: sn.dvUsed, thrustDir: { ...sn.thrustDir }, dragAcc: sn.dragAcc, maxAlt: sn.maxAlt,
        nextIn: sn.nextIn, prevE: sn.prevE, awSeg: sn.awSeg, awWarp: sn.awWarp,
        mission: c(sn.mission), outcome: c(sn.outcome), burn: c(sn.burn), hoh: c(sn.hoh),
        burning: false, thrust: 0, manual: 0, planGen: sn.planGen,
      });
      computeBodies(this.t, this.B);
    }
    // An identical copy of this flight, used to predict the route ahead
    ghost() {
      const g = new Sim(Object.assign({}, this.cfg, { probe: true }), this.t);
      g.applySnapshot(this.snapshot());
      g.tLaunch = this.tLaunch; g.ascentTime = this.ascentTime; g.m0 = this.m0;
      return g;
    }
    snapIndex() { return this.snapCursor >= 0 ? this.snapCursor : this.snaps.length - 1; }

    // Seconds of engine time left in the current burn (for automatic time warp)
    burnRemaining() {
      const H = this.hoh, bn = this.burn;
      switch (this.phase) {
        case 'depart': case 'tcm': return this.burnTimeFor(Math.max(0, bn.dv - bn.done));
        case 'capture': case 'trim': { const el = this.relElements(); return this.burnTimeFor(Math.abs(el.v - Math.sqrt(el.mu / el.r))); }
        case 'hoh1': return this.burnTimeFor(Math.max(0, Math.abs(H.dv1) - (this.dvUsed - H.dvStart)));
        case 'hoh2': return this.burnTimeFor(Math.max(0, Math.abs(H.dv2) - (this.dvUsed - H.dvMid)));
        default: return 30;
      }
    }
    // Automatic time warp: one steady speed per stretch of the flight (never eases or ramps).
    //   launch ~22 s | leaving Earth ~18 s | cruise ~70 s (the fast middle) | arriving ~12 s
    autoSeg() {
      const ph = this.phase, M = this.mission;
      if (ph === 'ascent') return 'ascent';
      if (this.manual) return 'manual';
      if (ph === 'hoh1' || ph === 'hohcoast' || ph === 'hoh2') return 'hoh';
      if (!M || this.outcome) return 'idle';
      if (ph === 'parking' || ph === 'depart' || (M.tDep && this.t < M.tDep + AUTO_LEAVE)) return 'leave';
      if (ph === 'capture' || ph === 'trim' || this.awSeg === 'arrive') return 'arrive';
      if (this.ref === M.target) {
        const el = this.relElements();
        if (el.rv < 0 && el.tToPeri <= AUTO_ARRIVE) return 'arrive';
      }
      return 'cruise';
    }
    autoWarp() {
      const ph = this.phase, M = this.mission;
      if (ph === 'prelaunch' || ph === 'crashed' || ph === 'stuck') return 1;
      const seg = this.autoSeg();
      if (seg !== this.awSeg) {                       // speed is chosen once, when the stretch begins
        this.awSeg = seg;
        let w;
        if (seg === 'ascent') w = (this.ascentTime || 600) / AUTO_ASCENT_S;
        else if (seg === 'manual') w = 10;
        else if (seg === 'hoh') w = this.hoh.tTransfer / 10;
        else if (seg === 'leave') {                   // parking orbit + departure burn + first 6 h climbing away
          const el = this.relElements(EARTH);
          w = ((el.e < 1 ? el.period : 5400) + this.burnTimeFor(M.plan.dep) + AUTO_LEAVE) / AUTO_LEAVE_S;
        } else if (seg === 'cruise') {               // the long middle of the trip: fast
          const tArr = M.tArr || this.t + M.plan.T;
          w = Math.max(DAY, tArr - this.t - AUTO_ARRIVE) / AUTO_CRUISE_S;
        } else if (seg === 'arrive') {               // approach + capture burn
          const el = this.relElements();
          w = Math.max(600, isFinite(el.tToPeri) && el.rv < 0 ? el.tToPeri : 600) / AUTO_ARRIVE_S;
        } else { const el = this.relElements(); w = el.e < 1 ? el.period / 12 : 1e5; }   // after the mission: one orbit every ~12 s
        this.awWarp = Math.max(5, Math.min(3e7, w));
      }
      return this.awWarp;
    }

    // Linear-sine steering: sin(pitch) = A + B t. Look ahead through the remaining stages
    // (thrust/mass from F = ma and the rocket equation), then pick A, B so the burn ends at the
    // parking altitude with zero climb rate when horizontal speed hits orbital speed.
    ascentSteer(r, h, vr, vh, park, mu) {
      const vT = Math.sqrt(mu / (BODIES[EARTH].R + park));
      const prof = [];                              // [dt, aT] chunks of the planned burn
      let m = this.mass(), v = vh, need = vT - vh;
      for (let j = this.stage; j < this.stages.length && need > 0; j++) {
        const s = this.stages[j], f = this.fuelLeft[j];
        if (f > 0 && s.thrust > 0) {
          const mdot = s.thrust / (s.isp * G0), nSub = 40, dt0 = f / mdot / nSub;
          for (let k = 0; k < nSub && need > 0; k++) {
            let dt = dt0;
            const a = s.thrust / (m - (mdot * dt) / 2);
            if (a * dt > need) dt = need / a;
            prof.push([dt, a]); need -= a * dt; m -= mdot * dt;
          }
        } else m -= f;
        if (need > 0) m -= s.dry;                   // stage empty: drop it
      }
      // integrals for: vr_f = vr + A*I1 + B*I2 - G1 = 0,  h_f = h + vr*T + A*J1 + B*J2 - G2 = park
      let t = 0, I1 = 0, I2 = 0, J1 = 0, J2 = 0, G1 = 0, G2 = 0;
      v = vh;
      for (const [dt, a] of prof) {
        const g = mu / (r * r) - (v * v) / r;
        J1 += I1 * dt + 0.5 * a * dt * dt;
        J2 += I2 * dt + 0.5 * a * t * dt * dt;
        G2 += G1 * dt + 0.5 * g * dt * dt;
        I1 += a * dt; I2 += a * t * dt; G1 += g * dt;
        v += a * dt; t += dt;
      }
      if (t < 2 || !prof.length) return vr < 0 ? 0.3 : 0;
      const c1 = G1 - vr, c2 = park - h - vr * t + G2;
      const det = I1 * J2 - I2 * J1;
      if (Math.abs(det) < 1e-9) return 0;
      return (c1 * J2 - I2 * c2) / det;          // A = sin(pitch) right now
    }

    startCruise() {
      const M = this.mission;
      M.tDep = this.t; M.tArr = this.t + M.T;
      M.tcmTimes = M.target === MOON ? [this.t + 8 * 3600, this.t + 0.7 * M.T]
        : [this.t + 5 * DAY, this.t + 0.5 * M.T, this.t + 0.9 * M.T];
      this.phase = 'cruise';
      const elE = this.relElements(EARTH);
      if (M.target !== MOON && elE.energy < 0) {
        this.finishOutcome("Couldn't escape Earth's gravity. Not enough Δv for the departure burn", false);
        this.phase = 'free';
      } else if (M.target === MOON && elE.ra < 0.8 * BODIES[MOON].a) {
        this.finishOutcome(`Fell short of the Moon. Highest point only ${fmtKm(elE.ra - BODIES[EARTH].R)}`, false);
        this.phase = 'free';
      } else {
        this.log(`On the way to ${nm(BODIES[M.target])}! Arrival in about ${(M.T / DAY).toFixed(M.T < 20 * DAY ? 1 : 0)} days`);
      }
    }

    courseCorrection(label) {
      const M = this.mission, tgt = M.target, tb = BODIES[tgt];
      const span = Math.max(M.tArr - M.tDep, DAY);
      const tEnd = Math.max(M.tArr + 0.6 * span, this.t + 0.3 * span);
      const res = planCorrection(this.s, this.t, tEnd, tgt, tb.R + tb.arrAlt);
      const p = res.pred, predAlt = p.inSOI ? p.rp - tb.R : p.rp;
      if (res.dv < 0.3) { this.log(`${label}: on course (predicted pass ${fmtKm(predAlt)} ${p.inSOI ? 'above' : 'from'} ${nm(tb)})`); return; }
      let dv = res.dv;
      const have = this.dvRemaining();
      if (dv > have) { dv = have; this.log('Not enough fuel for the full correction!', 'bad'); }
      this.burn = { dv, done: 0, dir: { x: res.dvx / res.dv, y: res.dvy / res.dv } };
      this.phase = 'tcm';
      this.log(`${label}: ${res.dv.toFixed(1)} m/s burn (aiming for ${fmtKm(tb.arrAlt)} above ${nm(tb)})`);
    }

    endCapture(el) {
      const tb = BODIES[this.ref], M = this.mission;
      if (el.e < 1 && el.e > 0.01 && this.hasFuel() && M && !M.trimmed) {
        M.trimmed = true; M.trimBurning = false; this.phase = 'trim';
        this.log(`Orbit came out a bit oval (${fmtKm(el.rp - tb.R)} × ${fmtKm(el.ra - tb.R)}): rounding it at the next closest point`);
        return;
      }
      if (el.e < 1) {
        this.phase = 'orbit';
        const circ = el.e < 0.02;
        this.finishOutcome(circ
          ? `Made it! In orbit around ${nm(tb)} at ${fmtKm(el.rp - tb.R)} altitude`
          : `Made it! Captured into a ${fmtKm(el.rp - tb.R)} × ${fmtKm(el.ra - tb.R)} orbit around ${nm(tb)}`, true);
      } else {
        this.phase = 'free';
        this.finishOutcome(`Flew past ${nm(tb)} at ${fmtKm(el.rp - tb.R)}. Ran out of fuel before it could slow down enough to stay`, false);
      }
    }

    // Called when the autopilot wants thrust but every tank is empty
    onNoFuel(el) {
      const ph = this.phase;
      if (ph === 'ascent') {
        this.log('Out of fuel before reaching orbit!', 'bad');
        this.phase = 'free';
        this.ascentFailed = true;
      } else if (ph === 'depart') {
        this.log('Out of fuel during the departure burn!', 'bad');
        this.startCruise();
      } else if (ph === 'tcm') {
        this.phase = 'cruise';
      } else if (ph === 'capture' || ph === 'trim') {
        if (ph === 'capture') this.log('Out of fuel during the capture burn!', 'bad');
        if (this.mission) this.mission.trimmed = true;
        this.endCapture(el);
      } else if (ph === 'hoh1' || ph === 'hoh2') {
        this.log('Out of fuel during the Hohmann transfer!', 'bad');
        this.phase = 'free';
      }
      this.manual = 0;
    }

    // Advance the simulation by at most dtMax seconds. Returns the time actually stepped.
    step(dtMax) {
      if (this.phase === 'prelaunch' || this.phase === 'crashed' || this.phase === 'stuck') return dtMax;
      if (this.snapCursor >= 0) { this.snaps.length = this.snapCursor + 1; this.snapCursor = -1; }   // playing on from a rewind: drop the old future
      const phase0 = this.phase;
      const B = this.B, s = this.s;
      computeBodies(this.t, B);
      this.ref = refOf(s.x, s.y, B);
      const ref = this.ref, rel = this.rel(), el = elements(rel.x, rel.y, rel.vx, rel.vy, BODIES[ref].GM);

      let cmd = this.guide(rel, el);
      if (cmd.engine && !this.hasFuel()) { this.onNoFuel(el); cmd = { engine: false, dir: this.thrustDir, dtCap: Infinity, dvLeft: Infinity }; }
      // stage separation
      while (cmd.engine && this.fuelLeft[this.stage] <= 1e-9 && this.stage < this.stages.length - 1) {
        this.stage++;
        this.log(`Stage ${this.stage} separation, stage ${this.stage + 1} ignition`);
      }
      this.thrustDir = cmd.dir;
      this.nextIn = cmd.next === undefined ? Infinity : cmd.next;

      // ---- choose the time step ----
      let dt = ETA * tauMin(s.x, s.y, B);
      const st = this.stageInfo(), m0 = this.mass();
      const firing = cmd.engine && st.thrust > 0 && this.fuelLeft[this.stage] > 0;
      let F = 0, mdot = 0, ve = 1;
      if (firing) {
        F = st.thrust; ve = st.isp * G0; mdot = F / ve;
        const a = F / m0;
        dt = Math.min(dt, 0.5, Math.max(0.01, 1 / a));                 // at most ~1 m/s per step
        dt = Math.min(dt, this.fuelLeft[this.stage] / mdot);           // don't burn more fuel than we have
        if (isFinite(cmd.dvLeft)) {                                     // stop exactly on the planned delta-v
          const tNeed = (m0 - m0 * Math.exp(-cmd.dvLeft / ve)) / mdot;
          dt = Math.min(dt, Math.max(tNeed, 1e-4));
        }
      }
      const relE = ref === EARTH ? rel : this.rel(EARTH);
      const altE = Math.hypot(relE.x, relE.y) - BODIES[EARTH].R;
      const inAir = altE < 200e3 && (ref === EARTH || ref === MOON);
      if (inAir) dt = Math.min(dt, 0.5);
      dt = Math.max(1e-4, Math.min(dt, dtMax, cmd.dtCap));

      // ---- forces: gravity + thrust + air drag ----
      const t0 = this.t, d = cmd.dir, area = Math.PI * Math.pow(this.cfg.diameter / 2, 2);
      let dragMax = 0;
      const acc = (tt, x, y, vx, vy) => {
        computeBodies(tt, B);
        gravAccel(x, y, ref, B, ga);
        let ax = ga[0], ay = ga[1];
        const m = m0 - mdot * (tt - t0);
        if (F) { ax += (F / m) * d.x; ay += (F / m) * d.y; }            // a = F/m
        if (inAir) {
          const rx = x - B.px[EARTH], ry = y - B.py[EARTH], rr = Math.hypot(rx, ry);
          const rho = airDensity(rr - BODIES[EARTH].R);
          if (rho > 0) {
            const wx = vx - (B.vx[EARTH] - EARTH_SPIN * ry), wy = vy - (B.vy[EARTH] + EARTH_SPIN * rx); // air moves with Earth
            const w = Math.hypot(wx, wy), k = (0.5 * rho * w * CD * area) / m;
            ax -= k * wx; ay -= k * wy;
            if (k * w > dragMax) dragMax = k * w;
          }
        }
        return [ax, ay];
      };
      rk4(t0, s, dt, acc);
      this.t += dt;
      this.dragAcc = dragMax;

      // ---- rocket equation for this step ----
      if (firing) {
        const dm = Math.min(mdot * dt, this.fuelLeft[this.stage]);
        const m1 = m0 - dm;
        const dvStep = ve * Math.log(m0 / m1);                          // dv = Isp g0 ln(Mi/Mf)
        this.fuelLeft[this.stage] -= dm;
        if (this.fuelLeft[this.stage] < 1e-6) this.fuelLeft[this.stage] = 0;
        this.dvUsed += dvStep;
        if (this.burn) this.burn.done += dvStep;
        this.thrust = F; this.burning = true;
      } else { this.thrust = 0; this.burning = false; }

      this.afterStep();
      // a burn just finished: re-plan the route from where we actually are
      if (BURN_PHASES.includes(phase0) && !BURN_PHASES.includes(this.phase)) this.planGen = nextGen();
      return dt;
    }

    afterStep() {
      const B = this.B, s = this.s;
      computeBodies(this.t, B);
      for (let i = 0; i < N; i++) {
        const dx = s.x - B.px[i], dy = s.y - B.py[i], r = Math.hypot(dx, dy), b = BODIES[i];
        if (r < b.R) {
          if (i === EARTH && (this.phase === 'ascent' || this.phase === 'stuck')) {
            // still sitting on the pad (not enough thrust yet): ride along with the spinning Earth
            if (this.phase === 'ascent' && (!this.hasFuel() || this.stageInfo().thrust <= 0)) {
              this.phase = 'stuck'; this.burning = false;
              this.finishOutcome(this.hasFuel() ? "Never left the pad: the first stage has no thrust" : "Never left the pad: it burned all its fuel without ever getting light enough to lift off", false);
            }
            const ux = dx / r, uy = dy / r;
            s.x = B.px[i] + b.R * ux; s.y = B.py[i] + b.R * uy;
            s.vx = B.vx[i] - EARTH_SPIN * b.R * uy; s.vy = B.vy[i] + EARTH_SPIN * b.R * ux;
            continue;
          }
          const vrel = Math.hypot(s.vx - B.vx[i], s.vy - B.vy[i]);
          this.phase = 'crashed'; this.burning = false;
          this.outcome = null;                               // a crash replaces any earlier result
          const M = this.mission;
          const what = i === SUN ? 'Fell into the Sun' : i >= 5 && i <= 8 ? `Plunged into ${nm(b)}'s atmosphere` : `Crashed into ${nm(b)}`;
          this.finishOutcome(`${what} at ${fmtSpeed(vrel)}${M && M.target === i ? ' (it got there, but too fast to stop!)' : ''}`, false);
          return;
        }
      }
      this.ref = refOf(s.x, s.y, B);
      const rel = this.rel(), rr = Math.hypot(rel.x, rel.y);
      if (this.ref === EARTH) this.maxAlt = Math.max(this.maxAlt, rr - BODIES[EARTH].R);
      // trail, stored relative to the nearby body so orbits draw cleanly
      const last = this.trail[this.trail.length - 1];
      if (!last || last.ref !== this.ref || Math.hypot(rel.x - last.x, rel.y - last.y) > 0.012 * rr) {
        const tg = this.mission ? this.mission.target : -1;     // same fields as route points, so both draw alike
        this.trail.push({ t: this.t, ref: this.ref, x: rel.x, y: rel.y, X: s.x, Y: s.y, tx: tg >= 0 ? B.px[tg] : 0, ty: tg >= 0 ? B.py[tg] : 0, ex: B.px[EARTH], ey: B.py[EARTH] });
        if (this.trail.length > 8000) { this.trail.shift(); this.trailDropped++; }
      }
    }
  }

  function stagedDv(cfg) {
    let m = cfg.payload; const st = cfg.stages.filter((s) => s.fuel > 0 || s.dry > 0);
    st.forEach((s) => (m += s.dry + s.fuel));
    let dv = 0;
    st.forEach((s) => { if (s.fuel > 0) dv += s.isp * G0 * Math.log(m / (m - s.fuel)); m -= s.dry + s.fuel; });
    return dv;
  }

  // Quick test flight to orbit (used for the pre-launch prediction)
  function estimateAscent(cfg) {
    const sim = new Sim(Object.assign({}, cfg, { target: -1, probe: true }));
    sim.launch();
    let n = 0;
    while (sim.phase === 'ascent' && n++ < 200000) sim.step(1);
    return { ok: sim.phase === 'orbit', dvLeft: sim.dvRemaining(), dvUsed: sim.dvUsed, time: sim.t - sim.tLaunch, sim };
  }

  function fmtKm(m) {
    const km = m / 1000;
    if (Math.abs(km) >= 1e6) return (km / 1e6).toFixed(2) + ' million km';
    return Math.round(km).toLocaleString('en-US') + ' km';
  }
  function fmtSpeed(v) { return Math.round(v).toLocaleString('en-US') + ' m/s'; }
  function nm(b) { return b.name === 'Moon' ? 'the Moon' : b.name; }   // "around the Moon", "around Mars"

  // ============================================================
  //  Route prediction: fly an identical copy of the rocket ahead in time (the physics is
  //  deterministic) and record its path. Work is done in small chunks so the page stays smooth.
  // ============================================================
  class RoutePredictor {
    constructor(sim) {
      this.gen = sim.planGen;
      this.g = sim.ghost();
      if (this.g.phase === 'prelaunch') this.g.launch();
      this.target = this.g.mission ? this.g.mission.target : -1;
      this.pts = [];                                  // {t, ref, x, y (relative to ref), X, Y (absolute), tx, ty (target), ex, ey (Earth)}
      this.segs = [];                                 // runs of points near the same body: {ref, i0, i1, ta (closest approach time)}
      this.done = false; this.tStop = Infinity; this.steps = 0;
      this.record(true);
    }
    record(force) {
      const g = this.g, B = g.B, ref = g.ref;
      const x = g.s.x - B.px[ref], y = g.s.y - B.py[ref], r = Math.hypot(x, y);
      const last = this.pts[this.pts.length - 1];
      if (!force && last && last.ref === ref && Math.hypot(x - last.x, y - last.y) < 0.01 * r) return;
      if (this.pts.length >= 12000) return;
      const tg = this.target;
      this.pts.push({ t: g.t, ref, x, y, X: g.s.x, Y: g.s.y, tx: tg >= 0 ? B.px[tg] : 0, ty: tg >= 0 ? B.py[tg] : 0, ex: B.px[EARTH], ey: B.py[EARTH] });
      let sg = this.segs[this.segs.length - 1];
      if (!sg || sg.ref !== ref) { sg = { ref, i0: this.pts.length - 1, i1: this.pts.length - 1, ta: g.t, rmin: r }; this.segs.push(sg); }
      sg.i1 = this.pts.length - 1;
      if (r < sg.rmin) { sg.rmin = r; sg.ta = g.t; }
    }
    // when has the ghost reached a natural place to stop drawing?
    checkStop() {
      const g = this.g;
      if (g.phase === 'crashed') { this.record(true); this.done = true; return; }
      const settled = (!g.mission || g.outcome) && (g.phase === 'orbit' || g.phase === 'free');
      if (settled && this.tStop === Infinity) {
        const el = g.relElements();
        const trip = g.mission && g.mission.T ? g.mission.T : 30 * DAY;
        this.tStop = g.t + (el.e < 1 ? Math.min(1.05 * el.period, Math.max(0.5 * trip, 2 * el.period)) : Math.max(0.5 * trip, 30 * DAY));
      }
      if (g.t >= this.tStop || g.t - (g.tLaunch || g.t) > 80 * YEAR || this.steps > 3e6) { this.record(true); this.done = true; }
    }
    work(ms) {
      const t0 = performance.now(), g = this.g;
      while (!this.done && performance.now() - t0 < ms) {
        for (let k = 0; k < 60 && !this.done; k++) {
          const ph = g.phase;
          g.step(Math.min(1e9, this.tStop - g.t));
          this.steps++;
          this.record(g.phase !== ph);
          this.checkStop();
        }
      }
      return this.done;
    }
  }

  const api = {
    G, G0, DAY, YEAR, BODIES, SUN, EARTH, MOON, N, GM_SUN, EARTH_SPIN, PHASES, BURN_PHASES, CD,
    nowJ2000, dateOf, makeBuf, computeBodies, bodyPos, refOf, elements, hohmann, missionPlan, nextWindow,
    stagedDv, estimateAscent, airDensity, Sim, RoutePredictor, nextGen, fmtKm, fmtSpeed,
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.Phys = api;
})(this);
