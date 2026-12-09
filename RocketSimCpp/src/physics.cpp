// ============================================================
//  physics.cpp : the physics engine (see physics.h for the big picture)
// ============================================================
#include "physics.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace phys {

namespace {
constexpr double D2R = PI / 180.0;
constexpr double ETA = 0.01;              // time step = ETA x local orbital timescale
constexpr double CD = 0.4;                // drag coefficient of the rocket body
// Auto speed: real seconds each stretch of a mission should take (total stays under 2.5 minutes)
constexpr double AUTO_ASCENT_S = 22, AUTO_LEAVE_S = 18, AUTO_CRUISE_S = 70, AUTO_ARRIVE_S = 12;
constexpr double AUTO_LEAVE = 6 * 3600;    // "leaving Earth" lasts until 6 h after the departure burn
constexpr double AUTO_ARRIVE = 12 * 3600;  // "arriving" starts 12 h before the closest approach
long GEN = 0;
bool isBurn(Phase p) { return p == Phase::Ascent || p == Phase::Depart || p == Phase::Tcm || p == Phase::Capture || p == Phase::Trim || p == Phase::Hoh1 || p == Phase::Hoh2; }
constexpr double J2000_UNIX = 946728000.0;  // 2000-01-01 12:00:00 UTC

double GM_SUN, GM_EM, F_MOON, F_EARTH;
double SOI2[NB];

inline double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }
inline double mod2pi(double a) { a = std::fmod(a, TWO_PI); return a < 0 ? a + TWO_PI : a; }
inline double sgn(double v) { return v > 0 ? 1.0 : v < 0 ? -1.0 : 0.0; }
}  // namespace

long nextGen() { return ++GEN; }

const double EARTH_SPIN = TWO_PI / 86164.0905;

// name, GM, R, orbit radius a, mean longitude at J2000 (deg), color, arrival altitude
std::array<Body, NB> BODIES = {{
    {"Sun", 1.32712440018e20, 6.957e8, 0, 0, 0xffcf4a, 0},
    {"Mercury", 2.2032e13, 2.4397e6, 5.7909e10, 252.2503, 0xa9a39b, 200e3},
    {"Venus", 3.24859e14, 6.0518e6, 1.08209e11, 181.9791, 0xe7c27b, 300e3},
    {"Earth", 3.986004418e14, 6.371e6, 1.495978707e11, 100.4645, 0x3d8bff, 200e3},
    {"Mars", 4.282837e13, 3.3895e6, 2.27939e11, 355.4533, 0xd8603a, 300e3},
    {"Jupiter", 1.26686534e17, 6.9911e7, 7.78479e11, 34.3964, 0xd9a56c, 1e8},
    {"Saturn", 3.7931187e16, 5.8232e7, 1.432041e12, 49.9549, 0xe6d290, 1e8},
    {"Uranus", 5.793939e15, 2.5362e7, 2.867043e12, 313.2381, 0x9bdbe1, 5e7},
    {"Neptune", 6.836529e15, 2.4622e7, 4.514953e12, 304.8800, 0x5276ea, 5e7},
    {"Moon", 4.9048695e12, 1.7374e6, 3.844e8, 218.3165, 0xcfcfcf, 100e3},
}};

// Derived values: mean motion n (Kepler: n^2 a^3 = GM), sphere of influence r_SOI = a (m/M)^(2/5)
static bool initBodies() {
  GM_SUN = BODIES[SUN].GM;
  GM_EM = BODIES[EARTH].GM + BODIES[MOON].GM;
  F_MOON = BODIES[MOON].GM / GM_EM;
  F_EARTH = 1 - F_MOON;
  for (int i = 0; i < NB; i++) {
    Body& b = BODIES[i];
    if (i == SUN) { b.soi = INF; b.n = 0; SOI2[i] = INF; continue; }
    b.L0r = b.L0deg * D2R;
    if (i == MOON) {
      b.n = std::sqrt(GM_EM / std::pow(b.a, 3));
      b.soi = b.a * std::pow(BODIES[MOON].GM / BODIES[EARTH].GM, 0.4);
    } else {
      b.n = std::sqrt(GM_SUN / std::pow(b.a, 3));
      b.soi = b.a * std::pow((i == EARTH ? GM_EM : b.GM) / GM_SUN, 0.4);
    }
    SOI2[i] = b.soi * b.soi;
  }
  return true;
}
static const bool bodiesReady = initBodies();

// Air density of Earth's atmosphere (US Standard Atmosphere), altitude -> kg/m^3
double airDensity(double hm) {
  static const double ATM[][2] = {{0, 1.225}, {10, 0.4135}, {20, 0.08891}, {30, 0.01841}, {40, 0.003996},
      {50, 0.001027}, {60, 3.097e-4}, {70, 8.283e-5}, {80, 1.846e-5}, {90, 3.416e-6}, {100, 5.604e-7},
      {110, 9.708e-8}, {120, 2.222e-8}, {130, 8.152e-9}, {140, 3.831e-9}, {150, 2.076e-9}, {200, 2.541e-10}};
  const int n = sizeof(ATM) / sizeof(ATM[0]);
  double h = hm / 1000;
  if (h < 0) return ATM[0][1];
  if (h >= 200) return 0;
  for (int i = 1; i < n; i++) {
    if (h < ATM[i][0]) {
      double h0 = ATM[i - 1][0], r0 = ATM[i - 1][1], h1 = ATM[i][0], r1 = ATM[i][1];
      return r0 * std::pow(r1 / r0, (h - h0) / (h1 - h0));
    }
  }
  return 0;
}

// ---------- where every body is at time t ----------
void computeBodies(double t, Bodies& B) {
  for (int i = 1; i <= 8; i++) {
    const Body& b = BODIES[i];
    double th = b.L0r + b.n * t, c = std::cos(th), s = std::sin(th);
    B.px[i] = b.a * c; B.py[i] = b.a * s;
    B.vx[i] = -b.a * b.n * s; B.vy[i] = b.a * b.n * c;
    B.ax[i] = -b.n * b.n * B.px[i]; B.ay[i] = -b.n * b.n * B.py[i];
  }
  // slot 3 currently holds the Earth-Moon barycenter: split it into Earth + Moon
  const Body& m = BODIES[MOON];
  double ph = m.L0r + m.n * t, c = std::cos(ph), s = std::sin(ph), n2 = m.n * m.n;
  double Dx = m.a * c, Dy = m.a * s, Dvx = -m.a * m.n * s, Dvy = m.a * m.n * c;
  double bx = B.px[3], by = B.py[3], bvx = B.vx[3], bvy = B.vy[3], bax = B.ax[3], bay = B.ay[3];
  B.px[9] = bx + F_EARTH * Dx; B.py[9] = by + F_EARTH * Dy;
  B.vx[9] = bvx + F_EARTH * Dvx; B.vy[9] = bvy + F_EARTH * Dvy;
  B.ax[9] = bax - F_EARTH * n2 * Dx; B.ay[9] = bay - F_EARTH * n2 * Dy;
  B.px[3] = bx - F_MOON * Dx; B.py[3] = by - F_MOON * Dy;
  B.vx[3] = bvx - F_MOON * Dvx; B.vy[3] = bvy - F_MOON * Dvy;
  B.ax[3] = bax + F_MOON * n2 * Dx; B.ay[3] = bay + F_MOON * n2 * Dy;
  B.px[0] = B.py[0] = B.vx[0] = B.vy[0] = B.ax[0] = B.ay[0] = 0;
}

// Position of one body at time t (same math as computeBodies, for just one body)
void bodyPos(int i, double t, double& x, double& y) {
  if (i == SUN) { x = y = 0; return; }
  if (i != EARTH && i != MOON) { const Body& b = BODIES[i]; double th = b.L0r + b.n * t; x = b.a * std::cos(th); y = b.a * std::sin(th); return; }
  const Body &E = BODIES[EARTH], &m = BODIES[MOON];
  double th = E.L0r + E.n * t, bx = E.a * std::cos(th), by = E.a * std::sin(th);
  double ph = m.L0r + m.n * t, Dx = m.a * std::cos(ph), Dy = m.a * std::sin(ph);
  if (i == MOON) { x = bx + F_EARTH * Dx; y = by + F_EARTH * Dy; }
  else { x = bx - F_MOON * Dx; y = by - F_MOON * Dy; }
}

// Which body's sphere of influence is the rocket in?
int refOf(double x, double y, const Bodies& B) {
  double dx = x - B.px[MOON], dy = y - B.py[MOON];
  if (dx * dx + dy * dy < SOI2[MOON]) return MOON;
  for (int i = 1; i <= 8; i++) {
    dx = x - B.px[i]; dy = y - B.py[i];
    if (dx * dx + dy * dy < SOI2[i]) return i;
  }
  return SUN;
}

// Gravity: sum of -GM r_hat / r^2 from all 10 bodies, measured relative to the
// reference body so that body's own motion is handled exactly.
static void gravAccel(double x, double y, int ref, const Bodies& B, double& ax, double& ay) {
  ax = B.ax[ref]; ay = B.ay[ref];
  double rx = B.px[ref], ry = B.py[ref];
  for (int i = 0; i < NB; i++) {
    double GM = BODIES[i].GM;
    double dx = B.px[i] - x, dy = B.py[i] - y, r2 = dx * dx + dy * dy, k = GM / (r2 * std::sqrt(r2));
    ax += k * dx; ay += k * dy;
    if (i != ref) {
      dx = B.px[i] - rx; dy = B.py[i] - ry; r2 = dx * dx + dy * dy; k = GM / (r2 * std::sqrt(r2));
      ax -= k * dx; ay -= k * dy;
    }
  }
}

// Shortest orbital timescale sqrt(r^3/GM) among all bodies (sets the step size)
static double tauMin(double x, double y, const Bodies& B) {
  double best = INF;
  for (int i = 0; i < NB; i++) {
    double dx = x - B.px[i], dy = y - B.py[i], r2 = dx * dx + dy * dy;
    best = std::min(best, (r2 * std::sqrt(r2)) / BODIES[i].GM);
  }
  return std::sqrt(best);
}

// ---------- orbit shape from position + velocity relative to a body ----------
Elements elements(double x, double y, double vx, double vy, double mu) {
  Elements E{};
  double r = std::hypot(x, y), v2 = vx * vx + vy * vy, rv = x * vx + y * vy, h = x * vy - y * vx;
  double k = v2 - mu / r;
  double ex = (k * x - rv * vx) / mu, ey = (k * y - rv * vy) / mu, e = std::hypot(ex, ey);
  double energy = v2 / 2 - mu / r;                 // specific energy = Ek/m + Ep/m
  double a = -mu / (2 * energy), p = (h * h) / mu;
  E.r = r; E.v = std::sqrt(v2); E.rv = rv; E.h = h; E.e = e; E.ex = ex; E.ey = ey; E.energy = energy;
  E.a = a; E.p = p; E.rp = p / (1 + e); E.ra = e < 1 ? p / (1 - e) : INF; E.omega = std::atan2(ey, ex); E.mu = mu;
  double nu = 0;
  if (e > 1e-9) {
    nu = std::acos(clampd((ex * x + ey * y) / (e * r), -1, 1));
    if (rv < 0) nu = -nu;
  }
  E.nu = nu; E.period = INF; E.tToApo = INF; E.tToPeri = INF;
  if (e < 1) {
    double n = std::sqrt(mu / (a * a * a));
    E.period = TWO_PI / n;
    double Ea = 2 * std::atan2(std::sqrt(1 - e) * std::sin(nu / 2), std::sqrt(1 + e) * std::cos(nu / 2));
    double M = Ea - e * std::sin(Ea);
    if (M < 0) M += TWO_PI;
    E.tToApo = (M <= PI ? PI - M : 3 * PI - M) / n;
    E.tToPeri = (TWO_PI - M) / n;
  } else if (e > 1) {
    double n = std::sqrt(mu / std::pow(-a, 3));
    double q = clampd(std::sqrt((e - 1) / (e + 1)) * std::tan(nu / 2), -0.999999, 0.999999);
    double F = 2 * std::atanh(q), M = e * std::sinh(F) - F;
    E.tToPeri = M < 0 ? -M / n : INF;
  }
  return E;
}

// ---------- RK4 integrator ----------
template <class Acc>
static void rk4(double t, State& s, double dt, Acc acc) {
  double ax1, ay1, ax2, ay2, ax3, ay3, ax4, ay4;
  acc(t, s.x, s.y, s.vx, s.vy, ax1, ay1);
  double x2 = s.x + s.vx * dt / 2, y2 = s.y + s.vy * dt / 2, vx2 = s.vx + ax1 * dt / 2, vy2 = s.vy + ay1 * dt / 2;
  acc(t + dt / 2, x2, y2, vx2, vy2, ax2, ay2);
  double x3 = s.x + vx2 * dt / 2, y3 = s.y + vy2 * dt / 2, vx3 = s.vx + ax2 * dt / 2, vy3 = s.vy + ay2 * dt / 2;
  acc(t + dt / 2, x3, y3, vx3, vy3, ax3, ay3);
  double x4 = s.x + vx3 * dt, y4 = s.y + vy3 * dt, vx4 = s.vx + ax3 * dt, vy4 = s.vy + ay3 * dt;
  acc(t + dt, x4, y4, vx4, vy4, ax4, ay4);
  s.x += dt / 6 * (s.vx + 2 * vx2 + 2 * vx3 + vx4);
  s.y += dt / 6 * (s.vy + 2 * vy2 + 2 * vy3 + vy4);
  s.vx += dt / 6 * (ax1 + 2 * ax2 + 2 * ax3 + ax4);
  s.vy += dt / 6 * (ay1 + 2 * ay2 + 2 * ay3 + ay4);
}

// ---------- transfer math (Hohmann / patched conics) ----------
Hohmann hohmann(double mu, double r1, double r2) {
  Hohmann h;
  h.dv1 = std::sqrt(mu / r1) * (std::sqrt(2 * r2 / (r1 + r2)) - 1);
  h.dv2 = std::sqrt(mu / r2) * (1 - std::sqrt(2 * r1 / (r1 + r2)));
  h.tTransfer = PI * std::sqrt(std::pow((r1 + r2) / 2, 3) / mu);   // Kepler's 3rd law, half an orbit
  return h;
}

MissionPlan missionPlan(int target, double r0) {
  const Body& tb = BODIES[target];
  double muE = BODIES[EARTH].GM, rp = tb.R + tb.arrAlt;
  MissionPlan P{};
  if (target == MOON) {
    double d = tb.a;
    P.T = PI * std::sqrt(std::pow((r0 + d) / 2, 3) / muE);
    P.dep = std::sqrt(muE * (2 / r0 - 2 / (r0 + d))) - std::sqrt(muE / r0);
    double vApo = std::sqrt(muE * (2 / d - 2 / (r0 + d)));
    P.vInfArr = std::fabs(tb.n * d - vApo);
  } else {
    Hohmann h = hohmann(GM_SUN, BODIES[EARTH].a, tb.a);
    P.T = h.tTransfer;
    P.vInfDep = std::fabs(h.dv1);
    P.vInfArr = std::fabs(h.dv2);
    P.dep = std::sqrt(P.vInfDep * P.vInfDep + 2 * muE / r0) - std::sqrt(muE / r0);  // Ek + Ep conserved
  }
  double vPeri = std::sqrt(P.vInfArr * P.vInfArr + 2 * tb.GM / rp);
  P.capCirc = vPeri - std::sqrt(tb.GM / rp);
  P.capBound = vPeri - std::sqrt(2 * tb.GM / rp);
  P.tcm = target == MOON ? 40 : 80;
  P.rp = rp;
  return P;
}

// Next launch window for a planet (Hohmann phase angle)
double nextWindow(int target, double tNow) {
  if (target == MOON || target < 1 || target == EARTH) return tNow;
  const Body &E = BODIES[EARTH], &Pl = BODIES[target];
  double T = hohmann(GM_SUN, E.a, Pl.a).tTransfer;
  double need = PI - Pl.n * T;                     // planet must lead Earth by this angle
  double phiNow = (Pl.L0r + Pl.n * tNow) - (E.L0r + E.n * tNow);
  double rate = Pl.n - E.n, syn = TWO_PI / std::fabs(rate);
  double dt = mod2pi(need - phiNow) / rate;
  dt = std::fmod(std::fmod(dt, syn) + syn, syn);
  return tNow + dt;
}

// ---------- dates + formatting ----------
double nowJ2000() {
  using namespace std::chrono;
  double unixSecs = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count() / 1000.0;
  return unixSecs - J2000_UNIX;
}
std::string dateStr(double t) {
  long long secs = (long long)std::floor(t + J2000_UNIX);
  long long days = secs >= 0 ? secs / 86400 : (secs - 86399) / 86400;
  long long rem = secs - days * 86400;
  // civil-from-days (Howard Hinnant's algorithm)
  long long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
  long long doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  long long y = yoe + era * 400, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
  long long d = doy - (153 * mp + 2) / 5 + 1, mo = mp < 10 ? mp + 3 : mp - 9;
  if (mo <= 2) y++;
  char buf[96];
  std::snprintf(buf, sizeof buf, "%04lld-%02lld-%02lld %02lld:%02lld", y, mo, d, rem / 3600, (rem % 3600) / 60);
  return buf;
}
std::string fmtNum(double x, int decimals) {
  if (!std::isfinite(x)) return "inf";
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.*f", decimals, std::fabs(x));
  std::string s = buf, intPart = s.substr(0, s.find('.')), frac = s.find('.') == std::string::npos ? "" : s.substr(s.find('.'));
  std::string out;
  int cnt = 0;
  for (int i = (int)intPart.size() - 1; i >= 0; i--) {
    out.insert(out.begin(), intPart[i]);
    if (++cnt % 3 == 0 && i > 0) out.insert(out.begin(), ',');
  }
  bool neg = x < 0 && std::fabs(x) >= 0.5 * std::pow(10.0, -decimals);
  return (neg ? "-" : "") + out + frac;
}
std::string fmtKm(double m) {
  double km = m / 1000;
  if (std::fabs(km) >= 1e6) return fmtNum(km / 1e6, 2) + " million km";
  return fmtNum(km) + " km";
}
std::string fmtSpeed(double v) { return fmtNum(v) + " m/s"; }
static std::string nm(const Body& b) { return std::string(b.name) == "Moon" ? std::string("the Moon") : std::string(b.name); }   // "around the Moon", "around Mars"

const char* phaseName(Phase p) {
  switch (p) {
    case Phase::Prelaunch: return "On the pad";
    case Phase::Ascent: return "Launch";
    case Phase::Parking: return "Parking orbit (waiting to depart)";
    case Phase::Depart: return "Departure burn";
    case Phase::Cruise: return "Cruising";
    case Phase::Tcm: return "Course correction burn";
    case Phase::Capture: return "Capture burn";
    case Phase::Trim: return "Rounding the orbit";
    case Phase::Stuck: return "Stuck on the pad";
    case Phase::Orbit: return "In orbit";
    case Phase::Free: return "Coasting";
    case Phase::Hoh1: return "Hohmann burn 1";
    case Phase::HohCoast: return "Hohmann transfer";
    case Phase::Hoh2: return "Hohmann burn 2";
    case Phase::Crashed: return "Crashed";
  }
  return "";
}

double stagedDv(const Config& c) {
  double m = c.payload, dv = 0;
  for (auto& s : c.stages) m += s.dry + s.fuel;
  for (auto& s : c.stages) {
    if (s.fuel > 0) dv += s.isp * G0 * std::log(m / (m - s.fuel));
    m -= s.dry + s.fuel;
  }
  return dv;
}

// ---------- trajectory prediction (for course corrections) ----------
struct Prediction { bool inSOI; double rp, sign, b, vinf, t; };

static Prediction predictArrival(State s, double t0, double tEnd, int target) {
  static Bodies B;
  const Body& tb = BODIES[target];
  double t = t0, minD = INF, minSign = 1, vAtMin = 0;
  int steps = 0, ref = SUN;
  auto acc = [&](double tt, double x, double y, double, double, double& ax, double& ay) {
    computeBodies(tt, B);
    gravAccel(x, y, ref, B, ax, ay);
  };
  while (t < tEnd && steps++ < 300000) {
    computeBodies(t, B);
    ref = refOf(s.x, s.y, B);
    double dx = s.x - B.px[target], dy = s.y - B.py[target], dvx = s.vx - B.vx[target], dvy = s.vy - B.vy[target];
    double d = std::hypot(dx, dy);
    if (ref == target) {
      double rv = dx * dvx + dy * dvy;
      if (rv >= 0 || d < 0.5 * tb.R) {
        Elements el = elements(dx, dy, dvx, dvy, tb.GM);
        double vinf2 = 2 * el.energy, sg = sgn(el.h) == 0 ? 1 : sgn(el.h);
        return {true, el.rp, sg, vinf2 > 0 ? std::fabs(el.h) / std::sqrt(vinf2) : el.rp, vinf2 > 0 ? std::sqrt(vinf2) : 0, t};
      }
    }
    if (d < minD) { minD = d; minSign = sgn(dx * dvy - dy * dvx) == 0 ? 1 : sgn(dx * dvy - dy * dvx); vAtMin = std::hypot(dvx, dvy); }
    double dt = std::min(ETA * tauMin(s.x, s.y, B), tEnd - t);
    rk4(t, s, dt, acc);
    t += dt;
  }
  return {false, minD, minSign, minD, vAtMin, t};
}

struct Correction { double dvx, dvy, dv; Prediction pred; };

// Newton's method: find the small push (dvx, dvy) that makes us pass the target at radius rpGoal
static Correction planCorrection(const State& s0, double t0, double tEnd, int target, double rpGoal) {
  double mu = BODIES[target].GM;
  auto bDes = [&](double vinf) { return vinf > 0 ? rpGoal * std::sqrt(1 + 2 * mu / (rpGoal * vinf * vinf)) : rpGoal; };
  auto run = [&](double ax, double ay) { State s = s0; s.vx += ax; s.vy += ay; return predictArrival(s, t0, tEnd, target); };
  Prediction r0 = run(0, 0), res = r0;
  double side = r0.sign;
  auto err = [&](const Prediction& r) { return r.sign * r.b - side * bDes(r.vinf); };
  double dv[2] = {0, 0}, e = err(r0), tol = std::max(3e3, 0.01 * rpGoal);
  for (int it = 0; it < 14 && std::fabs(e) > tol; it++) {
    const double h = 0.5;
    double ex = err(run(dv[0] + h, dv[1])), ey = err(run(dv[0], dv[1] + h));
    double gx = (ex - e) / h, gy = (ey - e) / h, g2 = gx * gx + gy * gy;
    if (!(g2 > 0)) break;
    double sx = -e * gx / g2, sy = -e * gy / g2, lam = 1;
    bool ok = false;
    for (int k = 0; k < 8; k++) {
      double nd0 = dv[0] + lam * sx, nd1 = dv[1] + lam * sy;
      Prediction rr = run(nd0, nd1);
      double ne = err(rr);
      if (std::fabs(ne) < std::fabs(e)) { dv[0] = nd0; dv[1] = nd1; e = ne; res = rr; ok = true; break; }
      lam *= 0.5;
    }
    if (!ok) break;
  }
  return {dv[0], dv[1], std::hypot(dv[0], dv[1]), res};
}

// ============================================================
//  Sim
// ============================================================
Sim::Sim(const Config& c) { reset(c); }

void Sim::reset(const Config& c, double t0) {
  cfg = c;
  stages.clear();
  for (auto& s : c.stages) if (s.fuel > 0 || s.dry > 0) stages.push_back(s);
  if (stages.empty()) stages.push_back({1, 0, 0, 300});
  fuelLeft.clear();
  for (auto& s : stages) fuelLeft.push_back(s.fuel);
  stage = 0;
  t = std::isnan(t0) ? nowJ2000() : t0;
  tLaunch = 0;
  phase = Phase::Prelaunch;
  ref = EARTH;
  placeOnPad();
  m0 = mass();
  dvUsed = 0; manual = 0; burning = false; thrust = 0; dragAcc = 0; maxAlt = 0; nextIn = INF;
  prevE = INF; awSeg = -1; awWarp = 1;
  hasMission = false; mission = Mission(); outcome = Outcome(); burn = Burn(); hasHoh = false;
  events.clear(); trail.clear(); trailDropped = 0;
  snaps.clear(); snapCursor = -1;
  planGen = nextGen();
}

// ---------- rewind ----------
void Sim::saveSnapshot() {
  snaps.push_back({t, s, phase, ref, stage, fuelLeft, dvUsed, thrustDir, dragAcc, maxAlt, nextIn, prevE, awSeg, awWarp,
                   hasMission, mission, outcome, burn, hasHoh, hoh, events.size(), trail.size() + trailDropped, planGen});
  if (snaps.size() > 3000) {                    // thin out the oldest half
    std::vector<Snapshot> kept;
    for (size_t k = 0; k < snaps.size(); k++) if (k >= 1500 || k % 2 == 0) kept.push_back(std::move(snaps[k]));
    snaps.swap(kept);
  }
}
void Sim::restoreSnapshot(int i) {
  if (i < 0 || i >= (int)snaps.size()) return;
  const Snapshot& sn = snaps[i];
  applySnapshot(sn);
  if (events.size() > sn.nEvents) events.resize(sn.nEvents);
  long long keep = (long long)sn.trailTotal - (long long)trailDropped;
  trail.resize((size_t)std::max(0LL, std::min((long long)trail.size(), keep)));
  snapCursor = i;
}
void Sim::applySnapshot(const Snapshot& sn) {
  t = sn.t; s = sn.s; phase = sn.phase; ref = sn.ref; stage = sn.stage; fuelLeft = sn.fuelLeft;
  dvUsed = sn.dvUsed; thrustDir = sn.thrustDir; dragAcc = sn.dragAcc; maxAlt = sn.maxAlt; nextIn = sn.nextIn; prevE = sn.prevE;
  awSeg = sn.awSeg; awWarp = sn.awWarp; hasMission = sn.hasMission; mission = sn.mission; outcome = sn.outcome; burn = sn.burn;
  hasHoh = sn.hasHoh; hoh = sn.hoh;
  burning = false; thrust = 0; manual = 0; planGen = sn.planGen;
  computeBodies(t, B);
}
std::unique_ptr<Sim> Sim::ghost() const {
  Config c = cfg;
  c.probe = true;
  auto g = std::make_unique<Sim>(c);
  g->applySnapshot({t, s, phase, ref, stage, fuelLeft, dvUsed, thrustDir, dragAcc, maxAlt, nextIn, prevE, awSeg, awWarp,
                    hasMission, mission, outcome, burn, hasHoh, hoh, 0, 0, planGen});
  g->tLaunch = tLaunch; g->ascentTime = ascentTime; g->m0 = m0;
  return g;
}

double Sim::mass() const {
  double m = cfg.payload;
  for (size_t j = stage; j < stages.size(); j++) m += stages[j].dry + fuelLeft[j];
  return m;
}
bool Sim::hasFuel() const {
  for (size_t j = stage; j < stages.size(); j++) if (fuelLeft[j] > 1e-9) return true;
  return false;
}
// dv = Isp g0 ln(Mi/Mf), added up stage by stage
double Sim::dvRemaining() const {
  double m = mass(), dv = 0;
  for (size_t j = stage; j < stages.size(); j++) {
    double f = fuelLeft[j];
    if (f > 0) dv += stages[j].isp * G0 * std::log(m / (m - f));
    m -= stages[j].dry + f;
  }
  return dv;
}
double Sim::burnTimeFor(double dv) const {
  double m = mass(), tb = 0, left = std::fabs(dv);
  for (size_t j = stage; j < stages.size() && left > 0; j++) {
    const Stage& s = stages[j];
    double f = fuelLeft[j];
    if (f > 0 && s.thrust > 0) {
      double ve = s.isp * G0, mdot = s.thrust / ve, avail = ve * std::log(m / (m - f));
      if (left <= avail) { tb += (m - m * std::exp(-left / ve)) / mdot; left = 0; break; }
      tb += f / mdot; left -= avail;
    }
    m -= s.dry + f;
  }
  return tb;
}

void Sim::log(const std::string& msg, int kind) { events.push_back({t, msg, kind}); }
void Sim::finishOutcome(const std::string& text, bool good) {
  if (!outcome.has) { outcome = {true, text, good}; log(text, good ? 1 : 2); }
}

void Sim::placeOnPad() {
  computeBodies(t, B);
  const Body& E = BODIES[EARTH];
  double ang = PI / 2 + EARTH_SPIN * t, ux = std::cos(ang), uy = std::sin(ang);
  s.x = B.px[EARTH] + E.R * ux; s.y = B.py[EARTH] + E.R * uy;
  s.vx = B.vx[EARTH] - EARTH_SPIN * E.R * uy;      // Earth's spin carries the pad east
  s.vy = B.vy[EARTH] + EARTH_SPIN * E.R * ux;
  thrustDir = {ux, uy};
}

State Sim::rel(int body) const {
  int k = body < 0 ? ref : body;
  return {s.x - B.px[k], s.y - B.py[k], s.vx - B.vx[k], s.vy - B.vy[k]};
}
Elements Sim::relElements(int body) const {
  int k = body < 0 ? ref : body;
  State r = rel(k);
  return elements(r.x, r.y, r.vx, r.vy, BODIES[k].GM);
}

// ---------- mission control ----------
void Sim::launch() {
  if (phase != Phase::Prelaunch) return;
  if (!cfg.probe) { AscentEstimate est = estimateAscent(cfg); ascentTime = est.ok ? est.time : 600; }
  int target = cfg.target;
  if (target > 0 && target != EARTH) {
    hasMission = true;
    mission = Mission();
    mission.target = target;
    mission.plan = missionPlan(target, BODIES[EARTH].R + cfg.parkAlt);
    if (target != MOON) {
      double tw = nextWindow(target, t), wait = tw - 2 * 3600 - t;
      if (wait > DAY) {
        log(std::string("Waiting for the ") + nm(BODIES[target]) + " launch window: skipping ahead " + fmtNum(wait / DAY) + " days");
        t += wait;
        placeOnPad();
      }
    }
  }
  tLaunch = t;
  phase = Phase::Ascent;
  log("Liftoff!");
}

std::string Sim::startHohmann(double targetAlt) {
  if (phase != Phase::Orbit) return "Get into orbit first.";
  Elements el = relElements();
  const Body& b = BODIES[ref];
  if (el.e > 0.05) return "Your orbit needs to be roughly circular first.";
  double r1 = el.r, r2 = b.R + targetAlt;
  if (r2 > 0.8 * b.soi) return std::string("That is outside ") + nm(b) + "'s sphere of influence.";
  if (std::fabs(r2 - r1) < 2e3) return "You are already there.";
  Hohmann h = hohmann(b.GM, r1, r2);
  double need = std::fabs(h.dv1) + std::fabs(h.dv2), have = dvRemaining();
  if (need * 1.02 > have) return "Not enough fuel: this transfer needs about " + fmtSpeed(need) + " and you have " + fmtSpeed(have) + ".";   // 2% for finite burns
  hoh = {r1, r2, h.dv1, h.dv2, h.tTransfer, dvUsed, 0, 0, 0, r2 > r1, ref};
  hasHoh = true;
  planGen = nextGen();
  phase = Phase::Hoh1;
  log("Hohmann burn 1 (predicted " + fmtSpeed(std::fabs(h.dv1)) + ")");
  return "";
}

// Linear-sine steering for launch: sin(pitch) = A + B t. Look ahead through the remaining stages,
// then pick A, B so the burn ends at the parking altitude with zero climb rate when horizontal
// speed reaches orbital speed. Net downward pull is gravity minus "centrifugal": GM/r^2 - vh^2/r.
double Sim::ascentSteer(double r, double h, double vr, double vh, double park, double mu) const {
  double vT = std::sqrt(mu / (BODIES[EARTH].R + park));
  std::vector<std::pair<double, double>> prof;    // [dt, thrust acceleration]
  double m = mass(), need = vT - vh;
  for (size_t j = stage; j < stages.size() && need > 0; j++) {
    const Stage& st = stages[j];
    double f = fuelLeft[j];
    if (f > 0 && st.thrust > 0) {
      double mdot = st.thrust / (st.isp * G0), dt0 = f / mdot / 40;
      for (int k = 0; k < 40 && need > 0; k++) {
        double dt = dt0, a = st.thrust / (m - mdot * dt / 2);
        if (a * dt > need) dt = need / a;
        prof.push_back({dt, a}); need -= a * dt; m -= mdot * dt;
      }
    } else m -= f;
    if (need > 0) m -= st.dry;
  }
  double tt = 0, I1 = 0, I2 = 0, J1 = 0, J2 = 0, G1 = 0, G2 = 0, v = vh;
  for (auto& [dt, a] : prof) {
    double g = mu / (r * r) - v * v / r;
    J1 += I1 * dt + 0.5 * a * dt * dt;
    J2 += I2 * dt + 0.5 * a * tt * dt * dt;
    G2 += G1 * dt + 0.5 * g * dt * dt;
    I1 += a * dt; I2 += a * tt * dt; G1 += g * dt;
    v += a * dt; tt += dt;
  }
  if (tt < 2 || prof.empty()) return vr < 0 ? 0.3 : 0;
  double c1 = G1 - vr, c2 = park - h - vr * tt + G2, det = I1 * J2 - I2 * J1;
  if (std::fabs(det) < 1e-9) return 0;
  return (c1 * J2 - I2 * c2) / det;
}

// Autopilot: decides engine on/off and pointing each step
Sim::Cmd Sim::guide(const State& rl, const Elements& el) {
  double mu = BODIES[ref].GM;
  double r = el.r, ux = rl.x / r, uy = rl.y / r, hx = -uy, hy = ux;   // up, and "east" (counterclockwise)
  Vec2 pro = el.v > 1e-6 ? Vec2{rl.vx / el.v, rl.vy / el.v} : Vec2{ux, uy};
  Vec2 retro{-pro.x, -pro.y};
  Cmd out;
  out.dir = thrustDir;
  Mission& M = mission;

  switch (phase) {
    case Phase::Ascent: {
      double park = cfg.parkAlt, h = r - BODIES[EARTH].R;
      double vr = rl.vx * ux + rl.vy * uy, vh = rl.vx * hx + rl.vy * hy;
      double gProg = h < 500 ? PI / 2 : PI / 2 * (1 - std::min(1.0, std::sqrt((h - 500) / 70e3)));   // gravity turn
      double sg = clampd(ascentSteer(r, h, vr, vh, park, mu), -0.5, 0.95);
      double w = clampd((h - 25e3) / 20e3, 0, 1);
      double gam = (1 - w) * gProg + w * std::asin(sg);
      out.dir = {hx * std::cos(gam) + ux * std::sin(gam), hy * std::cos(gam) + uy * std::sin(gam)};
      out.engine = true;
      out.dtCap = 0.2;
      if (h > park - 40e3 && el.rp - BODIES[EARTH].R >= park - 15e3) {
        out.engine = false;
        log("Orbit reached! " + fmtNum((el.rp - BODIES[EARTH].R) / 1e3) + " x " + fmtNum((el.ra - BODIES[EARTH].R) / 1e3) +
            " km, " + fmtNum(dvRemaining()) + " m/s of delta-v left", 1);
        if (hasMission) phase = Phase::Parking;
        else { phase = Phase::Orbit; finishOutcome("Made it to Earth orbit with " + fmtNum(dvRemaining()) + " m/s to spare", true); }
      }
      break;
    }
    case Phase::Parking: {
      int tgt = M.target;
      double nR = std::fabs(el.h) / (r * r), alpha, dv;
      if (tgt == MOON) {
        double d = BODIES[MOON].a, T = PI * std::sqrt(std::pow((r + d) / 2, 3) / mu);
        alpha = BODIES[MOON].L0r + BODIES[MOON].n * (t + T) - PI;          // meet the Moon at the far end
        dv = std::sqrt(mu * (2 / r - 2 / (r + d))) - el.v;
        M.T = T;
      } else {
        Hohmann hm = hohmann(GM_SUN, BODIES[EARTH].a, BODIES[tgt].a);
        double vInf = std::fabs(hm.dv1), eh = 1 + r * vInf * vInf / mu, nuInf = std::acos(-1 / eh);   // escape hyperbola
        double thV = std::atan2(B.vy[EARTH], B.vx[EARTH]) + (BODIES[tgt].a < BODIES[EARTH].a ? PI : 0);
        alpha = thV - nuInf;
        dv = std::sqrt(vInf * vInf + 2 * mu / r) - el.v;
        M.T = hm.tTransfer;
      }
      double tTo = mod2pi(alpha - std::atan2(rl.y, rl.x)) / nR, tb = burnTimeFor(dv);
      if (tTo <= tb / 2) {
        // stop on a physical condition, not "dv spent": reach the Moon's distance, or for planets the
        // escape energy Ek/m + Ep/m = v_inf^2/2 (gravity losses during the burn get made up automatically)
        burn = Burn();
        burn.dv = dv;
        if (tgt == MOON) { burn.byRa = true; burn.stopRa = BODIES[MOON].a; }
        else { burn.byEnergy = true; double vi = std::fabs(hohmann(GM_SUN, BODIES[EARTH].a, BODIES[tgt].a).dv1); burn.stopEnergy = 0.5 * vi * vi; }
        phase = Phase::Depart;
        log(std::string("Departure burn for ") + nm(BODIES[tgt]) + ": " + fmtNum(dv) + " m/s");
      } else { out.dtCap = std::max(0.05, (tTo - tb / 2) * 0.5); out.next = tTo - tb / 2; }
      break;
    }
    case Phase::Depart: {
      out.engine = true; out.dir = pro;
      bool done = burn.byRa ? (el.e < 1 && el.ra >= burn.stopRa) : (el.energy >= burn.stopEnergy);
      if (done) { out.engine = false; startCruise(); }
      break;
    }
    case Phase::Cruise: {
      int tgt = M.target;
      const Body& tb = BODIES[tgt];
      double d = std::hypot(s.x - B.px[tgt], s.y - B.py[tgt]);
      M.minDist = std::min(M.minDist, d);
      if (ref == tgt) {
        if (!M.entered) { M.entered = true; planGen = nextGen(); log(std::string("Entered ") + nm(tb) + "'s sphere of influence"); }   // re-plan the approach
        if (!M.soiFix && hasFuel()) { M.soiFix = true; courseCorrection("Approach correction"); if (phase != Phase::Cruise) break; }
        if (el.rv < 0) {
          if (hasFuel() && el.rp > tb.R) {
            double vp = std::sqrt(2 * (el.energy + mu / el.rp)), dvC = vp - std::sqrt(mu / el.rp);
            double tbn = std::min(burnTimeFor(dvC), burnTimeAll());
            if (el.tToPeri <= tbn / 2) {
              phase = Phase::Capture; prevE = INF;
              log(std::string("Capture burn at ") + nm(tb) + " (up to " + fmtNum(dvC) + " m/s)");
            } else { out.dtCap = std::max(0.05, (el.tToPeri - tbn / 2) * 0.5); out.next = el.tToPeri - tbn / 2; }
          } else out.next = el.tToPeri;
        } else {
          finishOutcome(std::string("Flew past ") + nm(tb) + " at " + fmtKm(el.rp - tb.R) + " altitude, but had no fuel left to stop", false);
          phase = Phase::Free;
        }
      } else {
        if (ref == SUN && !M.reachChecked) {
          // out of Earth's pull: does our orbit around the Sun even reach the planet's orbit?
          M.reachChecked = true;
          double aP = tb.a;
          bool outer = aP > BODIES[EARTH].a;
          if (!hasFuel() && ((outer && el.ra < 0.97 * aP) || (!outer && el.rp > 1.03 * aP))) {
            double reach = outer ? el.ra : el.rp;
            finishOutcome(std::string("Not enough speed to reach ") + nm(tb) + ". Your orbit around the Sun only gets to " +
                          fmtNum(reach / AU, 2) + " AU, " + tb.name + " is at " + fmtNum(aP / AU, 2) + " AU", false);
            phase = Phase::Free;
            break;
          }
        }
        if (M.tcmIdx < M.tcmTimes.size()) {
          double tn = M.tcmTimes[M.tcmIdx];
          if (t >= tn) { M.tcmIdx++; if (hasFuel()) courseCorrection("Course correction " + std::to_string(M.tcmIdx)); }
          else { out.dtCap = tn - t; out.next = tn - t; }
        }
        if (!M.entered) out.next = std::min(out.next, std::max(M.tArr - t, 0.03 * (M.tArr - M.tDep)));
        if (!M.entered && t > M.tArr + 0.25 * (M.tArr - M.tDep)) {
          finishOutcome(std::string("Missed ") + nm(tb) + ". Closest approach was " + fmtKm(M.minDist) + " away", false);
          phase = Phase::Free;
        }
      }
      break;
    }
    case Phase::Tcm: {
      out.engine = true; out.dir = burn.dir;
      out.dvLeft = burn.dv - burn.done;
      if (out.dvLeft <= 0.01) { out.engine = false; phase = Phase::Cruise; }
      break;
    }
    case Phase::Trim: {                                // wait for the closest point, then burn backward until the orbit is round
      if (!mission.trimBurning) {
        double tbn = burnTimeFor(std::max(0.0, std::sqrt(2 * (el.energy + mu / el.rp)) - std::sqrt(mu / el.rp)));
        if (el.rv < 0 && el.tToPeri <= tbn / 2) { mission.trimBurning = true; prevE = INF; }
        else { out.dtCap = std::max(0.05, (el.tToPeri - tbn / 2) * 0.5); out.next = el.tToPeri - tbn / 2; break; }
      }
      out.engine = true; out.dir = retro;
      if (el.e < 0.002 || el.e > prevE) { out.engine = false; endCapture(el); }
      prevE = el.e;
      break;
    }
    case Phase::Capture: {
      out.engine = true; out.dir = retro;
      if (el.e < 0.002 || el.e > prevE) { out.engine = false; endCapture(el); }
      prevE = el.e;
      break;
    }
    case Phase::Hoh1: {
      out.engine = true; out.dir = hoh.up ? pro : retro;
      if ((hoh.up && el.ra >= hoh.r2) || (!hoh.up && el.rp <= hoh.r2)) {
        out.engine = false;
        hoh.dv1Actual = dvUsed - hoh.dvStart; hoh.dvMid = dvUsed;
        phase = Phase::HohCoast;
        log("Burn 1 done (" + fmtNum(hoh.dv1Actual) + " m/s). Coasting on the transfer ellipse");
      }
      break;
    }
    case Phase::HohCoast: {
      double tTo = hoh.up ? el.tToApo : el.tToPeri, rA = hoh.up ? el.ra : el.rp;
      double dv = std::fabs(std::sqrt(mu / rA) - std::fabs(el.h) / rA), tb = burnTimeFor(dv);
      if (tTo <= tb / 2 || tTo > el.period - 2) { phase = Phase::Hoh2; prevE = INF; }
      else { out.dtCap = std::max(0.05, (tTo - tb / 2) * 0.5); out.next = tTo - tb / 2; }
      break;
    }
    case Phase::Hoh2: {
      out.engine = true; out.dir = hoh.up ? pro : retro;
      if (el.e < 5e-4 || el.e > prevE) {
        out.engine = false;
        hoh.dv2Actual = dvUsed - hoh.dvMid;
        phase = Phase::Orbit;
        log("Hohmann complete: " + fmtKm(el.r - BODIES[ref].R) + " orbit (burn 2 used " + fmtNum(hoh.dv2Actual) + " m/s)", 1);
      }
      prevE = el.e;
      break;
    }
    default:
      if (manual != 0) { out.engine = true; out.dir = manual > 0 ? pro : retro; }
  }
  return out;
}

void Sim::startCruise() {
  Mission& M = mission;
  M.tDep = t; M.tArr = t + M.T;
  M.tcmTimes = M.target == MOON ? std::vector<double>{t + 8 * 3600, t + 0.7 * M.T}
                                : std::vector<double>{t + 5 * DAY, t + 0.5 * M.T, t + 0.9 * M.T};
  phase = Phase::Cruise;
  Elements elE = relElements(EARTH);
  if (M.target != MOON && elE.energy < 0) {
    finishOutcome("Couldn't escape Earth's gravity. Not enough delta-v for the departure burn", false);
    phase = Phase::Free;
  } else if (M.target == MOON && elE.ra < 0.8 * BODIES[MOON].a) {
    finishOutcome("Fell short of the Moon. Highest point only " + fmtKm(elE.ra - BODIES[EARTH].R), false);
    phase = Phase::Free;
  } else {
    log(std::string("On the way to ") + nm(BODIES[M.target]) + "! Arrival in about " + fmtNum(M.T / DAY, M.T < 20 * DAY ? 1 : 0) + " days");
  }
}

void Sim::courseCorrection(const std::string& label) {
  Mission& M = mission;
  const Body& tb = BODIES[M.target];
  double span = std::max(M.tArr - M.tDep, DAY);
  double tEnd = std::max(M.tArr + 0.6 * span, t + 0.3 * span);
  Correction res = planCorrection(s, t, tEnd, M.target, tb.R + tb.arrAlt);
  const Prediction& p = res.pred;
  double predAlt = p.inSOI ? p.rp - tb.R : p.rp;
  if (res.dv < 0.3) {
    log(label + ": on course (predicted pass " + fmtKm(predAlt) + (p.inSOI ? " above " : " from ") + nm(tb) + ")");
    return;
  }
  double dv = res.dv, have = dvRemaining();
  if (dv > have) { dv = have; log("Not enough fuel for the full correction!", 2); }
  burn = Burn();
  burn.dv = dv;
  burn.dir = {res.dvx / res.dv, res.dvy / res.dv};
  phase = Phase::Tcm;
  log(label + ": " + fmtNum(res.dv, 1) + " m/s burn (aiming for " + fmtKm(tb.arrAlt) + " above " + nm(tb) + ")");
}

void Sim::endCapture(const Elements& el) {
  const Body& tb = BODIES[ref];
  if (el.e < 1 && el.e > 0.01 && hasFuel() && hasMission && !mission.trimmed) {
    mission.trimmed = true; mission.trimBurning = false; phase = Phase::Trim;
    log("Orbit came out a bit oval (" + fmtKm(el.rp - tb.R) + " x " + fmtKm(el.ra - tb.R) + "): rounding it at the next closest point");
    return;
  }
  if (el.e < 1) {
    phase = Phase::Orbit;
    if (el.e < 0.02) finishOutcome(std::string("Made it! In orbit around ") + nm(tb) + " at " + fmtKm(el.rp - tb.R) + " altitude", true);
    else finishOutcome("Made it! Captured into a " + fmtKm(el.rp - tb.R) + " x " + fmtKm(el.ra - tb.R) + " orbit around " + nm(tb), true);
  } else {
    phase = Phase::Free;
    finishOutcome(std::string("Flew past ") + nm(tb) + " at " + fmtKm(el.rp - tb.R) + ". Ran out of fuel before it could slow down enough to stay", false);
  }
}

// The autopilot wants thrust but every tank is empty
void Sim::onNoFuel(const Elements& el) {
  switch (phase) {
    case Phase::Ascent: log("Out of fuel before reaching orbit!", 2); phase = Phase::Free; break;
    case Phase::Depart: log("Out of fuel during the departure burn!", 2); startCruise(); break;
    case Phase::Tcm: phase = Phase::Cruise; break;
    case Phase::Capture: log("Out of fuel during the capture burn!", 2); mission.trimmed = true; endCapture(el); break;
    case Phase::Trim: mission.trimmed = true; endCapture(el); break;
    case Phase::Hoh1: case Phase::Hoh2: log("Out of fuel during the Hohmann transfer!", 2); phase = Phase::Free; break;
    default: break;
  }
  manual = 0;
}

// Seconds of engine time left in the current burn (for automatic time warp)
double Sim::burnRemaining() const {
  switch (phase) {
    case Phase::Depart: case Phase::Tcm: return burnTimeFor(std::max(0.0, burn.dv - burn.done));
    case Phase::Capture: case Phase::Trim: { Elements el = relElements(); return burnTimeFor(std::fabs(el.v - std::sqrt(el.mu / el.r))); }
    case Phase::Hoh1: return burnTimeFor(std::max(0.0, std::fabs(hoh.dv1) - (dvUsed - hoh.dvStart)));
    case Phase::Hoh2: return burnTimeFor(std::max(0.0, std::fabs(hoh.dv2) - (dvUsed - hoh.dvMid)));
    default: return 30;
  }
}

// Automatic time warp: one steady speed per stretch of the flight (never eases or ramps).
//   launch ~22 s | leaving Earth ~18 s | cruise ~70 s (the fast middle) | arriving ~12 s
enum { SEG_ASCENT, SEG_MANUAL, SEG_HOH, SEG_LEAVE, SEG_CRUISE, SEG_ARRIVE, SEG_IDLE };
int Sim::autoSeg() {
  if (phase == Phase::Ascent) return SEG_ASCENT;
  if (manual) return SEG_MANUAL;
  if (phase == Phase::Hoh1 || phase == Phase::HohCoast || phase == Phase::Hoh2) return SEG_HOH;
  if (!hasMission || outcome.has) return SEG_IDLE;
  const Mission& M = mission;
  if (phase == Phase::Parking || phase == Phase::Depart || (M.tDep > 0 && t < M.tDep + AUTO_LEAVE)) return SEG_LEAVE;
  if (phase == Phase::Capture || phase == Phase::Trim || awSeg == SEG_ARRIVE) return SEG_ARRIVE;
  if (ref == M.target) {
    Elements el = relElements();
    if (el.rv < 0 && el.tToPeri <= AUTO_ARRIVE) return SEG_ARRIVE;
  }
  return SEG_CRUISE;
}
double Sim::autoWarp() {
  if (phase == Phase::Prelaunch || phase == Phase::Crashed || phase == Phase::Stuck) return 1;
  int seg = autoSeg();
  if (seg != awSeg) {                                 // speed is chosen once, when the stretch begins
    awSeg = seg;
    double w;
    if (seg == SEG_ASCENT) w = ascentTime / AUTO_ASCENT_S;
    else if (seg == SEG_MANUAL) w = 10;
    else if (seg == SEG_HOH) w = hoh.tTransfer / 10;
    else if (seg == SEG_LEAVE) {                       // parking orbit + departure burn + first 6 h climbing away
      Elements el = relElements(EARTH);
      w = ((el.e < 1 ? el.period : 5400) + burnTimeFor(mission.plan.dep) + AUTO_LEAVE) / AUTO_LEAVE_S;
    } else if (seg == SEG_CRUISE) {                    // the long middle of the trip: fast
      double tArr = mission.tArr > 0 ? mission.tArr : t + mission.plan.T;
      w = std::max(DAY, tArr - t - AUTO_ARRIVE) / AUTO_CRUISE_S;
    } else if (seg == SEG_ARRIVE) {                    // approach + capture burn
      Elements el = relElements();
      w = std::max(600.0, std::isfinite(el.tToPeri) && el.rv < 0 ? el.tToPeri : 600.0) / AUTO_ARRIVE_S;
    } else { Elements el = relElements(); w = el.e < 1 ? el.period / 12 : 1e5; }   // after the mission: one orbit every ~12 s
    awWarp = clampd(w, 5, 3e7);
  }
  return awWarp;
}

// ============================================================
//  Route prediction (deterministic physics: a copy of the rocket flies ahead)
// ============================================================
RoutePredictor::RoutePredictor(const Sim& sim) : gen(sim.planGen), g(sim.ghost()) {
  if (g->phase == Phase::Prelaunch) g->launch();
  target = g->hasMission ? g->mission.target : -1;
  record(true);
}
void RoutePredictor::record(bool force) {
  const Bodies& B = g->B;
  int r = g->ref;
  double x = g->s.x - B.px[r], y = g->s.y - B.py[r], rr = std::hypot(x, y);
  if (!force && !pts.empty() && pts.back().ref == r && std::hypot(x - pts.back().x, y - pts.back().y) < 0.01 * rr) return;
  if (pts.size() >= 12000) return;
  pts.push_back({g->t, r, x, y, g->s.x, g->s.y, target >= 0 ? B.px[target] : 0, target >= 0 ? B.py[target] : 0, B.px[EARTH], B.py[EARTH]});
  int idx = (int)pts.size() - 1;
  if (segs.empty() || segs.back().ref != r) segs.push_back({r, idx, idx, g->t, rr});
  RouteSeg& sg = segs.back();
  sg.i1 = idx;
  if (rr < sg.rmin) { sg.rmin = rr; sg.ta = g->t; }
}
void RoutePredictor::checkStop() {
  if (g->phase == Phase::Crashed) { record(true); done = true; return; }
  bool settled = (!g->hasMission || g->outcome.has) && (g->phase == Phase::Orbit || g->phase == Phase::Free);
  if (settled && !std::isfinite(tStop)) {
    Elements el = g->relElements();
    double trip = g->hasMission && g->mission.T > 0 ? g->mission.T : 30 * DAY;
    tStop = g->t + (el.e < 1 ? std::min(1.05 * el.period, std::max(0.5 * trip, 2 * el.period)) : std::max(0.5 * trip, 30 * DAY));
  }
  if (g->t >= tStop || g->t - g->tLaunch > 80 * 365.25 * DAY || steps > 3000000) { record(true); done = true; }
}
bool RoutePredictor::work(double ms) {
  auto t0 = std::chrono::steady_clock::now();
  while (!done && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() < ms) {
    for (int k = 0; k < 60 && !done; k++) {
      Phase ph = g->phase;
      g->step(std::min(1e9, tStop - g->t));
      steps++;
      record(g->phase != ph);
      checkStop();
    }
  }
  return done;
}

// Advance the simulation by at most dtMax seconds. Returns the time actually stepped.
double Sim::step(double dtMax) {
  if (phase == Phase::Prelaunch || phase == Phase::Crashed || phase == Phase::Stuck) return dtMax;
  if (snapCursor >= 0) { snaps.resize(snapCursor + 1); snapCursor = -1; }   // playing on from a rewind: drop the old future
  Phase phase0 = phase;
  computeBodies(t, B);
  ref = refOf(s.x, s.y, B);
  State rl = rel();
  Elements el = elements(rl.x, rl.y, rl.vx, rl.vy, BODIES[ref].GM);

  Cmd cmd = guide(rl, el);
  if (cmd.engine && !hasFuel()) { onNoFuel(el); cmd = Cmd(); cmd.dir = thrustDir; }
  // stage separation
  while (cmd.engine && fuelLeft[stage] <= 1e-9 && stage < (int)stages.size() - 1) {
    stage++;
    log("Stage " + std::to_string(stage) + " separation, stage " + std::to_string(stage + 1) + " ignition");
  }
  thrustDir = cmd.dir;
  nextIn = cmd.next;

  // ---- choose the time step ----
  double dt = ETA * tauMin(s.x, s.y, B);
  const Stage& st = stageInfo();
  double mStart = mass();
  bool firing = cmd.engine && st.thrust > 0 && fuelLeft[stage] > 0;
  double F = 0, mdot = 0, ve = 1;
  if (firing) {
    F = st.thrust; ve = st.isp * G0; mdot = F / ve;
    double a = F / mStart;
    dt = std::min({dt, 0.5, std::max(0.01, 1 / a)});          // at most ~1 m/s per step
    dt = std::min(dt, fuelLeft[stage] / mdot);                 // don't burn more fuel than we have
    if (std::isfinite(cmd.dvLeft)) {                           // stop exactly on the planned delta-v
      double tNeed = (mStart - mStart * std::exp(-cmd.dvLeft / ve)) / mdot;
      dt = std::min(dt, std::max(tNeed, 1e-4));
    }
  }
  State relE = ref == EARTH ? rl : rel(EARTH);
  double altE = std::hypot(relE.x, relE.y) - BODIES[EARTH].R;
  bool inAir = altE < 200e3 && (ref == EARTH || ref == MOON);
  if (inAir) dt = std::min(dt, 0.5);
  dt = std::max(1e-4, std::min({dt, dtMax, cmd.dtCap}));

  // ---- forces: gravity + thrust + air drag ----
  double t0 = t, area = PI * std::pow(cfg.diameter / 2, 2), dragMax = 0;
  Vec2 d = cmd.dir;
  int refNow = ref;
  auto acc = [&](double tt, double x, double y, double vx, double vy, double& ax, double& ay) {
    computeBodies(tt, B);
    gravAccel(x, y, refNow, B, ax, ay);
    double m = mStart - mdot * (tt - t0);
    if (F > 0) { ax += F / m * d.x; ay += F / m * d.y; }      // a = F/m
    if (inAir) {
      double rx = x - B.px[EARTH], ry = y - B.py[EARTH], rr = std::hypot(rx, ry);
      double rho = airDensity(rr - BODIES[EARTH].R);
      if (rho > 0) {
        double wx = vx - (B.vx[EARTH] - EARTH_SPIN * ry), wy = vy - (B.vy[EARTH] + EARTH_SPIN * rx);   // air moves with Earth
        double w = std::hypot(wx, wy), k = 0.5 * rho * w * CD * area / m;
        ax -= k * wx; ay -= k * wy;
        dragMax = std::max(dragMax, k * w);
      }
    }
  };
  rk4(t0, s, dt, acc);
  t += dt;
  dragAcc = dragMax;

  // ---- rocket equation for this step ----
  if (firing) {
    double dm = std::min(mdot * dt, fuelLeft[stage]);
    double dvStep = ve * std::log(mStart / (mStart - dm));      // dv = Isp g0 ln(Mi/Mf)
    fuelLeft[stage] -= dm;
    if (fuelLeft[stage] < 1e-6) fuelLeft[stage] = 0;
    dvUsed += dvStep;
    burn.done += dvStep;
    thrust = F; burning = true;
  } else { thrust = 0; burning = false; }

  afterStep();
  if (isBurn(phase0) && !isBurn(phase)) planGen = nextGen();   // a burn just finished: re-plan the route from here
  return dt;
}

void Sim::afterStep() {
  computeBodies(t, B);
  for (int i = 0; i < NB; i++) {
    double dx = s.x - B.px[i], dy = s.y - B.py[i], r = std::hypot(dx, dy);
    const Body& b = BODIES[i];
    if (r < b.R) {
      if (i == EARTH && (phase == Phase::Ascent || phase == Phase::Stuck)) {
        // still sitting on the pad (not enough thrust yet): ride along with the spinning Earth
        if (phase == Phase::Ascent && (!hasFuel() || stageInfo().thrust <= 0)) {
          phase = Phase::Stuck; burning = false;
          finishOutcome(hasFuel() ? "Never left the pad: the first stage has no thrust"
                                  : "Never left the pad: it burned all its fuel without ever getting light enough to lift off", false);
        }
        double ux = dx / r, uy = dy / r;
        s.x = B.px[i] + b.R * ux; s.y = B.py[i] + b.R * uy;
        s.vx = B.vx[i] - EARTH_SPIN * b.R * uy; s.vy = B.vy[i] + EARTH_SPIN * b.R * ux;
        continue;
      }
      double vrel = std::hypot(s.vx - B.vx[i], s.vy - B.vy[i]);
      phase = Phase::Crashed; burning = false;
      outcome = Outcome{};                                // a crash replaces any earlier result
      std::string what = i == SUN ? "Fell into the Sun" : (i >= 5 && i <= 8) ? std::string("Plunged into ") + nm(b) + "'s atmosphere"
                                                                                : std::string("Crashed into ") + nm(b);
      bool wasTarget = hasMission && mission.target == i;
      finishOutcome(what + " at " + fmtSpeed(vrel) + (wasTarget ? " (it got there, but too fast to stop!)" : ""), false);
      return;
    }
  }
  ref = refOf(s.x, s.y, B);
  State rl = rel();
  double rr = std::hypot(rl.x, rl.y);
  if (ref == EARTH) maxAlt = std::max(maxAlt, rr - BODIES[EARTH].R);
  // trail, stored relative to the nearby body so orbits draw cleanly
  if (trail.empty() || trail.back().ref != ref || std::hypot(rl.x - trail.back().x, rl.y - trail.back().y) > 0.012 * rr) {
    int tg = hasMission ? mission.target : -1;
    trail.push_back({t, ref, rl.x, rl.y, s.x, s.y, tg >= 0 ? B.px[tg] : 0, tg >= 0 ? B.py[tg] : 0, B.px[EARTH], B.py[EARTH]});
    if (trail.size() > 8000) { trail.erase(trail.begin()); trailDropped++; }
  }
}

// Quick test flight to orbit (used for the pre-launch prediction)
AscentEstimate estimateAscent(Config cfg) {
  cfg.target = -1;
  cfg.probe = true;
  Sim sim(cfg);
  sim.launch();
  int n = 0;
  while (sim.phase == Phase::Ascent && n++ < 200000) sim.step(1);
  return {sim.phase == Phase::Orbit, sim.dvRemaining(), sim.dvUsed, sim.t - sim.tLaunch};
}

}  // namespace phys
