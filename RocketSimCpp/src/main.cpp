// ============================================================
//  main.cpp : Windows app (Win32 + GDI+) for the Rocket Mission Simulator
//  Draws the Solar System and the rocket, runs the controls, and shows the
//  live equations. All the physics lives in physics.cpp.
// ============================================================
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <objidl.h>
#include <algorithm>
#include <array>
namespace Gdiplus { using std::max; using std::min; }
#include <gdiplus.h>

#include <chrono>
#include <cmath>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include "physics.h"
#include "rockets.h"

using namespace Gdiplus;
using namespace phys;
using Clock = std::chrono::steady_clock;

// ============================================================
//  Small helpers: text, numbers, colors
// ============================================================
static std::wstring W(const std::string& s) {
  if (s.empty()) return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}
static std::wstring num(double x, int d = 0) { return W(fmtNum(x, d)); }
static std::wstring spd(double v) { return num(v) + L" m/s"; }
static std::wstring kgs(double m) { return num(m) + L" kg"; }
static std::wstring dist(double m) {
  double a = std::fabs(m);
  if (a >= 0.05 * AU) return num(m / AU, 2) + L" AU";
  if (a >= 1e9) return num(m / 1e9, 2) + L" million km";
  if (a >= 1e6) return num(m / 1e3) + L" km";
  return num(m / 1e3, 1) + L" km";
}
static std::wstring sci(double x, const wchar_t* unit) {
  if (!std::isfinite(x)) return L"∞";
  if (x == 0) return std::wstring(L"0 ") + unit;
  int e = (int)std::floor(std::log10(std::fabs(x)));
  static const wchar_t* SUP = L"⁰¹²³⁴⁵⁶⁷⁸⁹";
  std::wstring ex;
  for (char c : std::to_string(e)) ex += c == '-' ? L'⁻' : SUP[c - '0'];
  wchar_t buf[32];
  swprintf(buf, 32, L"%.2f", x / std::pow(10.0, e));
  return std::wstring(buf) + L"×10" + ex + L" " + unit;
}
static std::wstring dur(double t) {
  if (!std::isfinite(t)) return L"∞";
  if (t > 2 * 365.25 * DAY) return num(t / (365.25 * DAY), 1) + L" years";
  if (t > 2 * DAY) return num(t / DAY, 1) + L" days";
  long long h = (long long)(t / 3600), m = (long long)std::fmod(t / 60, 60), s = (long long)std::fmod(t, 60);
  std::wstring out;
  if (h) out += std::to_wstring(h) + L"h ";
  if (h || m) out += std::to_wstring(m) + L"m ";
  return out + std::to_wstring(s) + L"s";
}
static std::wstring fmtWarp(double w) {
  if (w < 1e4) return num(std::round(w)) + L"×";
  if (w < 1e6) return num(w / 1e3) + L"k×";
  return num(w / 1e6, 1) + L"M×";
}
static Color C(unsigned rgb, int a = 255) { return Color((BYTE)a, (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255); }
static Color shade(unsigned rgb, double f) {
  auto c = [&](int v) { return (BYTE)std::max(0, std::min(255, (int)std::round(v * f))); };
  return Color(255, c((rgb >> 16) & 255), c((rgb >> 8) & 255), c(rgb & 255));
}

// theme
const unsigned BG = 0x04060c, PANEL = 0x131a2a, LINE = 0x2c3a58, TEXT = 0xf0f3fa, DIM = 0xaeb9d0, ACCENT = 0xffb85c,
               GO = 0x2ecc71, BLUE = 0x5ab0ff, BAD = 0xff6b6b, WARN = 0xffd166, FIELD = 0x0d1322, BTN = 0x1c2740;

// ============================================================
//  App state
// ============================================================
static HWND hwnd;
// Drawing happens in "logical" pixels (W_, H_, panelW, canvasW) and is scaled by ui = DPI/96,
// so text stays crisp and readable on high-DPI laptop screens. px* values are real pixels.
static int W_ = 1400, H_ = 860, panelW = 430, canvasW = 970;
static int pxW = 1400, pxH = 860, pxPanelW = 430, pxCanvasW = 970;
static float ui = 1;
static HDC backDC = nullptr, panelDC = nullptr;
static HBITMAP backBmp = nullptr, panelBmp = nullptr;
static const int PANEL_MAX_H = 5000;
static Font *fUI, *fUIb, *fSmall, *fMono, *fTitle, *fEq, *fBanner, *fVal, *fLbl, *fMap, *fMapS;

static Sim* sim = nullptr;
static bool halted() { return sim->phase == Phase::Crashed || sim->phase == Phase::Stuck; }
static Build build = PRESETS[1].build;            // Moon rocket
static int target = MOON, hohChoice = 1;
static const double WARPS[] = {1, 10, 100, 1e3, 1e4, 1e5, 1e6, 1e7};
static int wi = 3;
static bool paused = false, skipping = false, autoOn = true;
static double autoW = 10, effWarp = 1;
static int viewMode = 0;                           // 0 auto, 1 rocket close-up, 2 nearby body, 3 solar system, 4 follow rocket
static const wchar_t* VIEW_NAMES[] = {L"Auto view", L"Rocket close-up", L"Nearby body", L"Solar System", L"Follow rocket", L"Free cam"};
static const int VIEW_FREE = 5, NUM_VIEWS = 6;
static bool dragging = false;                      // free cam: mouse drag in the space view
static float dragX = 0, dragY = 0, dragDist = 0;
static bool turningDrag = false;                   // right-drag or Shift+drag rotates instead of panning
// rewind: hold the button, or drag the timeline bar
static bool rewindHeld = false, scrubbing = false;
static double rewindAcc = 0, sinceSnap = 0;
static Phase lastSnapPhase = Phase::Prelaunch;
static RectF timelineRect;
static double zoomMul = 1;
static float panelScroll = 0, panelContentH = 0;
static bool halted();                                // crashed or stuck on the pad: nothing left to fly
static bool panelHidden = false;
static std::wstring flashMsg;                        // a short message shown in the banner for a few seconds
static std::chrono::steady_clock::time_point flashUntil;                     // the side panel can be hidden so the map fills the window
static RectF hideBtnRect;                            // "Hide panel" button, in on-screen panel coordinates
static void setPanelHidden(bool h);
static bool panelDirty = true;
static Clock::time_point lastPanel;
static int holdDir = 0;                            // manual burn button being held

struct Hit { RectF r; std::function<void()> click; int hold = 0; };
static std::vector<Hit> canvasHits, panelHits;

struct Star { float x, y, b; };
static std::vector<Star> stars;

// pre-launch prediction
struct VRow { std::wstring a, b; };
static struct {
  std::wstring head, note, buildLine;
  int level = 0;                                   // 0 good, 1 warn, 2 bad
  std::vector<VRow> rows;
  std::vector<std::wstring> stageLines;
} verdict;

static Config currentConfig() { return buildConfig(build, target); }

// ============================================================
//  Pre-launch prediction (rocket equation + a quick test flight)
// ============================================================
static void updateVerdict() {
  Config cfg = currentConfig();
  verdict.rows.clear(); verdict.stageLines.clear(); verdict.note.clear();
  double m = cfg.payload;
  for (auto& s : cfg.stages) m += s.dry + s.fuel;
  verdict.buildLine = L"Liftoff mass " + kgs(m) + L" · total Δv " + spd(stagedDv(cfg));
  double mm = m;
  for (size_t i = 0; i < cfg.stages.size(); i++) {
    const Stage& s = cfg.stages[i];
    double dv = s.fuel > 0 ? s.isp * G0 * std::log(mm / (mm - s.fuel)) : 0, twr = s.thrust / (mm * G0);
    verdict.stageLines.push_back(L"Stage " + std::to_wstring(i + 1) + L": Δv " + spd(dv) + L", Isp " + num(s.isp) +
                                 L" s, thrust/weight " + num(twr, 2));
    mm -= s.dry + s.fuel;
  }
  AscentEstimate asc = estimateAscent(cfg);
  if (!asc.ok) {
    verdict.level = 2; verdict.head = L"Won't reach orbit";
    verdict.note = L"Runs out of fuel during launch after using " + spd(asc.dvUsed) +
                   L". Getting to orbit takes about 8,800 to 10,000 m/s. Try a bigger booster or more stages.";
    return;
  }
  if (target < 0) {
    verdict.level = 0; verdict.head = L"Reaches Earth orbit";
    verdict.note = L"Uses " + spd(asc.dvUsed) + L" to get to orbit (" + dur(asc.time) + L"), with " + spd(asc.dvLeft) + L" left over.";
    return;
  }
  const Body& b = BODIES[target];
  MissionPlan pl = missionPlan(target, BODIES[EARTH].R + 200e3);
  double left = asc.dvLeft, base = pl.dep + pl.tcm;
  std::wstring name = target == MOON ? L"the Moon" : W(b.name);
  if (left >= base + pl.capCirc) { verdict.level = 0; verdict.head = L"Should make it into a low orbit around " + name; }
  else if (left >= base + pl.capBound) { verdict.level = 1; verdict.head = L"Should get captured into a long, stretched orbit around " + name; }
  else if (left >= base) { verdict.level = 1; verdict.head = L"Reaches " + name + L" but can't slow down: flyby"; }
  else { verdict.level = 2; verdict.head = L"Not enough Δv to reach " + name + L" (short by " + spd(base - left) + L")"; }
  verdict.rows.push_back({L"Launch to orbit (test flight)", spd(asc.dvUsed)});
  verdict.rows.push_back({target == MOON ? L"Push toward the Moon" : L"Escape Earth toward " + name, spd(pl.dep)});
  verdict.rows.push_back({L"Course corrections (est.)", L"~" + spd(pl.tcm)});
  verdict.rows.push_back({L"Stop: round orbit / just captured", spd(pl.capCirc) + L" / " + spd(pl.capBound)});
  verdict.rows.push_back({L"Your rocket", spd(asc.dvUsed + asc.dvLeft)});
  verdict.note = L"Trip time about " + dur(pl.T) + L" (half a Hohmann ellipse).";
  if (target != MOON) {
    double tw = nextWindow(target, sim && sim->phase == Phase::Prelaunch ? sim->t : nowJ2000());
    verdict.note += L" Next launch window: " + W(dateStr(tw).substr(0, 10)) + L" (the sim jumps ahead to it).";
  }
}

static void onBuildChange() {
  if (sim->phase == Phase::Prelaunch) sim->reset(currentConfig());
  updateVerdict();
  panelDirty = true;
}

// ============================================================
//  Camera
// ============================================================
static struct { int anchor = -1; double ox = 0, oy = 0, span = 60e3, x = 0, y = 0, rot = 0, c = 1, sn = 0, freeSpan = 1e7, freeRot = 0; } cam;
static void anchorPos(int a, double& x, double& y) {
  if (a < 0) { x = sim->s.x; y = sim->s.y; } else { x = sim->B.px[a]; y = sim->B.py[a]; }
}
struct CamTarget { int anchor; double span, rot; bool free = false; };
static CamTarget camTarget() {
  if (viewMode == VIEW_FREE) return {cam.anchor, cam.freeSpan, cam.freeRot, true};
  int ref = sim->ref;
  State rl = sim->rel(), rE = sim->rel(EARTH);
  double r = std::hypot(rl.x, rl.y), altE = std::hypot(rE.x, rE.y) - BODIES[EARTH].R;
  int mode = viewMode;
  bool middle = sim->hasMission && !sim->outcome.has && (sim->phase == Phase::Parking || sim->phase == Phase::Depart ||
                                                          sim->phase == Phase::Cruise || sim->phase == Phase::Tcm);
  if (mode == 0) {
    if ((sim->phase == Phase::Prelaunch || sim->phase == Phase::Ascent) && altE < 150e3) mode = 1;
    else if (middle) mode = 4;                      // middle of the trip: follow the rocket
    else mode = ref == SUN ? 3 : 2;
  }
  if (mode == 4) {
    // keep the rocket in the middle, zoomed out enough to show the nearby body and where we're headed
    auto d = [&](int i) { return std::hypot(sim->s.x - sim->B.px[i], sim->s.y - sim->B.py[i]); };
    double ext = std::max(d(ref), BODIES[ref].R * 3);
    if (sim->hasMission) ext = std::max(ext, d(sim->mission.target) * 1.05);
    return {-1, ext * 2.6, 0};
  }
  if (mode == 2 && ref == SUN) mode = 3;
  if (mode == 1) return {-1, std::max(40e3, (r - BODIES[ref].R) * 3), PI / 2 - std::atan2(rl.y, rl.x)};
  if (mode == 2) {
    const Body& b = BODIES[ref];
    Elements el = sim->relElements();
    double ext = std::max(r, b.R * 1.6);
    if (el.e < 1 && el.ra < b.soi) ext = std::max(ext, el.ra);
    if (sim->hasMission && sim->mission.target == MOON && ref == EARTH && sim->phase != Phase::Ascent) ext = std::max(ext, BODIES[MOON].a * 1.08);
    return {ref, std::min(ext * 2.6, b.soi * 2.4), 0};
  }
  double ext = std::max(std::hypot(sim->s.x, sim->s.y), BODIES[EARTH].a * 1.1);
  if (sim->hasMission) ext = std::max(ext, BODIES[sim->mission.target == MOON ? EARTH : sim->mission.target].a * 1.08);
  return {SUN, ext * 2.6, 0};
}
static void updateCam() {
  CamTarget t = camTarget();
  if (t.anchor != cam.anchor) {
    double ax, ay, bx, by;
    anchorPos(cam.anchor, ax, ay); anchorPos(t.anchor, bx, by);
    cam.ox += ax - bx; cam.oy += ay - by; cam.anchor = t.anchor;
  }
  if (!t.free) { cam.ox *= 0.8; cam.oy *= 0.8; }        // free cam keeps where you dragged it
  double ts = t.free ? t.span : t.span * zoomMul;
  cam.span = t.free ? ts : std::exp(std::log(cam.span) + (std::log(ts) - std::log(cam.span)) * 0.18);
  double dr = std::fmod(std::fmod(t.rot - cam.rot + PI, TWO_PI) + TWO_PI, TWO_PI) - PI;   // turn so "up" points up in rocket view
  cam.rot += std::fabs(dr) < 1e-3 ? dr : dr * 0.25;
  cam.c = std::cos(cam.rot); cam.sn = std::sin(cam.rot);
  double ax, ay;
  anchorPos(cam.anchor, ax, ay);
  cam.x = ax + cam.ox; cam.y = ay + cam.oy;
}
// the two toolbar rows cover the bottom ~106 px, so the camera centers in the area above them
static double viewH() { return std::max(120, H_ - 106); }
static double scaleNow() { return std::min((double)canvasW, viewH()) / cam.span; }
static PointF toS(double x, double y) {
  double s = scaleNow(), dx = x - cam.x, dy = y - cam.y;
  return PointF((REAL)(canvasW / 2.0 + (dx * cam.c - dy * cam.sn) * s), (REAL)(viewH() / 2.0 - (dx * cam.sn + dy * cam.c) * s));
}
// ---------- Free cam: drag to look around, scroll to zoom ----------
// The camera attaches to the nearest planet (or the Sun in deep space) and stays put
// while the rocket flies through the view.
static void enterFree() {
  if (viewMode == VIEW_FREE) return;
  viewMode = VIEW_FREE;
  double ox, oy, nx, ny;                               // attach to the nearby body, keeping the exact same view
  anchorPos(cam.anchor, ox, oy); anchorPos(sim->ref, nx, ny);
  cam.ox += ox - nx; cam.oy += oy - ny; cam.anchor = sim->ref;
  cam.freeSpan = cam.span; cam.freeRot = cam.rot; zoomMul = 1;   // keep the exact same view, including its turn
}
static void zoomView(double f) {
  if (viewMode == VIEW_FREE) cam.freeSpan = std::min(2e14, std::max(2e3, cam.freeSpan * f));
  else zoomMul = std::min(1e4, std::max(1e-4, zoomMul * f));
}
static void fromS(double X, double Y, double& wx, double& wy) {   // screen point -> world point
  double s = scaleNow(), u = (X - canvasW / 2.0) / s, v = (viewH() / 2.0 - Y) / s;
  wx = cam.x + u * cam.c + v * cam.sn; wy = cam.y - u * cam.sn + v * cam.c;
}
static void panBy(double dxs, double dys) {                       // move the view by a screen-space drag
  double s = scaleNow(), u = dxs / s, v = -dys / s, dx = u * cam.c + v * cam.sn, dy = -u * cam.sn + v * cam.c;
  cam.ox -= dx; cam.oy -= dy; cam.x -= dx; cam.y -= dy;
}
static void rotateAt(double da, double X, double Y) {             // turn the view by da radians around a screen point
  double bx, by, ax, ay;
  fromS(X, Y, bx, by);
  cam.rot += da; cam.freeRot = cam.rot; cam.c = std::cos(cam.rot); cam.sn = std::sin(cam.rot);
  fromS(X, Y, ax, ay);
  cam.ox += bx - ax; cam.oy += by - ay; cam.x += bx - ax; cam.y += by - ay;
}
static const double ROT_STEP = PI / 12;                            // 15 degrees per key press / button click
static void zoomAt(double f, double X, double Y) {                // zoom keeping the point under the cursor fixed
  double bx, by, ax, ay;
  fromS(X, Y, bx, by);
  zoomView(f);
  cam.span = cam.freeSpan;
  fromS(X, Y, ax, ay);
  cam.ox += bx - ax; cam.oy += by - ay; cam.x += bx - ax; cam.y += by - ay;
}

static double screenAngleDeg(double dx, double dy) {
  return std::atan2(-(dx * cam.sn + dy * cam.c), dx * cam.c - dy * cam.sn) * 180 / PI;
}

// Polyline that skips points far off screen (GDI+ dislikes huge coordinates)
struct Poly {
  std::vector<PointF> pts;
  Graphics& g; Pen& pen;
  Poly(Graphics& g_, Pen& p_) : g(g_), pen(p_) {}
  void add(PointF p) {
    if (std::fabs(p.X) > 2e5 || std::fabs(p.Y) > 2e5 || !std::isfinite(p.X) || !std::isfinite(p.Y)) { flush(); return; }
    pts.push_back(p);
  }
  void flush() { if (pts.size() >= 2) g.DrawLines(&pen, pts.data(), (INT)pts.size()); pts.clear(); }
  ~Poly() { flush(); }
};

// circle that stays smooth even when it is millions of pixels wide
static bool circlePath(GraphicsPath& path, double cx, double cy, double R, bool closed) {
  double s = scaleNow(), pr = R * s, diag = std::hypot((double)canvasW, (double)H_);
  PointF c = toS(cx, cy);
  double dc = std::hypot(c.X - canvasW / 2.0, c.Y - viewH() / 2.0);
  if (dc - pr > diag) return false;
  if (pr - dc > diag) {
    if (!closed) return false;
    path.AddRectangle(RectF(0, 0, (REAL)canvasW, (REAL)H_));
    return true;
  }
  if (pr < 20000) { path.AddEllipse((REAL)(c.X - pr), (REAL)(c.Y - pr), (REAL)(2 * pr), (REAL)(2 * pr)); return true; }
  double ac = std::atan2(viewH() / 2.0 - c.Y, canvasW / 2.0 - c.X);
  double half = std::min(PI, std::sqrt(4 * diag / pr) + diag / pr);
  std::vector<PointF> pts;
  for (int i = 0; i <= 360; i++) {
    double a = ac - half + 2 * half * i / 360;
    pts.push_back(PointF((REAL)(c.X + pr * std::cos(a)), (REAL)(c.Y + pr * std::sin(a))));
  }
  path.AddLines(pts.data(), (INT)pts.size());
  if (closed) path.CloseFigure();
  return true;
}

// ============================================================
//  Drawing helpers
// ============================================================
static void roundRect(GraphicsPath& p, RectF r, float rad) {
  float d = rad * 2;
  p.AddArc(r.X, r.Y, d, d, 180, 90);
  p.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
  p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
  p.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
  p.CloseFigure();
}
static void fillRound(Graphics& g, RectF r, float rad, Color fill, Color border = Color(0, 0, 0, 0), float bw = 1) {
  GraphicsPath p;
  roundRect(p, r, rad);
  SolidBrush br(fill);
  g.FillPath(&br, &p);
  if (border.GetA() > 0) { Pen pen(border, bw); g.DrawPath(&pen, &p); }
}
static void text(Graphics& g, const std::wstring& s, Font* f, Color col, float x, float y) {
  SolidBrush br(col);
  g.DrawString(s.c_str(), -1, f, PointF(x, y), &br);
}
static float textW(Graphics& g, const std::wstring& s, Font* f) {
  RectF b;
  g.MeasureString(s.c_str(), -1, f, PointF(0, 0), &b);
  return b.Width;
}
// text with a dark outline so map labels stay readable on top of orbit lines and stars
static void haloText(Graphics& g, const std::wstring& s, Font* f, Color col, float x, float y, bool right = false) {
  FontFamily ff;
  f->GetFamily(&ff);
  StringFormat sf;
  if (right) sf.SetAlignment(StringAlignmentFar);
  GraphicsPath p;
  p.AddString(s.c_str(), -1, &ff, f->GetStyle(), f->GetSize(), PointF(x, y), &sf);
  Pen halo(Color(235, 4, 6, 12), 3.5f);
  halo.SetLineJoin(LineJoinRound);
  g.DrawPath(&halo, &p);
  SolidBrush br(col);
  g.FillPath(&br, &p);
}
static float textBox(Graphics& g, const std::wstring& s, Font* f, Color col, float x, float y, float w, bool draw = true) {
  RectF b;
  StringFormat sf;
  g.MeasureString(s.c_str(), -1, f, RectF(0, 0, w, 10000), &sf, &b);
  if (draw) { SolidBrush br(col); g.DrawString(s.c_str(), -1, f, RectF(x, y, w, b.Height + 2), &sf, &br); }
  return b.Height;
}
static void textRight(Graphics& g, const std::wstring& s, Font* f, Color col, float xr, float y) {
  text(g, s, f, col, xr - textW(g, s, f), y);
}
// style: 0 normal, 1 green "go", 2 selected (blue), 3 held (orange)
static void button(Graphics& g, RectF r, const std::wstring& label, int style, bool enabled, float rad = 6, Font* f = nullptr) {
  Color fill = style == 1 ? C(GO) : style == 2 ? C(BLUE) : style == 3 ? C(ACCENT) : C(BTN);
  Color tc = style ? C(0x001018) : C(TEXT);
  if (!enabled) { fill = C(BTN, 110); tc = C(TEXT, 90); }
  fillRound(g, r, rad, fill, C(style == 2 ? BLUE : LINE));
  if (!f) f = style ? fUIb : fUI;
  float tw = textW(g, label, f);
  text(g, label, f, tc, r.X + (r.Width - tw) / 2, r.Y + (r.Height - f->GetHeight(&g)) / 2);
}

// ============================================================
//  The space view
// ============================================================
static void drawBody(Graphics& g, int i, bool isTarget) {
  const Body& b = BODIES[i];
  double s = scaleNow();
  PointF p = toS(sim->B.px[i], sim->B.py[i]);
  double minPx = i == SUN ? 6 : i == MOON ? 2 : 3, pr = std::max(b.R * s, minPx);
  if (i == SUN && std::fabs(p.X) < 1e5 && std::fabs(p.Y) < 1e5) {
    GraphicsPath gp;
    gp.AddEllipse((REAL)(p.X - pr * 4), (REAL)(p.Y - pr * 4), (REAL)(pr * 8), (REAL)(pr * 8));
    PathGradientBrush pgb(&gp);
    pgb.SetCenterColor(Color(140, 255, 210, 90));
    Color sur[] = {Color(0, 255, 210, 90)};
    INT n = 1;
    pgb.SetSurroundColors(sur, &n);
    g.FillPath(&pgb, &gp);
  }
  GraphicsPath path;
  if (b.R * s >= minPx) { if (!circlePath(path, sim->B.px[i], sim->B.py[i], b.R, true)) return; }
  else path.AddEllipse((REAL)(p.X - pr), (REAL)(p.Y - pr), (REAL)(2 * pr), (REAL)(2 * pr));
  if (pr < 20000 && pr > 2.5) {
    PathGradientBrush pgb(&path);
    pgb.SetCenterPoint(PointF((REAL)(p.X - pr * 0.35), (REAL)(p.Y - pr * 0.35)));
    pgb.SetCenterColor(shade(b.color, 1.25));
    Color sur[] = {shade(b.color, 0.55)};
    INT n = 1;
    pgb.SetSurroundColors(sur, &n);
    g.FillPath(&pgb, &path);
  } else {
    SolidBrush br(C(b.color));
    g.FillPath(&br, &path);
  }
  if (i == EARTH && b.R * s > 40) {   // Karman line (100 km): the edge of space
    GraphicsPath k;
    if (circlePath(k, sim->B.px[i], sim->B.py[i], b.R + 100e3, false)) { Pen pen(C(0x8cbeff, 90), 1); g.DrawPath(&pen, &k); }
  }
  PointF ep = toS(sim->B.px[EARTH], sim->B.py[EARTH]);
  bool crowded = i == MOON && std::hypot(p.X - ep.X, p.Y - ep.Y) < 16;   // Moon label would overlap Earth's
  if (pr < 40 && !crowded && p.X > -50 && p.X < canvasW + 50 && p.Y > -50 && p.Y < H_ + 50) {
    haloText(g, W(b.name), fMap, isTarget ? C(ACCENT) : C(0xe8eefa), (REAL)(p.X + pr + 5), (REAL)(p.Y - pr - 19));
    if (isTarget) { Pen pen(C(ACCENT), 1.2f); g.DrawEllipse(&pen, (REAL)(p.X - pr - 6), (REAL)(p.Y - pr - 6), (REAL)(2 * pr + 12), (REAL)(2 * pr + 12)); }
  }
}

// ---------- the predicted route (blue line) ----------
// A hidden copy of the rocket flies the whole mission ahead of time; its path is the route.
// It re-plans only when the path changes (after a burn, a manual burn, a new build).
static std::unique_ptr<RoutePredictor> route, nextRoute;
static Bodies anchorBuf;
static void updateRoute() {
  if (nextRoute && nextRoute->gen != sim->planGen) nextRoute.reset();
  if (!nextRoute && (!route || route->gen != sim->planGen)) nextRoute = std::make_unique<RoutePredictor>(*sim);
  if (nextRoute && nextRoute->work(6)) route = std::move(nextRoute);
  // flew past the end of the drawn route (e.g. many laps of a final orbit): extend it
  if (route && route->done && !nextRoute && route->gen == sim->planGen && !route->pts.empty() &&
      sim->phase != Phase::Prelaunch && !halted() && sim->t > route->pts.back().t) sim->planGen = nextGen();
}
// Where to draw each route point so the line stays put:
//  - arrived at the target: everything as seen from the target
//  - near the body we're at now: around that body (moves with it, like an orbit should)
//  - everything else: along the "backbone" (fixed to the Sun on planet trips, to Earth on Moon trips)
//  - the final orbit at the destination: parked at the spot where we'll meet that body
// Which point of view to draw paths from (shared by the blue route and the orange trail,
// so they always line up).
struct ViewFrame { int F, Tg; bool helio, pre, earthFrame, free = false; int A = 0; };
static ViewFrame viewFrame() {
  bool helio = false;
  if (route) { for (auto& sg : route->segs) if (sg.ref == SUN) helio = true; }
  else helio = sim->hasMission && sim->mission.target != MOON;
  // Free cam: one fixed point of view (the body the camera rides with) that never switches
  if (viewMode == VIEW_FREE && cam.anchor >= 0)
    return {cam.anchor, route ? route->target : (sim->hasMission ? sim->mission.target : -1), helio, false, false, true, cam.anchor};
  bool pre = sim->phase == Phase::Prelaunch && helio;   // on the pad: show the trip where it will really happen
  int F = pre ? SUN : sim->ref;
  int Tg = route ? route->target : (sim->hasMission ? sim->mission.target : -1);
  return {F, Tg, helio, pre, !helio && F == EARTH};
}
template <class Pt>
static void place(const Pt& p, const ViewFrame& vf, double& x, double& y) {
  const Bodies& B = sim->B;
  if (vf.Tg >= 0 && vf.F == vf.Tg) { x = B.px[vf.Tg] + p.X - p.tx; y = B.py[vf.Tg] + p.Y - p.ty; }
  else if (p.ref == vf.F) { x = B.px[vf.F] + p.x; y = B.py[vf.F] + p.y; }
  else if (vf.earthFrame) { x = B.px[EARTH] + p.X - p.ex; y = B.py[EARTH] + p.Y - p.ey; }
  else { x = p.X; y = p.Y; }
}

// Free cam: each stretch of a path (route or trail) is drawn the way it looks from the body it's near: one smooth arc
// around the Sun while cruising, clean orbits around a planet. The stretches are joined end to end, and the one the
// rocket is in sits around its body's current position, so the rocket is always on the line. (Drawing a years-long trip
// as seen from Earth instead makes it loop once a year, because Earth keeps circling the Sun.)
// runs = stretches in time order; fills C (point p of run k goes at p.x + C[k]) and returns the rocket's run.
struct Run { int ref, i0, i1; };
template <class Pt>
static int freeOffsets(const std::vector<Pt>& pts, const std::vector<Run>& runs, std::vector<std::array<double, 2>>& C) {
  const Bodies& B = sim->B;
  int n = (int)runs.size(), c = -1;
  C.assign(n, {0, 0});
  auto gap = [&](const Run& r) {
    double t0 = pts[r.i0].t, t1 = pts[r.i1].t;
    return sim->t < t0 ? t0 - sim->t : sim->t > t1 ? sim->t - t1 : 0.0;
  };
  double best = 1e300;
  for (int pass = 0; pass < 2 && c < 0; pass++)          // the rocket's own body first, else just the nearest in time
    for (int k = 0; k < n; k++)
      if ((pass == 1 || runs[k].ref == sim->ref) && gap(runs[k]) < best) { best = gap(runs[k]); c = k; }
  C[c] = {B.px[runs[c].ref], B.py[runs[c].ref]};
  auto seenFrom = [&](int k, const Pt& q, double& ux, double& uy) {
    double bx, by;
    bodyPos(runs[k].ref, q.t, bx, by);
    ux = q.X - bx; uy = q.Y - by;
  };
  double ux, uy;
  for (int k = c + 1; k < n; k++) { const Pt& q = pts[runs[k - 1].i1]; seenFrom(k, q, ux, uy); C[k] = {q.x + C[k - 1][0] - ux, q.y + C[k - 1][1] - uy}; }
  for (int k = c - 1; k >= 0; k--) { const Pt& q = pts[runs[k + 1].i0]; seenFrom(k, q, ux, uy); C[k] = {q.x + C[k + 1][0] - ux, q.y + C[k + 1][1] - uy}; }
  return c;
}

static bool drawRoute(Graphics& g) {
  if (!route || route->pts.size() < 2) return false;
  const Bodies& B = sim->B;
  const auto& pts = route->pts;
  ViewFrame vf = viewFrame();
  int Tg = vf.Tg, F = vf.F;
  bool pre = vf.pre, earthFrame = vf.earthFrame;
  const RouteSeg& last = route->segs.back();
  double ax = 0, ay = 0;                                  // where the final orbit is parked
  if (!vf.free && last.ref != F && last.ref != SUN) {
    computeBodies(last.ta, anchorBuf);
    if (earthFrame) { ax = B.px[EARTH] + anchorBuf.px[last.ref] - anchorBuf.px[EARTH]; ay = B.py[EARTH] + anchorBuf.py[last.ref] - anchorBuf.py[EARTH]; }
    else { ax = anchorBuf.px[last.ref]; ay = anchorBuf.py[last.ref]; }
  }
  std::vector<std::array<double, 2>> Cf;
  int cf = -1;
  if (vf.free) {
    std::vector<Run> runs;
    for (auto& sg : route->segs) runs.push_back({sg.ref, sg.i0, sg.i1});
    cf = freeOffsets(pts, runs, Cf);
    // the real flight and its predicted copy take slightly different time steps, so on a years-long trip they can drift
    // a hair apart (about 0.02% of the distance); shift the line by that hair so it runs exactly through the rocket at any zoom
    const RouteSeg& sg = route->segs[cf];
    if (sim->t >= pts[sg.i0].t && sim->t <= pts[sg.i1].t) {
      int i = sg.i0;
      while (i < sg.i1 && pts[i + 1].t <= sim->t) i++;
      const RoutePt& a = pts[i];
      const RoutePt& b = pts[std::min(i + 1, sg.i1)];
      double u = b.t > a.t ? (sim->t - a.t) / (b.t - a.t) : 0;
      double ex = sim->s.x - B.px[sg.ref] - (a.x + (b.x - a.x) * u), ey = sim->s.y - B.py[sg.ref] - (a.y + (b.y - a.y) * u);
      for (auto& c : Cf) { c[0] += ex; c[1] += ey; }
    }
  }
  Pen pen(C(BLUE, 215), 1.5f);
  {
    Poly poly(g, pen);
    for (size_t k = 0; k < route->segs.size(); k++) {
      const RouteSeg& sg = route->segs[k];
      for (int i = sg.i0; i <= sg.i1; i++) {
        const RoutePt& p = pts[i];
        double x, y;
        bool parked = !vf.free && &sg == &last && p.t >= sg.ta && !(Tg >= 0 && F == Tg) && p.ref != F;
        if (vf.free) { x = p.x + Cf[k][0]; y = p.y + Cf[k][1]; }
        else if (parked) { x = ax + p.x; y = ay + p.y; }       // the final orbit, parked where we'll meet that body
        else place(p, vf, x, y);
        poly.add(toS(x, y));
      }
    }
  }
  // markers: where we'll meet the destination, and (before launch) where Earth will be at launch
  auto ghostMark = [&](double x, double y, const std::wstring& label) {
    PointF p = toS(x, y);
    if (p.X < -50 || p.X > canvasW + 50 || p.Y < -50 || p.Y > viewH() + 50) return;
    Pen dp(C(ACCENT, 230), 1.2f);
    dp.SetDashStyle(DashStyleDash);
    g.DrawEllipse(&dp, p.X - 7, p.Y - 7, 14.0f, 14.0f);
    haloText(g, label, fMapS, C(0xffc06e), p.X + 11, p.Y + 4);
  };
  if (vf.free) {                                          // the arrival stretch is drawn around where the destination will be
    int k = (int)route->segs.size() - 1;
    if (Tg >= 0 && last.ref == Tg && cf != k) ghostMark(Cf[k][0], Cf[k][1], W(BODIES[Tg].name) + L" on arrival");
  } else {
    if (last.ref == Tg && F != Tg) ghostMark(ax, ay, W(BODIES[Tg].name) + L" on arrival");
    if (pre) ghostMark(pts[0].ex, pts[0].ey, L"Earth at launch");
  }
  return true;
}

static void drawConic(Graphics& g, bool haveRoute) {
  if (sim->phase == Phase::Prelaunch || sim->phase == Phase::Crashed) return;
  int ref = sim->ref;
  const Body& b = BODIES[ref];
  Elements el = sim->relElements();
  if (el.p < 1000) return;
  double cx = sim->B.px[ref], cy = sim->B.py[ref], rMax = ref == SUN ? 60 * AU : b.soi * 1.15;
  double maxNu = el.e < 1 ? PI : std::acos(-1 / el.e) * 0.995, dir = el.h >= 0 ? 1 : -1;
  Pen pen(C(BLUE, 230), 1.5f);
  if (!haveRoute) {                                       // fallback until the route is ready
    Poly poly(g, pen);
    for (int i = 0; i <= 500; i++) {
      double nu = -maxNu + 2 * maxNu * i / 500, r = el.p / (1 + el.e * std::cos(nu));
      if (r > rMax || r < 0) { poly.flush(); continue; }
      double a = el.omega + nu * dir;
      poly.add(toS(cx + r * std::cos(a), cy + r * std::sin(a)));
    }
  }
  auto mark = [&](double r, double ang, const wchar_t* label, unsigned col) {
    PointF p = toS(cx + r * std::cos(ang), cy + r * std::sin(ang));
    if (std::fabs(p.X) > 1e5 || std::fabs(p.Y) > 1e5) return;
    SolidBrush br(C(col));
    g.FillEllipse(&br, p.X - 3.5f, p.Y - 3.5f, 7.0f, 7.0f);
    PointF bp = toS(cx, cy);
    if (std::hypot(p.X - bp.X, p.Y - bp.Y) < 30) return;   // too close to the planet's own label
    haloText(g, std::wstring(label) + L" " + dist(r - b.R), fMapS, C(col), p.X + 7, p.Y - 20);
  };
  if (el.e > 0.003) {
    if (el.rp > b.R) mark(el.rp, el.omega, L"Pe", 0x9be7ff);
    if (el.e < 1 && el.ra < rMax) mark(el.ra, el.omega + PI, L"Ap", 0xffd27a);
  }
}

// ============================================================
//  What the rocket looks like: built from its real stages.
//  Heights follow the tank sizes (1.5 px per metre); widths are
//  squeezed a little so small rockets stay visible.
// ============================================================
static const double LOOK_PX = 1.5;
struct LookPart { int i; double w, len, bellW, bellL; bool hydro, strap; int cols; };
enum PayType { PAY_PROBE, PAY_SAT, PAY_LANDER, PAY_CREW };
struct Look { std::vector<LookPart> parts; PayType pay; double payW, payLen; };
struct StackItem { const LookPart* p; double x, ad; const LookPart* q; };
struct Stack { std::vector<StackItem> out; double payX, end; };
static const wchar_t* PAY_NAME[] = {L"Probe", L"Satellite", L"Lander", L"Crew capsule"};

static Look rocketLook(const std::vector<Stage>& stages, double payload, double diameter) {
  Look L;
  double d0 = std::max(0.3, diameter), m0 = stages.empty() ? 1 : stages[0].dry + stages[0].fuel, dPrev = d0;
  for (size_t i = 0; i < stages.size(); i++) {
    const Stage& s = stages[i];
    double m = s.dry + s.fuel;
    bool hydro = s.isp >= 400;
    // upper stages keep the booster's width unless they're much lighter
    double d = i == 0 ? d0 : std::min(dPrev, d0 * std::min(1.0, std::max(0.55, std::cbrt(m / (0.25 * m0)))));
    dPrev = d;
    double w = 4 + 1.6 * d, area = PI * d * d / 4;
    // tank length = propellant volume / cross-section (kerosene+LOX ~1030 kg/m3, hydrogen+LOX ~360 kg/m3)
    double len = std::max(0.9 * w, LOOK_PX * (s.fuel / ((hydro ? 360.0 : 1030.0) * area) + 0.35 * d));
    int cols = i > 0 ? 1 : s.thrust <= 3e6 ? 1 : s.thrust <= 13e6 ? 3 : s.thrust <= 20e6 ? 4 : 5;   // more thrust, more engines
    double bellW = i > 0 ? w * (hydro ? 0.7 : 0.58) : std::min(w * 0.62, w * 0.95 / cols);
    double bellL = i > 0 ? bellW * 1.05 : std::max(2.2, bellW * 0.9);
    L.parts.push_back({(int)i, w, len, bellW, bellL, hydro, i == 0 && d0 >= 5.5, cols});
  }
  double top = L.parts.empty() ? 6 : L.parts.back().w;
  L.pay = payload <= 800 ? PAY_PROBE : payload <= 2500 ? PAY_SAT : payload <= 7000 ? PAY_LANDER : PAY_CREW;
  static const double PL[] = {1.1, 2.2, 2.7, 1.75};
  L.payW = top; L.payLen = PL[L.pay] * top;
  return L;
}
// lay the stack out along the body: engine exit at x = 0, nose toward +x
static Stack lookStack(const Look& L, int from, bool only) {
  Stack S;
  int to = only ? from + 1 : (int)L.parts.size();
  double x = from < (int)L.parts.size() ? L.parts[from].bellL : 0;
  for (int i = from; i < to; i++) {
    const LookPart* p = &L.parts[i];
    const LookPart* q = i + 1 < to ? &L.parts[i + 1] : nullptr;
    double ad = q && p->w - q->w > 0.6 ? (p->w - q->w) * 0.7 : 0;
    S.out.push_back({p, x, ad, q});
    x += p->len + ad;
  }
  S.payX = x; S.end = only ? x : x + L.payLen;
  return S;
}
enum Shade { SH_KERO, SH_HYDRO, SH_GOLD, SH_WHITE, SH_DARK };
static void shadeFill(Graphics& g, Shade k, double w, GraphicsPath& path, Pen* outline) {
  static const unsigned SH[5][3] = {{0x8e97a6, 0xf5f7fb, 0x737c8c}, {0x8a4f22, 0xeda768, 0x6a3a16}, {0x7d5f17, 0xf3d273, 0x5e4710},
                                    {0x9aa2ae, 0xffffff, 0x7c8492}, {0x262a31, 0x7c8490, 0x1b1e23}};
  LinearGradientBrush br(PointF(0, (REAL)(-w / 2 - 0.5)), PointF(0, (REAL)(w / 2 + 0.5)), C(SH[k][0]), C(SH[k][2]));
  Color cols[] = {C(SH[k][0]), C(SH[k][1]), C(SH[k][2])};
  REAL pos[] = {0.0f, 0.38f, 1.0f};
  br.SetInterpolationColors(cols, pos, 3);
  g.FillPath(&br, &path);
  if (outline) g.DrawPath(outline, &path);
}
static void rectPath(GraphicsPath& p, double x, double y, double w, double h) { p.AddRectangle(RectF((REAL)x, (REAL)y, (REAL)w, (REAL)h)); }
static void polyPath(GraphicsPath& p, std::initializer_list<double> xy) {
  std::vector<PointF> v;
  for (auto it = xy.begin(); it != xy.end(); it += 2) v.push_back(PointF((REAL)*it, (REAL)*(it + 1)));
  p.AddPolygon(v.data(), (INT)v.size());
}
static std::vector<double> bellYs(const LookPart& p) {
  std::vector<double> ys;
  double pitch = p.cols > 1 ? (p.w * 0.95 - p.bellW) / (p.cols - 1) : 0;
  for (int j = 0; j < p.cols; j++) ys.push_back((j - (p.cols - 1) / 2.0) * pitch);
  return ys;
}
static void drawBells(Graphics& g, const std::vector<double>& ys, double bw, double bl, double x0, Pen* ol) {
  SolidBrush br(C(0x3b4049));
  for (double y : ys) {
    GraphicsPath p;
    polyPath(p, {x0 + bl, y - bw * 0.22, x0, y - bw / 2, x0, y + bw / 2, x0 + bl, y + bw * 0.22});
    g.FillPath(&br, &p); g.DrawPath(ol, &p);
  }
}
static void drawFlames(Graphics& g, const std::vector<double>& ys, double bw, bool hydro, double x0) {
  double fl = (7 + bw * 1.8) * (0.85 + 0.3 * (rand() % 1000) / 1000.0);
  LinearGradientBrush br(PointF((REAL)x0 + 0.5f, 0), PointF((REAL)(x0 - fl - 0.5), 0), Color(0, 0, 0, 0), Color(0, 0, 0, 0));
  Color hc[] = {Color(242, 235, 245, 255), Color(166, 140, 180, 255), Color(0, 90, 120, 255)};
  Color kc[] = {Color(255, 255, 248, 205), Color(242, 255, 170, 60), Color(0, 255, 70, 20)};
  REAL pos[] = {0.0f, hydro ? 0.35f : 0.3f, 1.0f};
  br.SetInterpolationColors(hydro ? hc : kc, pos, 3);
  for (double y : ys) {
    GraphicsPath p;
    PointF a((REAL)x0, (REAL)(y - bw * 0.42)), tip((REAL)(x0 - fl), (REAL)y), b((REAL)x0, (REAL)(y + bw * 0.42));
    // quadratic curves as cubic beziers (control points at 2/3 of the way to the quadratic control point)
    PointF q1((REAL)(x0 - fl * 0.35), (REAL)(y - bw * 0.7)), q2((REAL)(x0 - fl * 0.35), (REAL)(y + bw * 0.7));
    auto lerp = [](PointF u, PointF v, REAL t) { return PointF(u.X + (v.X - u.X) * t, u.Y + (v.Y - u.Y) * t); };
    p.AddBezier(a, lerp(a, q1, 2.0f / 3), lerp(tip, q1, 2.0f / 3), tip);
    p.AddBezier(tip, lerp(tip, q2, 2.0f / 3), lerp(b, q2, 2.0f / 3), b);
    p.CloseFigure();
    g.FillPath(&br, &p);
  }
}
static void quadTo(GraphicsPath& p, PointF a, PointF q, PointF b) {
  auto lerp = [](PointF u, PointF v, REAL t) { return PointF(u.X + (v.X - u.X) * t, u.Y + (v.Y - u.Y) * t); };
  p.AddBezier(a, lerp(a, q, 2.0f / 3), lerp(b, q, 2.0f / 3), b);
}
static void drawPayload(Graphics& g, const Look& L, double x, double maxW, Pen* ol) {
  double w = L.payW, h = w / 2, n = L.payLen;
  auto P = [](double a, double b) { return PointF((REAL)a, (REAL)b); };
  GraphicsPath p;
  if (L.pay == PAY_PROBE) {
    polyPath(p, {x, -h * 0.9, x + n, 0, x, h * 0.9});
    shadeFill(g, SH_GOLD, w, p, ol);
  } else if (L.pay == PAY_SAT) {
    p.AddLine(P(x, h), P(x, -h)); p.AddLine(P(x, -h), P(x + 0.35 * n, -h));
    quadTo(p, P(x + 0.35 * n, -h), P(x + 0.9 * n, -h), P(x + n, 0));
    quadTo(p, P(x + n, 0), P(x + 0.9 * n, h), P(x + 0.35 * n, h));
    p.CloseFigure();
    shadeFill(g, SH_WHITE, w, p, ol);
  } else if (L.pay == PAY_LANDER) {
    double hl = std::min(w * 1.3, maxW) / 2, a = 0.25 * w;
    p.AddLine(P(x, h), P(x, -h)); p.AddLine(P(x, -h), P(x + a, -hl)); p.AddLine(P(x + a, -hl), P(x + a + 1.15 * w, -hl));
    quadTo(p, P(x + a + 1.15 * w, -hl), P(x + n - 0.15 * w, -hl), P(x + n, 0));
    quadTo(p, P(x + n, 0), P(x + n - 0.15 * w, hl), P(x + a + 1.15 * w, hl));
    p.AddLine(P(x + a + 1.15 * w, hl), P(x + a, hl));
    p.CloseFigure();
    shadeFill(g, SH_WHITE, hl * 2, p, ol);
  } else {
    // crew: capsule plus launch escape tower
    polyPath(p, {x, -h * 0.95, x + 0.7 * w, -0.22 * w, x + 0.7 * w, 0.22 * w, x, h * 0.95});
    shadeFill(g, SH_DARK, w, p, ol);
    SolidBrush rod(C(0xc9ced6)), motor(C(0xe0552b));
    g.FillRectangle(&rod, (REAL)(x + 0.7 * w), (REAL)(-0.05 * w), (REAL)(0.62 * w), (REAL)(0.1 * w));
    GraphicsPath m;
    polyPath(m, {x + 1.3 * w, -0.1 * w, x + 1.55 * w, -0.1 * w, x + n, 0, x + 1.55 * w, 0.1 * w, x + 1.3 * w, 0.1 * w});
    g.FillPath(&motor, &m); g.DrawPath(ol, &m);
  }
}
// draw the stack from stage `from` up (or just that one stage when only); engine exit at the origin, nose toward +x
static Stack drawRocket(Graphics& g, const Look& L, int from, bool burning, bool only) {
  Stack S = lookStack(L, from, only);
  Pen ol(Color(153, 0, 0, 0), 0.6f);
  if (from < (int)L.parts.size()) {
    const LookPart& P0 = L.parts[from];
    std::vector<double> ys = bellYs(P0);
    if (P0.strap) {
      // strap-on side boosters (drawn behind the core, they drop with stage 1)
      double sw = P0.w * 0.36, sl = P0.len * 0.78, sy = P0.w / 2 + sw / 2 - 0.5, x0 = P0.bellL;
      for (int sgn : {-1, 1}) {
        std::vector<double> y1 = {sgn * sy};
        if (burning) drawFlames(g, y1, sw * 0.8, false, x0 - sw * 0.7);
        drawBells(g, y1, sw * 0.8, sw * 0.7, x0 - sw * 0.7, &ol);
        GraphicsState st = g.Save();
        g.TranslateTransform(0, (REAL)(sgn * sy));
        GraphicsPath body;
        rectPath(body, x0, -sw / 2, sl, sw);
        shadeFill(g, SH_KERO, sw, body, &ol);
        GraphicsPath nose;
        polyPath(nose, {x0 + sl, -sw / 2, x0 + sl + sw * 1.2, 0, x0 + sl, sw / 2});
        shadeFill(g, SH_KERO, sw, nose, &ol);
        g.Restore(st);
      }
    }
    if (burning) drawFlames(g, ys, P0.bellW, P0.hydro, 0);
    drawBells(g, ys, P0.bellW, P0.bellL, 0, &ol);
  }
  SolidBrush band(C(0x2a313d));
  for (const StackItem& it : S.out) {
    const LookPart& p = *it.p;
    double x = it.x;
    GraphicsPath body;
    rectPath(body, x, -p.w / 2, p.len, p.w);
    shadeFill(g, p.hydro ? SH_HYDRO : SH_KERO, p.w, body, &ol);
    if (p.hydro) {
      // foam-insulated hydrogen tank: orange with thin rings
      Pen ring(Color(140, 255, 240, 220), 0.6f);
      for (double f : {0.33, 0.66}) g.DrawLine(&ring, (REAL)(x + p.len * f), (REAL)(-p.w / 2), (REAL)(x + p.len * f), (REAL)(p.w / 2));
    } else {
      g.FillRectangle(&band, (REAL)(x + p.len * 0.84), (REAL)(-p.w / 2), (REAL)(p.len * 0.16), (REAL)p.w);   // interstage band
      if (p.i == 0) g.FillRectangle(&band, (REAL)x, (REAL)(-p.w / 2), (REAL)std::min(p.len * 0.07, 2.0), (REAL)p.w);   // engine section
    }
    if (it.ad > 0) {
      GraphicsPath a;
      polyPath(a, {x + p.len, -p.w / 2, x + p.len + it.ad, -it.q->w / 2, x + p.len + it.ad, it.q->w / 2, x + p.len, p.w / 2});
      shadeFill(g, SH_KERO, p.w, a, &ol);
    }
  }
  if (!only) drawPayload(g, L, S.payX, L.parts.empty() ? L.payW * 1.3 : L.parts[0].w, &ol);
  return S;
}
static void drawExplosion(Graphics& g, PointF c) {
  double r = 14 + (rand() % 100) / 25.0;
  std::vector<PointF> pts;
  for (int j = 0; j < 16; j++) {
    double a = j * PI / 8, rr = j % 2 ? r * 0.55 : r;
    pts.push_back(PointF((REAL)(c.X + rr * std::cos(a)), (REAL)(c.Y + rr * std::sin(a))));
  }
  GraphicsPath p;
  p.AddPolygon(pts.data(), (INT)pts.size());
  PathGradientBrush br(&p);
  br.SetCenterPoint(c);
  br.SetCenterColor(Color(255, 255, 250, 210));
  Color edge(0, 200, 40, 20);
  INT n = 1;
  br.SetSurroundColors(&edge, &n);
  REAL blendPos[] = {0.0f, 0.6f, 1.0f};
  Color blendCol[] = {Color(0, 200, 40, 20), Color(230, 255, 150, 40), Color(255, 255, 250, 210)};
  br.SetInterpolationColors(blendCol, blendPos, 3);
  g.FillPath(&br, &p);
}
// spent stages tumble away for a moment after they separate
struct Debris { int i; double t0, spin, side; };
static std::vector<Debris> debris;
static int lastStage = 0;
static double realNow() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }

static void drawScene(Graphics& g) {
  updateCam();
  SolidBrush bg(C(BG));
  g.FillRectangle(&bg, 0, 0, canvasW, H_);
  for (const Star& st : stars) {
    SolidBrush sb(Color((BYTE)(50 + st.b * 150), 255, 255, 255));
    g.FillRectangle(&sb, st.x * canvasW, st.y * H_, 1.3f, 1.3f);
  }
  double s = scaleNow();
  int tgt = sim->hasMission ? sim->mission.target : -1;

  // orbits of the planets and the Moon
  for (int i = 1; i <= 8; i++) {
    GraphicsPath p;
    if (circlePath(p, 0, 0, BODIES[i].a, false)) { Pen pen(i == tgt ? C(ACCENT, 115) : C(0x96a5c8, 42), 1); g.DrawPath(&pen, &p); }
  }
  if (BODIES[MOON].a * s > 8) {
    GraphicsPath p;
    if (circlePath(p, sim->B.px[EARTH], sim->B.py[EARTH], BODIES[MOON].a, false)) { Pen pen(tgt == MOON ? C(ACCENT, 115) : C(0x96a5c8, 56), 1); g.DrawPath(&pen, &p); }
  }
  // parking orbit target
  if (sim->phase == Phase::Prelaunch || sim->phase == Phase::Ascent) {
    GraphicsPath p;
    if (circlePath(p, sim->B.px[EARTH], sim->B.py[EARTH], BODIES[EARTH].R + sim->cfg.parkAlt, false)) {
      Pen pen(C(GO, 130), 1); pen.SetDashStyle(DashStyleDash); g.DrawPath(&pen, &p);
    }
  }
  bool haveRoute = drawRoute(g);                          // blue: the whole predicted route (future)
  drawConic(g, haveRoute);                                // still adds the Ap / Pe markers
  // orange trail on top: where we've been, drawn from the same point of view as the route so they line up
  {
    ViewFrame vf = viewFrame();
    Pen pen(C(ACCENT, 215), 1.4f);
    Poly poly(g, pen);
    std::vector<Run> runs;
    std::vector<std::array<double, 2>> Ct;
    if (vf.free && !sim->trail.empty()) {
      for (int i = 0; i < (int)sim->trail.size(); i++) {
        if (!runs.empty() && runs.back().ref == sim->trail[i].ref) runs.back().i1 = i;
        else runs.push_back({sim->trail[i].ref, i, i});
      }
      freeOffsets(sim->trail, runs, Ct);
    }
    size_t k = 0;
    for (int i = 0; i < (int)sim->trail.size(); i++) {
      const TrailPt& p = sim->trail[i];
      double x, y;
      if (!runs.empty()) {
        if (i > runs[k].i1) k++;
        x = p.x + Ct[k][0]; y = p.y + Ct[k][1];
      } else place(p, vf, x, y);
      poly.add(toS(x, y));
    }
    if (!sim->trail.empty()) poly.add(toS(sim->s.x, sim->s.y));
  }
  for (int i = 0; i < NB; i++) drawBody(g, i, i == tgt);

  // rocket: drawn from its real stages; spent stages tumble away when they separate
  PointF rp = toS(sim->s.x, sim->s.y);
  State rl = sim->rel();
  double v = std::hypot(rl.vx, rl.vy);
  Vec2 d = sim->thrustDir;
  if (!sim->burning && v > 1 && sim->phase != Phase::Prelaunch) d = {rl.vx / v, rl.vy / v};
  double ang = screenAngleDeg(d.x, d.y) * PI / 180;
  const double RK = 0.85;
  Look look = rocketLook(sim->stages, sim->cfg.payload, sim->cfg.diameter);
  double nowS = realNow();
  if (sim->stage < lastStage || sim->phase == Phase::Prelaunch) debris.clear();
  else for (int i = lastStage; i < sim->stage; i++)
    debris.push_back({i, nowS, (rand() % 2 ? -1 : 1) * (1 + (rand() % 1000) / 1000.0), (rand() % 1000) / 1000.0 - 0.5});
  lastStage = sim->stage;
  debris.erase(std::remove_if(debris.begin(), debris.end(), [&](const Debris& b) { return nowS - b.t0 >= 1.8; }), debris.end());
  for (const Debris& b : debris) {
    double age = nowS - b.t0;
    Stack S = lookStack(look, b.i, true);
    double back = (S.end / 2 + 4 + age * 26) * RK, side = b.side * age * 18;
    GraphicsState st = g.Save();
    g.TranslateTransform((REAL)(rp.X - std::cos(ang) * back - std::sin(ang) * side), (REAL)(rp.Y - std::sin(ang) * back + std::cos(ang) * side));
    g.RotateTransform((REAL)((ang + b.spin * age * 1.6) * 180 / PI));
    double shrink = RK * (1 - 0.6 * age / 1.8);              // shrinks as it falls away (GDI+ has no global alpha)
    g.ScaleTransform((REAL)shrink, (REAL)shrink);
    g.TranslateTransform((REAL)(-S.end / 2), 0);
    drawRocket(g, look, b.i, false, true);
    g.Restore(st);
  }
  if (sim->phase == Phase::Crashed) drawExplosion(g, rp);
  else {
    GraphicsState st = g.Save();
    g.TranslateTransform(rp.X, rp.Y);
    g.RotateTransform((REAL)(ang * 180 / PI));
    g.ScaleTransform((REAL)RK, (REAL)RK);
    drawRocket(g, look, sim->stage, sim->burning, false);
    g.Restore(st);
  }

  // scale bar
  double want = canvasW * 0.22 / s, pow10 = std::pow(10.0, std::floor(std::log10(want))), nice = pow10;
  for (double k : {1.0, 2.0, 5.0, 10.0}) if (k * pow10 <= want) nice = k * pow10;
  float bw = (float)(nice * s), bx = canvasW - 16 - bw, by = (float)viewH() - 6;
  Pen sp(C(0xdce6fa, 180), 1.5f);
  g.DrawLine(&sp, bx, by, (REAL)(canvasW - 16), by);
  haloText(g, dist(nice), fMapS, C(0xe8eefa), (REAL)(canvasW - 16), by - 20, true);
}

static void drawOverlay(Graphics& g) {
  Elements el = sim->relElements();
  const Body& b = BODIES[sim->ref];
  double alt = el.r - b.R;
  bool flying = sim->phase != Phase::Prelaunch;
  // HUD
  std::wstring head = W(phaseName(sim->phase));
  if (sim->ref != EARTH || sim->phase != Phase::Ascent) head += L" · near " + (sim->ref == MOON ? std::wstring(L"the Moon") : W(b.name));
  (void)flying;
  std::wstring mult = paused ? L"paused" : skipping ? L"skipping" : fmtWarp(autoOn ? autoW : WARPS[wi]);
  std::vector<std::pair<std::wstring, std::wstring>> rows = {{L"Time", W(dateStr(sim->t)) + L"  \u00b7 " + mult},
                                                             {L"Altitude", dist(std::fabs(alt) < 1 ? 0 : alt)},
                                                             {L"Speed", spd(el.v)}, {L"Δv left", spd(sim->dvRemaining())}};
  std::wstring freeLine = viewMode == VIEW_FREE ? L"Free cam: drag to look around" : L"";
  float kw = 0, vw = 0;
  for (auto& r : rows) { kw = std::max(kw, textW(g, r.first, fUI)); vw = std::max(vw, textW(g, r.second, fMono)); }
  float w = std::max({textW(g, head, fBanner), kw + 16 + vw, freeLine.empty() ? 0.0f : textW(g, freeLine, fUI)}) + 26;
  float h = 36 + 22.0f * rows.size() + (freeLine.empty() ? 0 : 22) + 6;
  fillRound(g, RectF(10, 10, w, h), 10, C(0x080b14, 225), C(LINE));
  text(g, head, fBanner, C(ACCENT), 22, 17);
  for (size_t i = 0; i < rows.size(); i++) {
    float y = 41 + 22.0f * i;
    text(g, rows[i].first, fUI, C(DIM), 22, y);
    if (i == 0) {                                          // time, then the speed multiplier in blue
      float right = 10 + w - 13;
      std::wstring m = L"\u00b7 " + mult;
      textRight(g, m, fMono, C(BLUE), right, y);
      textRight(g, W(dateStr(sim->t)), fMono, C(TEXT), right - textW(g, m, fMono) - 6, y);
    } else textRight(g, rows[i].second, fMono, C(TEXT), 10 + w - 13, y);
  }
  if (!freeLine.empty()) text(g, freeLine, fUI, C(BLUE), 22, 41 + 22.0f * rows.size());

  // outcome banner (or a short message, like why a transfer didn't start)
  bool flashing = std::chrono::steady_clock::now() < flashUntil;
  if (flashing || sim->outcome.has) {
    std::wstring t = flashing ? flashMsg : W(sim->outcome.text);
    bool good = !flashing && sim->outcome.good;
    float bwid = std::min(400.0f, canvasW * 0.5f), th = textBox(g, t, fBanner, C(TEXT), 0, 0, bwid - 24, false);
    RectF r(canvasW - bwid - 10, panelHidden ? 60.0f : 10.0f, bwid, th + 20);
    fillRound(g, r, 8, C(0x0a0e18, 230), good ? C(GO) : C(BAD), 2);
    textBox(g, t, fBanner, C(TEXT), r.X + 12, r.Y + 10, bwid - 24);
  }

  // toolbar
  canvasHits.clear();
  if (panelHidden) {
    std::wstring sl = L"\u2039 Show panel";
    float sw = textW(g, sl, fUIb) + 30;
    RectF r(canvasW - sw - 10, 10, sw, 40);
    fillRound(g, r, 12, C(0x080b14, 225), C(0x3a4b70));
    text(g, sl, fUIb, C(TEXT), r.X + 15, r.Y + 10);
    canvasHits.push_back({r, [] { setPanelHidden(false); }});
  }
  float x = 10, y = H_ - 96.0f, bh = 40;
  auto tb = [&](float wid, const std::wstring& label, int style, std::function<void()> fn) {
    wid = std::max(wid, textW(g, label, style ? fUIb : fUI) + 22);   // never squash a label
    RectF r(x, y, wid, bh);
    button(g, r, label, style, true, 8);
    canvasHits.push_back({r, fn});
    x += wid + 4;
  };
  {
    RectF pr(x, y, 44, bh);                                // pause / play: drawn as shapes, since GDI+ fonts can't show the symbols
    tb(44, L"", paused ? 3 : 0, [] { paused = !paused; });
    SolidBrush ink(paused ? C(0x001018) : C(TEXT));
    float cx = pr.X + pr.Width / 2, cy = pr.Y + pr.Height / 2;
    if (paused) {                                          // play triangle
      PointF tri[] = {PointF(cx - 5, cy - 8), PointF(cx + 8, cy), PointF(cx - 5, cy + 8)};
      g.FillPolygon(&ink, tri, 3);
    } else {                                               // two pause bars
      g.FillRectangle(&ink, cx - 7, cy - 8, 5.0f, 16.0f);
      g.FillRectangle(&ink, cx + 2, cy - 8, 5.0f, 16.0f);
    }
  }
  tb(58, L"Auto", autoOn ? 2 : 0, [] { autoOn = !autoOn; if (autoOn) autoW = std::min(autoW, WARPS[wi]); });
  auto leaveAuto = [] {
    if (!autoOn) return false;
    autoOn = false;
    wi = std::max(0, std::min(7, (int)std::lround(std::log10(std::max(1.0, autoW)))));
    return true;
  };
  if (!autoOn) {                                     // Auto picks the speed itself, so its − / + and number hide
    tb(40, L"−", 0, [leaveAuto] { if (!leaveAuto()) wi = std::max(0, wi - 1); skipping = false; });
    RectF lr(x, y, 96, bh);
    fillRound(g, lr, 8, C(0x0a0e18, 220), C(LINE));
    std::wstring wl = skipping ? L"skipping" : fmtWarp(WARPS[wi]);
    text(g, wl, fMono, C(TEXT), lr.X + (lr.Width - textW(g, wl, fMono)) / 2, y + 12);
    x += 100;
    tb(40, L"+", 0, [leaveAuto] { if (!leaveAuto()) wi = std::min(7, wi + 1); });
  }
  tb(110, skipping ? L"Stop skip" : L"Next event \u00bb", skipping ? 3 : 0, [] {
    skipping = !skipping && sim->phase != Phase::Prelaunch && !halted(); paused = false; });
  x += 10;
  tb(124, VIEW_NAMES[viewMode], viewMode == VIEW_FREE ? 2 : 0, [] {
    int next = (viewMode + 1) % NUM_VIEWS;
    if (next == VIEW_FREE) enterFree(); else { viewMode = next; zoomMul = 1; }
  });
  tb(70, L"Zoom +", 0, [] { zoomView(1 / 1.6); });
  tb(70, L"Zoom \u2212", 0, [] { zoomView(1.6); });
  if (viewMode == VIEW_FREE) {                            // rotate buttons (free cam only)
    tb(64, L"Turn L", 0, [] { rotateAt(ROT_STEP, canvasW / 2.0, viewH() / 2.0); });
    tb(64, L"Turn R", 0, [] { rotateAt(-ROT_STEP, canvasW / 2.0, viewH() / 2.0); });
  }
  // compass (free cam, when turned): the needle points to the sim's "up" direction; click it to reset
  if (viewMode == VIEW_FREE && std::fabs(std::sin(cam.freeRot / 2)) > 0.01) {
    float cx = canvasW - 30.0f, cy = (float)viewH() - 52;
    SolidBrush bgc(C(0x0a0e18, 205));
    Pen ring(C(0x8ca0c8, 150), 1);
    g.FillEllipse(&bgc, cx - 16, cy - 16, 32.0f, 32.0f);
    g.DrawEllipse(&ring, cx - 16, cy - 16, 32.0f, 32.0f);
    double a = screenAngleDeg(0, 1) * PI / 180, ca = std::cos(a), sa = std::sin(a);
    auto R = [&](double x, double y) { return PointF((REAL)(cx + x * ca - y * sa), (REAL)(cy + x * sa + y * ca)); };
    PointF tip[] = {R(12, 0), R(0, -4), R(0, 4)}, tail[] = {R(-12, 0), R(0, -4), R(0, 4)};
    SolidBrush tipB(C(ACCENT)), tailB(C(0xdce6fa, 150));
    g.FillPolygon(&tipB, tip, 3);
    g.FillPolygon(&tailB, tail, 3);
    canvasHits.push_back({RectF(cx - 18, cy - 18, 36, 36), [] { cam.freeRot = 0; }});
  }

  // rewind row: hold button + timeline bar
  x = 10; y = H_ - 50.0f;
  bool canRewind = sim->snaps.size() >= 2;
  RectF rb(x, y, 96, bh);
  button(g, rb, L"\u00ab Rewind", rewindHeld ? 3 : 0, canRewind, 8);
  if (canRewind) canvasHits.push_back({rb, nullptr, 2});
  timelineRect = RectF(x + 106, y, canvasW - 20 - 106 - 10, bh);
  fillRound(g, timelineRect, 8, C(0x0a0e18, 220), C(LINE));
  float tx0 = timelineRect.X + 16, tw = timelineRect.Width - 32, ty = y + bh / 2;
  float frac = sim->snaps.size() >= 2 ? (float)sim->snapIndex() / (float)(sim->snaps.size() - 1) : 1.0f;
  Pen track(C(0x3a4a6a), 4), done(C(BLUE), 4);
  track.SetStartCap(LineCapRound); track.SetEndCap(LineCapRound); done.SetStartCap(LineCapRound); done.SetEndCap(LineCapRound);
  g.DrawLine(&track, tx0, ty, tx0 + tw, ty);
  if (canRewind) {
    g.DrawLine(&done, tx0, ty, tx0 + tw * frac, ty);
    SolidBrush knob(C(BLUE));
    g.FillEllipse(&knob, tx0 + tw * frac - 8, ty - 8, 16.0f, 16.0f);
    canvasHits.push_back({timelineRect, nullptr, 3});
  } else {
    text(g, L"Timeline: drag to rewind (after launch)", fSmall, C(DIM), tx0 + 6, ty - 9);
  }
}

// timeline bar: jump to the saved moment under the mouse
static void scrubTo(float x) {
  if (sim->snaps.size() < 2) return;
  float tx0 = timelineRect.X + 16, tw = timelineRect.Width - 32;
  float f = std::max(0.0f, std::min(1.0f, (x - tx0) / tw));
  int i = (int)std::lround(f * (sim->snaps.size() - 1));
  if (i != sim->snapIndex()) { sim->restoreSnapshot(i); panelDirty = true; }
}

// ============================================================
//  The side panel (drawn to its own tall bitmap, then scrolled)
// ============================================================
struct PanelCtx { Graphics& g; float y; float x0; float w; };

static void section(PanelCtx& c, const wchar_t* title) {
  c.y += 10;
  Pen pen(C(LINE), 1);
  c.g.DrawLine(&pen, 0.0f, c.y, (REAL)panelW, c.y);
  c.y += 12;
  text(c.g, title, fTitle, C(TEXT), c.x0, c.y);
  c.y += 34;
}
static void label(PanelCtx& c, const std::wstring& s) { c.y += 4; text(c.g, s, fLbl, C(DIM), c.x0, c.y); c.y += 22; }

// a row of pick buttons that wraps to new lines
static void chips(PanelCtx& c, const std::vector<std::pair<std::wstring, std::wstring>>& items, int selected,
                  std::function<void(int)> pick, bool enabled = true) {
  float x = c.x0, h = 40;
  for (size_t i = 0; i < items.size(); i++) {
    const auto& [main, sub] = items[i];
    bool on = (int)i == selected;
    float wMain = textW(c.g, main, on ? fUIb : fUI), wSub = sub.empty() ? 0 : textW(c.g, sub, fSmall) + 5;
    float wid = wMain + wSub + 28;
    if (x + wid > c.x0 + c.w && x > c.x0) { x = c.x0; c.y += h + 8; }
    RectF r(x, c.y, wid, h);
    Color fill = !enabled ? C(BTN, 110) : on ? C(BLUE) : C(BTN);
    fillRound(c.g, r, h / 2, fill, on ? C(BLUE) : C(LINE));
    Color tc = !enabled ? C(TEXT, 90) : on ? C(0x001018) : C(TEXT);
    text(c.g, main, on ? fUIb : fUI, tc, x + 14, c.y + 9);
    if (!sub.empty()) text(c.g, sub, fSmall, on ? C(0x001018, 210) : C(DIM), x + 14 + wMain + 3, c.y + 10);
    if (enabled) panelHits.push_back({r, [pick, i] { pick((int)i); }});
    x += wid + 8;
  }
  c.y += h + 8;
}

static void eqBox(PanelCtx& c, const std::wstring& title, const std::wstring& formula, const std::wstring& values, const std::wstring& note) {
  float iw = c.w - 26, h = 0;
  h += textBox(c.g, title, fUIb, C(TEXT), 0, 0, iw, false) + 4;
  h += textBox(c.g, formula, fEq, C(TEXT), 0, 0, iw, false) + 6;
  h += textBox(c.g, values, fVal, C(ACCENT), 0, 0, iw, false);
  if (!note.empty()) h += textBox(c.g, note, fSmall, C(DIM), 0, 0, iw, false) + 6;
  fillRound(c.g, RectF(c.x0, c.y, c.w, h + 20), 10, C(FIELD), C(LINE));
  SolidBrush bar(C(ACCENT));
  c.g.FillRectangle(&bar, c.x0 + 1, c.y + 6, 3.0f, h + 8);
  float y = c.y + 10, x = c.x0 + 14;
  y += textBox(c.g, title, fUIb, C(TEXT), x, y, iw) + 4;
  y += textBox(c.g, formula, fEq, C(TEXT), x, y, iw) + 6;
  y += textBox(c.g, values, fVal, C(ACCENT), x, y, iw);
  if (!note.empty()) textBox(c.g, note, fSmall, C(DIM), x, y + 6, iw);
  c.y += h + 30;
}

// ============================================================
//  "i" buttons: what each part of the build actually does
// ============================================================
enum InfoKey { INFO_BOOSTER, INFO_S2, INFO_S3, INFO_ENGINE, INFO_PAYLOAD, INFO_HOH, INFO_MANUAL, INFO_STAGES, INFO_N };
static const wchar_t* INFO_TEXT[INFO_N] = {
    L"The booster is the bottom stage. It does the hardest job: lifting the whole rocket off the ground. A bigger booster has more "
    L"fuel and more power, but it's also heavier. If it can't push harder than the rocket weighs, it sits on the pad burning fuel until it's light enough to lift off, which wastes a lot of fuel.",
    L"Stage 2 takes over once the booster is empty and drops away. The rocket just got a lot lighter, so the same push now goes much "
    L"further. A bigger stage 2 adds more speed, but the booster has to lift it first.",
    L"Stage 3 does the same trick one more time. It's also the stage that flies the rest of the trip: leaving Earth, fixing the path "
    L"along the way, and slowing down to stop at the end. The more fuel it has, the farther you can go.",
    L"This picks the fuel for the top stage. Kerosene is simple and fits in a small tank. Hydrogen is about 30% more efficient, so "
    L"the same amount of fuel takes you farther, but it needs a much bigger tank. The booster always uses kerosene, so this only "
    L"shows up with 2 or 3 stages.",
    L"The payload is what you're sending, like a probe or a crew capsule. Every stage has to carry it the whole way, so the heavier "
    L"it is, the less far you'll get. A crew capsule weighs 20 times more than a probe. That's why only probes reach the far planets.",
    L"This moves you to a higher or lower orbit using as little fuel as possible. The engine fires once to start climbing, you coast "
    L"halfway around the planet, then it fires again at the top so you stay up there. Fun fact: higher orbits are actually slower, "
    L"because gravity is weaker up there.",
    L"Hold a button to fire the engine yourself. Prograde pushes you forward: you speed up, and the other side of your orbit swings "
    L"higher. Retrograde pushes backward: you slow down, and the other side drops lower. That's how you'd come back down. As fuel "
    L"burns off, the rocket gets lighter, so each second of burning pushes a bit harder.",
    L"A rocket is built in pieces called stages, stacked on top of each other. When a stage runs out of fuel, it falls off, so the "
    L"rocket doesn't have to drag an empty tank around. That's the trick that makes space travel possible. One stage can barely reach "
    L"orbit. Two or three can go much farther.",
};
struct PickResult { int level; const wchar_t* text; };   // level: 0 good, 1 so-so, 2 bad
// how the selected mission would go with this build (test flight + Hohmann budget), cached
static PickResult outcomeOf(const Config& c) {
  static std::vector<std::pair<std::string, PickResult>> cache;
  std::string key = std::to_string(c.payload) + "|" + std::to_string(c.diameter) + "|" + std::to_string(c.parkAlt) + "|" + std::to_string(c.target);
  for (auto& s : c.stages) key += "|" + std::to_string(s.dry) + "," + std::to_string(s.fuel) + "," + std::to_string(s.thrust) + "," + std::to_string(s.isp);
  for (auto& e : cache) if (e.first == key) return e.second;
  AscentEstimate asc = estimateAscent(c);
  PickResult r;
  if (!asc.ok) r = {2, L"No orbit"};
  else if (c.target < 0) r = {0, L"Orbit"};
  else {
    MissionPlan pl = missionPlan(c.target, BODIES[EARTH].R + c.parkAlt);
    double base = pl.dep + pl.tcm, left = asc.dvLeft;
    r = left >= base + pl.capCirc ? PickResult{0, L"Orbits it"} : left >= base + pl.capBound ? PickResult{1, L"Captured"}
      : left >= base ? PickResult{1, L"Flyby"} : PickResult{2, L"Falls short"};
  }
  if (cache.size() > 200) cache.clear();
  cache.push_back({key, r});
  return r;
}
// option i of a picker (for the number of stages, option i means i + 1 stages)
static int getOpt(const Build& b, int key) {
  return key == INFO_STAGES ? b.stages - 1 : key == INFO_BOOSTER ? b.booster : key == INFO_S2 ? b.s2 : key == INFO_S3 ? b.s3
       : key == INFO_ENGINE ? b.engine : b.payload;
}
static void setOpt(Build& b, int key, int i) {
  if (key == INFO_STAGES) b.stages = i + 1; else if (key == INFO_BOOSTER) b.booster = i; else if (key == INFO_S2) b.s2 = i;
  else if (key == INFO_S3) b.s3 = i; else if (key == INFO_ENGINE) b.engine = i; else b.payload = i;
}
static void optionName(int key, int i, std::wstring& name, std::wstring& sub) {
  auto tons = [](const Part& p) { return p.fuel > 0 ? num((p.dry + p.fuel) / 1000) + L" t" : std::wstring(); };
  if (key == INFO_STAGES) { name = i == 0 ? L"1 stage" : std::to_wstring(i + 1) + L" stages"; sub = L""; }
  else if (key == INFO_BOOSTER) { name = W(BOOSTERS[i].name); sub = tons(BOOSTERS[i]); }
  else if (key == INFO_S2) { name = W(STAGE2[i].name); sub = tons(STAGE2[i]); }
  else if (key == INFO_S3) { name = W(STAGE3[i].name); sub = tons(STAGE3[i]); }
  else if (key == INFO_ENGINE) { name = W(ENGINES[i].name); sub = L"Isp " + num(ENGINES[i].value); }
  else { name = W(PAYLOADS[i].name); sub = num(PAYLOADS[i].value) + L" kg"; }
}
// ---- the pop-up: drawn over the map, beside the panel, pointing at the "i" that opened it ----
static int popKey = -1, popWas = -1;                 // which pop-up is open (-1 = none)
static float infoBtnY[INFO_N] = {};                  // where each "i" sits in the panel (panel coordinates)
static RectF popRect, popCloseRect;
static const wchar_t* INFO_TITLE[INFO_N] = {L"Booster (stage 1)", L"Stage 2", L"Stage 3", L"Top stage engine", L"Payload",
                                            L"Hohmann transfer", L"Manual burns", L"Number of stages"};
// Δv you'd have in orbit (before launch: from the test flight, cached)
static double dvAvailable() {
  if (sim->phase != Phase::Prelaunch) return sim->dvRemaining();
  static std::string key;
  static double val = 0;
  Config c = currentConfig();
  std::string k = std::to_string(c.payload) + "|" + std::to_string(c.stages.size());
  for (auto& st : c.stages) k += "|" + std::to_string(st.dry) + "," + std::to_string(st.fuel) + "," + std::to_string(st.thrust) + "," + std::to_string(st.isp);
  if (k != key) { AscentEstimate a = estimateAscent(c); key = k; val = a.ok ? a.dvLeft : 0; }
  return val;
}
// the live pop-ups for the in-flight controls (redrawn every frame, so the numbers move while you fly)
static float infoPopFlight(Graphics& g, float X, float Y, float Wd, int key, bool draw) {
  float iw = Wd - 24, x = X + 12, y = Y + 10 + 30;
  std::vector<std::wstring> heads;
  struct Row { std::wstring a, a2, b, b2, c, d; int level; bool on; };
  std::vector<Row> rows;
  std::wstring foot;
  Elements el = sim->relElements();
  if (key == INFO_HOH) {
    bool inOrbit = sim->phase == Phase::Orbit && el.e < 0.05;
    const Body& b = inOrbit ? BODIES[sim->ref] : BODIES[EARTH];
    double r1 = inOrbit ? el.r : BODIES[EARTH].R + sim->cfg.parkAlt, have = dvAvailable();
    heads.push_back(inOrbit ? L"You're orbiting " + dist(r1 - b.R) + L" above " + (&b == &BODIES[MOON] ? std::wstring(L"the Moon") : W(b.name)) + L"."
                            : L"You're not in orbit yet, so this assumes your " + dist(r1 - b.R) + L" starting orbit.");
    heads.push_back(L"Speed budget left: " + spd(have));
    for (int i = 0; i < 4; i++) {
      Hohmann hm = hohmann(b.GM, r1, b.R + HOHMANN_ALTS[i].value * 1000);
      double need = std::fabs(hm.dv1) + std::fabs(hm.dv2);
      bool ok = have >= need;
      rows.push_back({num(HOHMANN_ALTS[i].value) + L" km", i == hohChoice ? L"picked now" : L"", spd(need),
                       L"", dur(hm.tTransfer), ok ? L"Yes" : L"Need " + spd(need - have) + L" more", ok ? 0 : 2, i == hohChoice});
    }
    foot = L"Fuel cost is measured as speed, the same way as your speed budget. Trip time is the coast between the two engine burns. This only works from a roughly round orbit.";
  } else {
    const Body& b = BODIES[sim->ref];
    const Stage& st = sim->stageInfo();
    double m = sim->mass(), a = st.thrust / m;
    bool ok = (sim->phase == Phase::Orbit || sim->phase == Phase::Free) && sim->hasFuel();
    heads.push_back(ok ? L"Ready: hold a button to fire the engine." : !sim->hasFuel() ? L"Out of fuel."
                       : L"These work once you're in orbit or coasting (not during launch or automatic burns).");
    auto kv = [&](const std::wstring& k, const std::wstring& v) { rows.push_back({k, L"", v, L"", L"", L"", -1, false}); };
    kv(L"Speed now (around " + (sim->ref == MOON ? std::wstring(L"the Moon") : W(b.name)) + L")", spd(el.v));
    kv(L"Engine strength (stage " + std::to_wstring(sim->stage + 1) + L")", num(st.thrust / 1000) + L" kN");
    kv(L"Rocket weight now", kgs(m));
    kv(L"Speed gained per second held", L"about " + spd(a));
    kv(L"Speed budget left", spd(sim->dvRemaining()));
    kv(L"Fuel lasts if you keep holding", dur(sim->burnTimeAll()));
    foot = L"Hold a button and watch the weight drop while the speed gained per second goes up.";
  }
  bool table = key == INFO_HOH;
  float rowH = table ? 40.0f : 26.0f;
  float h = 10 + 30 + textBox(g, INFO_TEXT[key], fSmall, C(TEXT), 0, 0, iw, false) + 8;
  for (auto& t : heads) h += textBox(g, t, fLbl, C(DIM), 0, 0, iw, false) + 2;
  h += 6 + (table ? 22 : 0) + rows.size() * rowH + 8 + textBox(g, foot, fLbl, C(DIM), 0, 0, iw, false) + 12;
  if (!draw) return h;

  fillRound(g, RectF(X, Y, Wd, h), 12, C(FIELD), C(0x3a4b70));
  text(g, INFO_TITLE[key], fBanner, C(TEXT), x, Y + 12);
  popCloseRect = RectF(X + Wd - 40, Y + 10, 28, 28);
  fillRound(g, popCloseRect, 14, C(FIELD), C(LINE));
  float xw = textW(g, L"\u00d7", fTitle);
  text(g, L"\u00d7", fTitle, C(DIM), popCloseRect.X + (28 - xw) / 2, popCloseRect.Y + 1);
  y += textBox(g, INFO_TEXT[key], fSmall, C(TEXT), x, y, iw) + 8;
  for (size_t i = 0; i < heads.size(); i++) {
    bool ready = key == INFO_MANUAL && heads[i].rfind(L"Ready", 0) == 0, empty = key == INFO_MANUAL && heads[i] == L"Out of fuel.";
    y += textBox(g, heads[i], fLbl, ready ? C(GO) : empty ? C(BAD) : C(DIM), x, y, iw) + 2;
  }
  y += 6;
  Pen rule(C(LINE), 1);
  float c1 = x + iw * 0.27f, c2 = x + iw * 0.56f, c3 = x + iw * 0.78f;
  if (table) {
    text(g, L"New height", fLbl, C(DIM), x, y); text(g, L"Fuel cost", fLbl, C(DIM), c1, y);
    text(g, L"Trip time", fLbl, C(DIM), c2, y); text(g, L"Enough?", fLbl, C(DIM), c3, y);
    y += 22;
    g.DrawLine(&rule, x, y - 2, x + iw, y - 2);
  }
  for (auto& r : rows) {
    if (r.on) {
      SolidBrush hl(C(BLUE, 32)), edge(C(BLUE));
      g.FillRectangle(&hl, x - 6, y, iw + 8, rowH - 2);
      g.FillRectangle(&edge, x - 6, y, 3.0f, rowH - 2);
    }
    float ty = y + (table ? 3.0f : 4.0f);
    if (table) {
      text(g, r.a, r.on ? fUIb : fSmall, C(TEXT), x, ty);
      if (!r.a2.empty()) text(g, r.a2, fLbl, C(DIM), x, ty + 18);
      text(g, r.b, fVal, C(TEXT), c1, ty);
      text(g, r.b2, fLbl, C(DIM), c1, ty + 18);
      text(g, r.c, fSmall, C(TEXT), c2, ty);
      textBox(g, r.d, fVal, r.level == 0 ? C(GO) : C(BAD), c3, ty, x + iw - c3);
    } else {
      text(g, r.a, fSmall, C(DIM), x, ty);
      textRight(g, r.b, fVal, C(TEXT), x + iw, ty);
    }
    y += rowH;
    g.DrawLine(&rule, x, y - 1, x + iw, y - 1);
  }
  textBox(g, foot, fLbl, C(DIM), x, y + 8, iw);
  return h;
}
// lays out (and, when draw is true, paints) the pop-up for key at X, Y; returns its height
static float infoPop(Graphics& g, float X, float Y, float Wd, int key, bool draw) {
  if (key == INFO_HOH || key == INFO_MANUAL) return infoPopFlight(g, X, Y, Wd, key, draw);
  static const int COUNT[INFO_N] = {4, 4, 3, 2, 4, 0, 0, 3};
  int n = COUNT[key];
  float iw = Wd - 24, x = X + 12;
  std::wstring where = target < 0 ? L"Earth orbit" : target == MOON ? L"the Moon" : W(BODIES[target].name);
  std::wstring note;
  std::wstring head = L"How each option does (trip: " + where + L"):";
  std::wstring foot = L"Speed budget is how much speed the rocket can add using all its fuel (the \u0394v shown elsewhere in the app). "
                      L"Lift-off push above 1\u00d7 means the engines push harder than the rocket weighs, so it lifts off right away; below 1\u00d7, it sits on the pad burning fuel until it's light enough. Trip comes from a quick practice flight.";
  const float rowH = 40, titleH = 30;
  float h = 10 + titleH + textBox(g, INFO_TEXT[key], fSmall, C(TEXT), 0, 0, iw, false) + 8;
  if (!note.empty()) h += textBox(g, note, fSmall, C(WARN), 0, 0, iw, false) + 6;
  h += textBox(g, head, fLbl, C(DIM), 0, 0, iw, false) + 6 + 22 + n * rowH + 8;
  h += textBox(g, foot, fLbl, C(DIM), 0, 0, iw, false) + 12;
  if (!draw) return h;

  fillRound(g, RectF(X, Y, Wd, h), 12, C(FIELD), C(0x3a4b70));
  float y = Y + 10;
  text(g, INFO_TITLE[key], fBanner, C(TEXT), x, y + 2);
  popCloseRect = RectF(X + Wd - 40, y, 28, 28);
  fillRound(g, popCloseRect, 14, C(FIELD), C(LINE));
  float xw = textW(g, L"×", fTitle);
  text(g, L"×", fTitle, C(DIM), popCloseRect.X + (28 - xw) / 2, popCloseRect.Y + 1);
  y += titleH;
  y += textBox(g, INFO_TEXT[key], fSmall, C(TEXT), x, y, iw) + 8;
  if (!note.empty()) y += textBox(g, note, fSmall, C(WARN), x, y, iw) + 6;
  y += textBox(g, head, fLbl, C(DIM), x, y, iw) + 6;
  float cDv = x + iw * 0.29f, cTw = x + iw * 0.53f, cMis = x + iw * 0.77f;
  text(g, L"Option", fLbl, C(DIM), x, y); text(g, L"Speed budget", fLbl, C(DIM), cDv, y);
  text(g, L"Lift-off push", fLbl, C(DIM), cTw, y); text(g, L"Trip", fLbl, C(DIM), cMis, y);
  y += 22;
  Pen rule(C(LINE), 1);
  g.DrawLine(&rule, x, y - 2, x + iw, y - 2);
  Config cur = buildConfig(build, target);
  double curDv = stagedDv(cur);
  for (int i = 0; i < n; i++) {
    Build b = build;
    setOpt(b, key, i);
    Config cfg = buildConfig(b, target);
    double m = cfg.payload;
    for (auto& s : cfg.stages) m += s.dry + s.fuel;
    double dv = stagedDv(cfg), tw = cfg.stages.empty() ? 0 : cfg.stages[0].thrust / (m * G0), d = dv - curDv;
    bool on = getOpt(build, key) == i;
    if (on) {
      SolidBrush hl(C(BLUE, 32)), edge(C(BLUE));
      g.FillRectangle(&hl, x - 6, y, iw + 8, rowH - 2);
      g.FillRectangle(&edge, x - 6, y, 3.0f, rowH - 2);
    }
    std::wstring name, sub;
    optionName(key, i, name, sub);
    float ty = y + 3;
    text(g, name, on ? fUIb : fSmall, C(TEXT), x, ty);
    std::wstring sub2 = on ? (sub.empty() ? L"picked now" : sub + L" · now") : sub;
    if (!sub2.empty()) text(g, sub2, fLbl, C(DIM), x, ty + 18);
    text(g, spd(dv), fVal, C(TEXT), cDv, ty);
    if (!on && std::fabs(d) >= 1) text(g, (d > 0 ? L"+" : L"−") + num(std::fabs(d)), fLbl, d > 0 ? C(GO) : C(BAD), cDv, ty + 18);
    text(g, num(tw, 2) + L"\u00d7", fVal, tw < 1 ? C(BAD) : C(TEXT), cTw, ty);
    if (tw < 1) text(g, L"waits on pad", fLbl, C(BAD), cTw, ty + 18);
    PickResult o = outcomeOf(cfg);
    text(g, o.text, fVal, o.level == 0 ? C(GO) : o.level == 1 ? C(WARN) : C(BAD), cMis, ty);
    y += rowH;
    g.DrawLine(&rule, x, y - 1, x + iw, y - 1);
  }
  textBox(g, foot, fLbl, C(DIM), x, y + 8, iw);
  return h;
}
// draws the open pop-up (if any) over the map, to the left of the panel; closes it if its button scrolled away
static void drawInfoPopOverlay(Graphics& g) {
  if (popKey < 0) return;
  float ay = infoBtnY[popKey] - panelScroll;
  if (ay < 0 || ay > H_) { popKey = -1; panelDirty = true; return; }
  float w = std::min(420.0f, canvasW - 40.0f), x = canvasW - w - 14;
  float h = infoPop(g, x, 0, w, popKey, false);
  float y = std::max(8.0f, std::min(ay - 28, H_ - h - 8));
  popRect = RectF(x, y, w, h);
  infoPop(g, x, y, w, popKey, true);
  // little arrow pointing at the button
  float a = std::max(y + 14, std::min(y + h - 14, ay));
  PointF tri[] = {PointF(x + w - 1, a - 8), PointF(x + w + 9, a), PointF(x + w - 1, a + 8)};
  SolidBrush fb(C(FIELD));
  g.FillPolygon(&fb, tri, 3);
  Pen ol(C(0x3a4b70), 1);
  g.DrawLine(&ol, tri[0], tri[1]);
  g.DrawLine(&ol, tri[1], tri[2]);
}
// a section label with an "i" button after it; tapping the button opens or closes its pop-up
static void labelInfo(PanelCtx& c, const std::wstring& s, int key) {
  c.y += 4;
  text(c.g, s, fLbl, C(DIM), c.x0, c.y);
  float r = 11, cx = c.x0 + textW(c.g, s, fLbl) + 10 + r, cy = c.y + 9;
  bool open = popKey == key;
  infoBtnY[key] = cy;
  SolidBrush fill(open ? C(BLUE) : C(PANEL));
  Pen ring(C(BLUE), 1.5f);
  c.g.FillEllipse(&fill, cx - r, cy - r, 2 * r, 2 * r);
  c.g.DrawEllipse(&ring, cx - r, cy - r, 2 * r, 2 * r);
  static Font fI(L"Georgia", 14, FontStyleBoldItalic, UnitPixel);
  float tw = textW(c.g, L"i", &fI);
  text(c.g, L"i", &fI, open ? C(0x001018) : C(BLUE), cx - tw / 2, cy - 9);
  panelHits.push_back({RectF(cx - r - 6, cy - r - 6, 2 * r + 12, 2 * r + 12), [key] { popKey = popWas == key ? -1 : key; }});
  c.y += 26;
}

static void doLaunch() {
  if (sim->phase != Phase::Prelaunch) sim->reset(currentConfig());   // relaunch: start over (the route re-plans)
  sim->launch(); zoomMul = 1; sinceSnap = 0; lastSnapPhase = Phase::Prelaunch; panelDirty = true;
}
static void doReset() { sim->reset(currentConfig()); skipping = false; updateVerdict(); panelDirty = true; }

static void makeBuffers();
static void setPanelHidden(bool h) {
  panelHidden = h;
  if (h) popKey = -1;
  makeBuffers();                                     // the map grows into the freed space (or shrinks back)
}
static void drawPanel() {
  panelHits.clear();
  for (float& v : infoBtnY) v = -1e9f;                // a pop-up whose button isn't drawn any more (e.g. its stage was removed) closes
  Graphics g(panelDC);
  g.ScaleTransform(ui, ui);
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
  SolidBrush bg(C(PANEL));
  g.FillRectangle(&bg, 0, 0, panelW, PANEL_MAX_H);
  PanelCtx c{g, 40, 16, (float)panelW - 32};

  // ---------- 1. Mission ----------
  section(c, L"Mission");
  label(c, L"Destination");
  static const int DEST_VALUES[] = {-1, MOON, 1, 2, 4, 5, 6, 7, 8};
  std::vector<std::pair<std::wstring, std::wstring>> dest;
  int destSel = 0;
  for (int i = 0; i < 9; i++) {
    dest.push_back({DEST_VALUES[i] < 0 ? L"Earth orbit" : W(BODIES[DEST_VALUES[i]].name), L""});
    if (DEST_VALUES[i] == target) destSel = i;
  }
  chips(c, dest, destSel, [](int i) { target = DEST_VALUES[i]; onBuildChange(); });
  label(c, L"Rocket");
  std::vector<std::pair<std::wstring, std::wstring>> pres;
  int presSel = -1;
  for (int i = 0; i < (int)(sizeof(PRESETS) / sizeof(PRESETS[0])); i++) {
    pres.push_back({W(PRESETS[i].label), L""});
    if (PRESETS[i].build == build) presSel = i;
  }
  chips(c, pres, presSel, [](int i) { build = PRESETS[i].build; onBuildChange(); });

  // prediction box
  {
    float iw = c.w - 24, h = textBox(g, verdict.head, fTitle, C(TEXT), 0, 0, iw, false) + 8;
    auto rowH = [&](size_t i, bool draw, float x, float y) {
      bool last = i + 1 == verdict.rows.size();
      float vw = textW(g, verdict.rows[i].b, last ? fUIb : fMono);
      if (draw) textRight(g, verdict.rows[i].b, last ? fUIb : fMono, C(TEXT), x + iw, y);
      return std::max(22.0f, textBox(g, verdict.rows[i].a, last ? fUIb : fSmall, C(TEXT), x, y, iw - vw - 12, draw)) + 4;
    };
    for (size_t i = 0; i < verdict.rows.size(); i++) h += rowH(i, false, 0, 0);
    if (!verdict.note.empty()) h += textBox(g, verdict.note, fSmall, C(DIM), 0, 0, iw, false) + 6;
    fillRound(g, RectF(c.x0, c.y, c.w, h + 20), 10, C(FIELD), C(LINE));
    float y = c.y + 10, x = c.x0 + 12;
    Color hc = verdict.level == 0 ? C(GO) : verdict.level == 1 ? C(WARN) : C(BAD);
    y += textBox(g, verdict.head, fTitle, hc, x, y, iw) + 8;
    for (size_t i = 0; i < verdict.rows.size(); i++) y += rowH(i, true, x, y);
    if (!verdict.note.empty()) textBox(g, verdict.note, fSmall, C(DIM), x, y + 4, iw);
    c.y += h + 24;
  }
  {
    float bw = (c.w - 10) / 2;
    RectF a(c.x0, c.y, bw, 42), b(c.x0 + bw + 10, c.y, bw, 42);
    button(g, a, sim->phase == Phase::Prelaunch ? L"Launch" : L"Relaunch", 1, true, 8);
    button(g, b, L"Reset", 0, true, 8, fUIb);
    panelHits.push_back({a, doLaunch});
    panelHits.push_back({b, doReset});
    c.y += 50;
  }

  // ---------- 2. Build ----------
  section(c, L"Build the rocket");
  auto tons = [](const Part& p) { return p.fuel > 0 ? num((p.dry + p.fuel) / 1000) + L" t" : std::wstring(); };
  auto partChips = [&](const wchar_t* title, int key, const Part* parts, int n, int sel, std::function<void(int)> f) {
    labelInfo(c, title, key);
    std::vector<std::pair<std::wstring, std::wstring>> v;
    for (int i = 0; i < n; i++) v.push_back({W(parts[i].name), tons(parts[i])});
    chips(c, v, sel, f);
  };
  labelInfo(c, L"Number of stages", INFO_STAGES);
  chips(c, {{L"1 stage", L""}, {L"2 stages", L""}, {L"3 stages", L""}}, build.stages - 1, [](int i) { build.stages = i + 1; onBuildChange(); });
  partChips(L"Booster (stage 1)", INFO_BOOSTER, BOOSTERS, 4, build.booster, [](int i) { build.booster = i; onBuildChange(); });
  // stage 2, stage 3 and the top stage engine only show up once you pick enough stages
  if (build.stages >= 2) partChips(L"Stage 2", INFO_S2, STAGE2, 4, build.s2, [](int i) { build.s2 = i; onBuildChange(); });
  if (build.stages >= 3) partChips(L"Stage 3", INFO_S3, STAGE3, 3, build.s3, [](int i) { build.s3 = i; onBuildChange(); });
  if (build.stages >= 2) {
    labelInfo(c, L"Top stage engine", INFO_ENGINE);
    chips(c, {{L"Kerosene", L"Isp 345"}, {L"Hydrogen", L"Isp 450"}}, build.engine, [](int i) { build.engine = i; onBuildChange(); });
  }
  labelInfo(c, L"Payload", INFO_PAYLOAD);
  std::vector<std::pair<std::wstring, std::wstring>> pay;
  for (auto& p : PAYLOADS) pay.push_back({W(p.name), num(p.value) + L" kg"});
  chips(c, pay, build.payload, [](int i) { build.payload = i; onBuildChange(); });
  // picture of the rocket you built, standing on the pad
  {
    float bh = 190;
    fillRound(g, RectF(c.x0, c.y + 2, c.w, bh), 8, C(FIELD), C(LINE));
    Config cfg = currentConfig();
    if (!cfg.stages.empty()) {
      Look L = rocketLook(cfg.stages, cfg.payload, cfg.diameter);
      Stack S = lookStack(L, 0, false);
      double k = std::min(2.0, (bh - 26) / S.end), half = 0;
      for (auto& p : L.parts) half = std::max(half, p.w / 2 + (p.strap ? p.w * 0.36 : 0));
      half *= k;
      float gx = c.x0 + (float)std::max(34.0, half + 16), gy = c.y + 2 + bh - 10;
      Pen ground(C(0x96a5c8, 90), 1);
      g.DrawLine(&ground, c.x0 + 8, gy + 0.5f, c.x0 + c.w - 8, gy + 0.5f);
      GraphicsState st = g.Save();
      g.TranslateTransform(gx, gy);
      g.RotateTransform(-90);
      g.ScaleTransform((REAL)k, (REAL)k);
      drawRocket(g, L, 0, false, false);
      g.Restore(st);
      // labels, nudged apart so they never overlap
      struct Lbl { double y, hw; std::wstring t; };
      std::vector<Lbl> items;
      for (auto& it : S.out)
        items.push_back({gy - (it.x + it.p->len / 2) * k, it.p->w / 2,
                         L"Stage " + std::to_wstring(it.p->i + 1) + (it.p->hydro ? L" (hydrogen)" : L"") + (it.p->strap ? L" + side boosters" : L"")});
      items.push_back({gy - (S.payX + L.payLen / 2) * k, L.payW / 2, PAY_NAME[L.pay]});
      double prevY = 1e9;
      float lx = gx + (float)half + 14;
      Pen lead(C(0x96a5c8, 115), 1);
      for (auto& it : items) {
        double ty = std::min(it.y, prevY - 17);
        prevY = ty;
        g.DrawLine(&lead, (REAL)(gx + it.hw * k + 2), (REAL)it.y, lx - 4, (REAL)ty);
        text(g, it.t, fLbl, C(0xe8eefa), lx, (REAL)ty - 9);
      }
      text(g, L"About " + std::to_wstring((int)std::lround(S.end / LOOK_PX)) + L" m tall", fLbl, C(DIM), c.x0 + 10, c.y + 9);
    }
    c.y += bh + 12;
  }
  text(g, verdict.buildLine, fUIb, C(TEXT), c.x0, c.y); c.y += 24;
  for (auto& l : verdict.stageLines) { text(g, l, fSmall, C(DIM), c.x0, c.y); c.y += 21; }

  // ---------- 3. In-flight controls ----------
  section(c, L"In-flight controls");
  Elements el = sim->relElements();
  const Body& rb = BODIES[sim->ref];
  labelInfo(c, L"Change altitude (Hohmann transfer)", INFO_HOH);
  std::vector<std::pair<std::wstring, std::wstring>> hv;
  for (auto& h : HOHMANN_ALTS) hv.push_back({W(h.name), L""});
  chips(c, hv, hohChoice, [](int i) { hohChoice = i; });
  bool inOrbit = sim->phase == Phase::Orbit;
  {
    RectF r(c.x0, c.y, c.w, 38);
    button(g, r, L"Transfer", 0, inOrbit, 8, fUIb);
    if (inOrbit) panelHits.push_back({r, [] {
      std::string e = sim->startHohmann(HOHMANN_ALTS[hohChoice].value * 1000);
      if (!e.empty()) { sim->note(e, 2); flashMsg = W(e); flashUntil = std::chrono::steady_clock::now() + std::chrono::seconds(5); }
    }});
    c.y += 44;
  }
  if (inOrbit && el.e < 0.05) {
    Hohmann hm = hohmann(rb.GM, el.r, rb.R + HOHMANN_ALTS[hohChoice].value * 1000);
    c.y += textBox(g, L"Around " + W(rb.name) + L": needs " + spd(std::fabs(hm.dv1) + std::fabs(hm.dv2)) + L", takes " +
                         dur(hm.tTransfer) + L". You have " + spd(sim->dvRemaining()) + L".", fSmall, C(DIM), c.x0, c.y, c.w) + 8;
  } else { text(g, L"Available when in a roughly circular orbit.", fSmall, C(DIM), c.x0, c.y); c.y += 26; }
  labelInfo(c, L"Manual burns (hold the button)", INFO_MANUAL);
  {
    bool ok = (sim->phase == Phase::Orbit || sim->phase == Phase::Free) && sim->hasFuel();
    float bw = (c.w - 10) / 2;
    RectF a(c.x0, c.y, bw, 38), b(c.x0 + bw + 10, c.y, bw, 38);
    button(g, a, L"Prograde (speed up)", holdDir == 1 ? 3 : 0, ok, 8);
    button(g, b, L"Retrograde (slow down)", holdDir == -1 ? 3 : 0, ok, 8);
    if (ok) { panelHits.push_back({a, nullptr, 1}); panelHits.push_back({b, nullptr, -1}); }
    c.y += 46;
  }

  // ---------- Flight data ----------
  section(c, L"Flight data");
  double alt = el.r - rb.R;
  bool flying = sim->phase != Phase::Prelaunch;
  std::vector<VRow> rows = {
      {L"Date", W(dateStr(sim->t))},
      {L"Mission time", flying ? dur(sim->t - sim->tLaunch) : L"–"},
      {L"Nearest big body", W(rb.name)},
      {L"Altitude above " + (&rb == &BODIES[MOON] ? std::wstring(L"the Moon") : W(rb.name)), dist(std::fabs(alt) < 1 ? 0 : alt)},
      {L"Speed relative to " + (&rb == &BODIES[MOON] ? std::wstring(L"the Moon") : W(rb.name)), spd(el.v)},
  };
  if (sim->hasMission) {
    int tg = sim->mission.target;
    rows.push_back({L"Distance to " + (tg == MOON ? std::wstring(L"the Moon") : W(BODIES[tg].name)), dist(std::hypot(sim->s.x - sim->B.px[tg], sim->s.y - sim->B.py[tg]))});
  }
  rows.push_back({L"Stage", std::to_wstring(sim->stage + 1) + L" of " + std::to_wstring(sim->stages.size())});
  rows.push_back({L"Mass (fuel in this stage)", kgs(sim->mass()) + L" (" + kgs(sim->fuelLeft[sim->stage]) + L")"});
  rows.push_back({L"Δv used / left", spd(sim->dvUsed) + L" / " + spd(sim->dvRemaining())});
  rows.push_back({L"Periapsis", flying && el.p > 1000 ? dist(el.rp - rb.R) + (el.rp < rb.R ? L" (below surface!)" : L"") : L"–"});
  rows.push_back({L"Apoapsis", flying && el.p > 1000 ? (el.e < 1 ? dist(el.ra - rb.R) : L"escaping") : L"–"});
  rows.push_back({L"Eccentricity", flying ? num(el.e, 4) : L"–"});
  rows.push_back({L"Orbital period", flying && el.e < 1 ? dur(el.period) : L"–"});
  for (auto& r : rows) {
    text(g, r.a, fSmall, C(DIM), c.x0, c.y + 3);
    textRight(g, r.b, fMono, C(TEXT), c.x0 + c.w, c.y + 3);
    c.y += 27;
    Pen pen(C(0x1f2a40), 1);
    g.DrawLine(&pen, c.x0, c.y - 1, c.x0 + c.w, c.y - 1);
  }

  // ---------- Equations ----------
  section(c, L"Equations, live");
  const Stage& st = sim->stageInfo();
  double m = sim->mass(), ve = st.isp * G0, Ek = 0.5 * m * el.v * el.v, Ep = -rb.GM * m / el.r;
  std::vector<std::pair<double, int>> pulls;
  for (int i = 0; i < NB; i++) {
    double r = std::hypot(sim->s.x - sim->B.px[i], sim->s.y - sim->B.py[i]);
    pulls.push_back({BODIES[i].GM * m / (r * r), i});      // F = G M m / r^2  (GM = G x M)
  }
  std::sort(pulls.begin(), pulls.end(), [](auto& a, auto& b) { return a.first > b.first; });
  eqBox(c, L"NEWTON'S 2ND LAW", L"F = m a",
        L"thrust " + sci(sim->thrust, L"N") + L" ÷ " + kgs(m) + L" = " + num(sim->thrust / m / G0, 2) + L" g" +
            (sim->dragAcc > 0.01 ? L"\nair drag slowing us: " + num(sim->dragAcc / G0, 2) + L" g" : L""),
        L"Same thrust, less mass (fuel burning off) = more acceleration.");
  eqBox(c, L"NEWTON'S 3RD LAW", L"F₁₂ = −F₂₁",
        L"exhaust: " + num(st.thrust / ve) + L" kg/s at v_exh = Isp·g₀ = " + spd(ve),
        L"Gas shoved backward pushes the rocket forward with an equal force.");
  eqBox(c, L"MOMENTUM", L"p = m v", L"p = " + sci(m * el.v, L"kg·m/s") + L" (relative to " + (&rb == &BODIES[MOON] ? std::wstring(L"the Moon") : W(rb.name)) + L")", L"");
  eqBox(c, L"ROCKET EQUATION", L"Δv = Isp · g₀ · ln(Mi / Mf)",
        L"whole rocket: " + spd(sim->dvBudget()) + L", left now: " + spd(sim->dvRemaining()),
        L"Applied stage by stage. Dropping empty tanks is why staging wins.");
  eqBox(c, L"GRAVITY, FROM EVERY BODY AT ONCE", L"F = G M m / r²",
        W(BODIES[pulls[0].second].name) + L": " + sci(pulls[0].first, L"N") + L"\n" + W(BODIES[pulls[1].second].name) + L": " +
            sci(pulls[1].first, L"N") + L"\n" + W(BODIES[pulls[2].second].name) + L": " + sci(pulls[2].first, L"N"),
        L"Sphere of influence r_SOI = a(m/M)^(2/5): inside " + dist(std::isfinite(rb.soi) ? rb.soi : 0) + L" of " + W(rb.name) +
            L", " + W(rb.name) + L" rules the orbit.");
  eqBox(c, L"ENERGY", L"Ek = ½ m v²,   Ep = −G M m / r",
        L"Ek = " + sci(Ek, L"J") + L", Ep = " + sci(Ep, L"J") + L"\nE = " + sci(Ek + Ep, L"J") +
            (Ek + Ep < 0 ? L" (trapped by " + W(rb.name) + L")" : L" (escaping " + W(rb.name) + L")") +
            L"\nescape speed √(2GM/r) = " + spd(std::sqrt(2 * rb.GM / el.r)),
        L"Kinetic energy ≈ " + num(Ek / 5e13, 2) + L" Hiroshimas");
  eqBox(c, L"ANGULAR MOMENTUM", L"L = r × p", L"L = " + sci(m * std::fabs(el.h), L"kg·m²/s"),
        sim->burning ? L"Engine on: thrust changes L." : L"Coasting: gravity pulls straight inward (no torque), so L stays constant.");
  int tg = sim->hasMission ? sim->mission.target : target;
  if (tg > 0) {
    MissionPlan pl = missionPlan(tg, BODIES[EARTH].R + 200e3);
    eqBox(c, L"HOHMANN TRANSFER TO " + W(BODIES[tg].name), std::wstring(L"T = π √(a³ / GM") + (tg == MOON ? L"Earth)" : L"Sun)") + L",  a = (r₁ + r₂)/2",
          L"trip " + dur(pl.T) + L"\ndeparture " + spd(pl.dep) + (pl.vInfDep > 0 ? L" (leaves Earth at v∞ = " + spd(pl.vInfDep) + L")" : L"") +
              L"\narrives at v∞ = " + spd(pl.vInfArr) + L", round orbit needs " + spd(pl.capCirc),
          L"Half an ellipse that touches both orbits: the cheapest path.");
  }

  // ---------- Log ----------
  section(c, L"Mission log");
  size_t start = sim->events.size() > 40 ? sim->events.size() - 40 : 0;
  for (size_t i = start; i < sim->events.size(); i++) {
    const Event& e = sim->events[i];
    Color col = e.kind == 1 ? C(GO) : e.kind == 2 ? C(BAD) : C(TEXT);
    text(g, W(dateStr(e.t)), fLbl, C(DIM), c.x0, c.y);
    c.y += 19;
    c.y += textBox(g, W(e.msg), fUI, col, c.x0, c.y, c.w) + 10;
  }
  panelContentH = std::min((float)PANEL_MAX_H, c.y + 30);
  panelScroll = std::max(0.0f, std::min(panelScroll, panelContentH - H_));
}

// ============================================================
//  Frame: simulate, then draw
// ============================================================
static size_t lastEvents = 0;
static Phase lastPhase = Phase::Prelaunch;

static void update(double real) {
  double done = 0;
  bool flying = sim->phase != Phase::Prelaunch;
  if (rewindHeld && !sim->snaps.empty()) {
    rewindAcc += real;
    while (rewindAcc >= 1 / 12.0) { rewindAcc -= 1 / 12.0; sim->restoreSnapshot(std::max(0, sim->snapIndex() - 1)); panelDirty = true; }
  }
  bool frozen = rewindHeld || scrubbing;
  // save a moment to rewind to: every half second of playback, and whenever the phase changes
  if (flying && !frozen && !paused && sim->snapCursor < 0 && !halted() &&
      (sim->snaps.empty() || sinceSnap >= 0.5 || sim->phase != lastSnapPhase)) {
    sim->saveSnapshot(); sinceSnap = 0; lastSnapPhase = sim->phase;
  }
  sinceSnap += real;
  if (autoOn) autoW = sim->autoWarp();      // steady speed, no ramping
  bool running = !frozen && (!paused || skipping) && sim->phase != Phase::Prelaunch && !halted();
  if (running) {
    double left = skipping ? 1e12 : real * (autoOn ? autoW : WARPS[wi]);
    size_t ev0 = sim->events.size();
    Phase ph0 = sim->phase;
    int sg0 = sim->autoSeg();
    auto t0 = Clock::now();
    bool stop = false;
    while (left > 1e-9 && !stop && Clock::now() - t0 < std::chrono::milliseconds(20)) {
      for (int k = 0; k < 40; k++) {
        double d = sim->step(left);
        left -= d; done += d;
        if (left <= 1e-9 || halted()) { stop = true; break; }
        if (skipping && (sim->events.size() != ev0 || sim->phase != ph0)) { skipping = false; stop = true; break; }
        if (autoOn && (sim->phase != ph0 || sim->autoSeg() != sg0)) { stop = true; break; }   // new stretch: pick its speed next frame
      }
    }
  } else if (skipping) skipping = false;
  if (holdDir && (sim->phase == Phase::Orbit || sim->phase == Phase::Free)) sim->manual = holdDir;
  effWarp = effWarp * 0.9 + (done / real) * 0.1;
  if (sim->events.size() != lastEvents || sim->phase != lastPhase) { lastEvents = sim->events.size(); lastPhase = sim->phase; panelDirty = true; }
}

static void render() {
  if (!backDC) return;
  if (panelHidden) panelHits.clear();
  else if (panelDirty || Clock::now() - lastPanel > std::chrono::milliseconds(150)) {
    drawPanel();
    panelDirty = false;
    lastPanel = Clock::now();
  }
  {
    Graphics g(backDC);
    g.ScaleTransform(ui, ui);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.SetClip(RectF(0, 0, (REAL)canvasW, (REAL)H_));
    drawScene(g);
    drawOverlay(g);
    drawInfoPopOverlay(g);
  }
  if (!panelHidden) {
  BitBlt(backDC, pxCanvasW, 0, pxPanelW, pxH, panelDC, 0, (int)(panelScroll * ui), SRCCOPY);
  {
    Graphics g(backDC);
    g.ScaleTransform(ui, ui);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    // sticky bar at the top of the panel with the Hide panel button
    SolidBrush bar(C(PANEL));
    g.FillRectangle(&bar, (REAL)canvasW, 0.0f, (REAL)panelW, 42.0f);
    std::wstring hl = L"Hide panel \u203a";
    float bw = textW(g, hl, fUIb) + 28;
    hideBtnRect = RectF((REAL)(panelW - 16 - bw), 6, bw, 30);
    RectF onScreen(canvasW + hideBtnRect.X, hideBtnRect.Y, hideBtnRect.Width, hideBtnRect.Height);
    fillRound(g, onScreen, 15, C(FIELD), C(LINE));
    text(g, hl, fUIb, C(DIM), onScreen.X + 14, onScreen.Y + 5);
    Pen pen(C(LINE), 1);
    g.DrawLine(&pen, canvasW, 0, canvasW, H_);
    if (panelContentH > H_) {   // scrollbar
      float th = H_ * (H_ / panelContentH), ty = (H_ - th) * (panelScroll / (panelContentH - H_));
      SolidBrush sb(C(0x3a4a6a, 200));
      g.FillRectangle(&sb, (REAL)(W_ - 6), ty, 4.0f, th);
    }
  }
  }
  HDC hdc = GetDC(hwnd);
  BitBlt(hdc, 0, 0, pxW, pxH, backDC, 0, 0, SRCCOPY);
  ReleaseDC(hwnd, hdc);
}

static void makeBuffers() {
  RECT rc;
  GetClientRect(hwnd, &rc);
  pxW = std::max(640L, rc.right - rc.left);
  pxH = std::max(480L, rc.bottom - rc.top);
  pxPanelW = std::max((int)(380 * ui), std::min((int)(470 * ui), (int)(pxW * 0.36)));
  pxCanvasW = panelHidden ? pxW : pxW - pxPanelW;
  W_ = (int)(pxW / ui); H_ = (int)(pxH / ui); panelW = (int)(pxPanelW / ui); canvasW = (int)(pxCanvasW / ui);
  HDC hdc = GetDC(hwnd);
  if (backDC) { DeleteDC(backDC); DeleteObject(backBmp); }
  if (panelDC) { DeleteDC(panelDC); DeleteObject(panelBmp); }
  backDC = CreateCompatibleDC(hdc);
  backBmp = CreateCompatibleBitmap(hdc, pxW, pxH);
  SelectObject(backDC, backBmp);
  panelDC = CreateCompatibleDC(hdc);
  panelBmp = CreateCompatibleBitmap(hdc, pxPanelW, (int)(PANEL_MAX_H * ui));
  SelectObject(panelDC, panelBmp);
  ReleaseDC(hwnd, hdc);
  panelDirty = true;
}

// ============================================================
//  Windows plumbing
// ============================================================
static bool hitTest(const std::vector<Hit>& hits, float x, float y, const Hit** out) {
  for (auto it = hits.rbegin(); it != hits.rend(); ++it)
    if (x >= it->r.X && x <= it->r.X + it->r.Width && y >= it->r.Y && y <= it->r.Y + it->r.Height) { *out = &*it; return true; }
  return false;
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (!hwnd) hwnd = h;
  switch (msg) {
    case WM_SIZE:
      if (wp != SIZE_MINIMIZED) makeBuffers();
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      BeginPaint(h, &ps);
      EndPaint(h, &ps);
      render();
      return 0;
    }
    case WM_LBUTTONDOWN: {
      float x = GET_X_LPARAM(lp) / ui, y = GET_Y_LPARAM(lp) / ui;   // to logical pixels
      const Hit* hit = nullptr;
      popWas = popKey;
      if (!panelHidden && x >= canvasW && hideBtnRect.Contains(x - canvasW, y)) { setPanelHidden(true); return 0; }
      if (popKey >= 0) {
        if (x < canvasW && popRect.Contains(x, y)) {   // inside the pop-up only the close button does anything
          if (popCloseRect.Contains(x, y)) popKey = -1;
          panelDirty = true;
          return 0;
        }
        // using another control keeps it open (hold a burn and watch the numbers); tapping empty space closes it
        const Hit* tmp = nullptr;
        bool onControl = x < canvasW ? hitTest(canvasHits, x, y, &tmp) : hitTest(panelHits, x - canvasW, y + panelScroll, &tmp);
        if (!onControl) popKey = -1;
      }
      SetCapture(h);
      if (x < canvasW) {
        if (hitTest(canvasHits, x, y, &hit)) {
          if (hit->hold == 2) { rewindHeld = true; rewindAcc = 1; skipping = false; }
          else if (hit->hold == 3) { scrubbing = true; skipping = false; scrubTo(x); }
          else if (hit->click) hit->click();
        } else { dragging = true; dragX = x; dragY = y; dragDist = 0; turningDrag = (wp & MK_SHIFT) != 0; }   // empty space: maybe a free-cam drag
      }
      else if (hitTest(panelHits, x - canvasW, y + panelScroll, &hit)) {
        if (hit->hold) { holdDir = hit->hold; sim->manual = holdDir; }
        else if (hit->click) hit->click();
      }
      panelDirty = true;
      return 0;
    }
    case WM_MOUSEMOVE: {
      float x = GET_X_LPARAM(lp) / ui, y = GET_Y_LPARAM(lp) / ui;
      if (scrubbing) scrubTo(x);
      if (dragging) {
        dragDist += std::hypot(x - dragX, y - dragY);
        if (dragDist > 5) {
          enterFree();
          if (turningDrag) {                              // circle the cursor around the center: the view spins the opposite way
            double cx = canvasW / 2.0, cy = viewH() / 2.0;
            if (std::hypot(dragX - cx, dragY - cy) > 20 && std::hypot(x - cx, y - cy) > 20) {   // ignore the jumpy middle
              double a0 = std::atan2(cy - dragY, dragX - cx), a1 = std::atan2(cy - y, x - cx);
              rotateAt(-(std::fmod(a1 - a0 + 3 * PI, 2 * PI) - PI), cx, cy);
            }
          }
          else panBy(x - dragX, y - dragY);
        }
        dragX = x; dragY = y;
      }
      return 0;
    }
    case WM_RBUTTONDOWN: {                                  // right-drag in the space view: rotate (free cam)
      float x = GET_X_LPARAM(lp) / ui, y = GET_Y_LPARAM(lp) / ui;
      if (x < canvasW) { SetCapture(h); dragging = true; turningDrag = true; dragX = x; dragY = y; dragDist = 0; }
      return 0;
    }
    case WM_RBUTTONUP:
      ReleaseCapture();
      dragging = false; turningDrag = false;
      return 0;
    case WM_LBUTTONUP:
      ReleaseCapture();
      rewindHeld = false; scrubbing = false; dragging = false; turningDrag = false;
      if (holdDir) { holdDir = 0; sim->manual = 0; sim->planGen = nextGen(); panelDirty = true; }   // path changed: re-plan
      return 0;
    case WM_MOUSEWHEEL: {
      POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      ScreenToClient(h, &pt);
      int delta = GET_WHEEL_DELTA_WPARAM(wp);
      if (pt.x >= pxCanvasW) {
        panelScroll = std::max(0.0f, std::min(panelScroll - delta * 0.6f, std::max(0.0f, panelContentH - H_)));
      } else {
        double f = std::exp(-delta * 0.0015);
        if (viewMode == VIEW_FREE) zoomAt(f, pt.x / ui, pt.y / ui); else zoomView(f);
      }
      return 0;
    }
    case WM_KEYDOWN:
      switch (wp) {
        case VK_ESCAPE: popKey = -1; panelDirty = true; break;
        case VK_SPACE: paused = !paused; break;
        case 'A': autoOn = !autoOn; break;
        case 'N': skipping = !skipping && sim->phase != Phase::Prelaunch && !halted(); break;
        case 'L': doLaunch(); break;
        case VK_OEM_PLUS: case VK_ADD: autoOn = false; wi = std::min(7, wi + 1); break;
        case VK_OEM_MINUS: case VK_SUBTRACT: autoOn = false; wi = std::max(0, wi - 1); break;
        case 'P': setPanelHidden(!panelHidden); break;
        case 'V': { int next = (viewMode + 1) % NUM_VIEWS; if (next == VIEW_FREE) enterFree(); else { viewMode = next; zoomMul = 1; } break; }
        case VK_LEFT: enterFree(); panBy(-canvasW * 0.12, 0); break;     // arrow keys pan (free cam)
        case VK_RIGHT: enterFree(); panBy(canvasW * 0.12, 0); break;
        case VK_UP: enterFree(); panBy(0, -viewH() * 0.12); break;
        case VK_DOWN: enterFree(); panBy(0, viewH() * 0.12); break;
        case 'Q': enterFree(); rotateAt(ROT_STEP, canvasW / 2.0, viewH() / 2.0); break;    // Q / E: rotate (free cam)
        case 'E': enterFree(); rotateAt(-ROT_STEP, canvasW / 2.0, viewH() / 2.0); break;
        case 'R': if (sim->snaps.size() >= 2) sim->restoreSnapshot(std::max(0, sim->snapIndex() - 10)); break;   // jump back ~5 s
      }
      return 0;
    case WM_GETMINMAXINFO: {
      auto* mm = (MINMAXINFO*)lp;
      mm->ptMinTrackSize = {(LONG)(900 * ui), (LONG)(600 * ui)};
      return 0;
    }
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProc(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
  SetProcessDPIAware();
  { HDC sdc = GetDC(nullptr); ui = std::max(1.0f, GetDeviceCaps(sdc, LOGPIXELSX) / 96.0f); ReleaseDC(nullptr, sdc); }
  GdiplusStartupInput gsi;
  ULONG_PTR gdiToken;
  GdiplusStartup(&gdiToken, &gsi, nullptr);
  timeBeginPeriod(1);

  // bigger, higher-contrast text (numbers use Segoe UI bold: its digits line up like a table)
  fUI = new Font(L"Segoe UI", 15, FontStyleRegular, UnitPixel);
  fUIb = new Font(L"Segoe UI", 15, FontStyleBold, UnitPixel);
  fSmall = new Font(L"Segoe UI", 14, FontStyleRegular, UnitPixel);
  fMono = new Font(L"Segoe UI", 14.5f, FontStyleBold, UnitPixel);
  fTitle = new Font(L"Segoe UI", 17.5f, FontStyleBold, UnitPixel);
  fEq = new Font(L"Cambria", 18, FontStyleItalic, UnitPixel);
  fBanner = new Font(L"Segoe UI", 15.5f, FontStyleBold, UnitPixel);
  fVal = new Font(L"Segoe UI", 14, FontStyleBold, UnitPixel);
  fLbl = new Font(L"Segoe UI", 13.5f, FontStyleBold, UnitPixel);
  fMap = new Font(L"Segoe UI", 14, FontStyleBold, UnitPixel);
  fMapS = new Font(L"Segoe UI", 13, FontStyleBold, UnitPixel);

  std::mt19937 rng(7);
  std::uniform_real_distribution<float> U(0, 1);
  for (int i = 0; i < 260; i++) stars.push_back({U(rng), U(rng), U(rng)});

  sim = new Sim(currentConfig());
  updateVerdict();

  WNDCLASSW wc{};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = hInst;
  wc.lpszClassName = L"RocketSim";
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
  RegisterClassW(&wc);
  hwnd = CreateWindowW(L"RocketSim", L"Rocket Mission Simulator (AST120)", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                       (int)(1440 * ui), (int)(900 * ui), nullptr, nullptr, hInst, nullptr);
  ShowWindow(hwnd, nShow);
  makeBuffers();

  MSG msg{};
  bool running = true;
  auto last = Clock::now();
  while (running) {
    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) { running = false; break; }
      TranslateMessage(&msg);
      DispatchMessage(&msg);
    }
    if (!running) break;
    auto now = Clock::now();
    double real = std::chrono::duration<double>(now - last).count();
    last = now;
    update(std::max(1e-3, std::min(0.1, real)));
    updateRoute();
    render();
    auto spent = Clock::now() - now;
    if (spent < std::chrono::milliseconds(16)) Sleep((DWORD)(16 - std::chrono::duration_cast<std::chrono::milliseconds>(spent).count()));
  }

  delete sim;
  delete fUI; delete fUIb; delete fSmall; delete fMono; delete fTitle; delete fEq; delete fBanner; delete fVal; delete fLbl; delete fMap; delete fMapS;
  timeEndPeriod(1);
  GdiplusShutdown(gdiToken);
  return 0;
}
