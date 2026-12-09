// ============================================================
//  physics.h : physics engine for the Rocket Mission Simulator (AST120)
//
//  Equations from the board, and where they are used:
//    F = ma, p = mv           -> every time step: a = (sum of forces) / m
//    F12 = -F21               -> thrust = (mass flow) x (exhaust speed)
//    dv = Isp g0 ln(Mi/Mf)    -> fuel use, delta-v budget, burn lengths
//    F = -G M m / r^2         -> gravity from the Sun, all 8 planets and the Moon
//    Ep = -GMm/r, Ek = mv^2/2 -> orbit energy, escape, capture
//    L = r x p                -> orbit shape (angular momentum)
//    Hohmann transfer         -> trips to the Moon and planets
//
//  Model: 2D, all orbits in one plane. Planets and the Moon move on circular
//  Kepler orbits placed where they really are for the current date. The rocket
//  feels the gravity of ALL 10 bodies at once.
// ============================================================
#pragma once
#include <array>
#include <cmath>
#include <memory>
#include <limits>
#include <string>
#include <vector>

namespace phys {

constexpr double PI = 3.14159265358979323846;
constexpr double TWO_PI = 2 * PI;
constexpr double G = 6.674e-11;          // gravitational constant
constexpr double G0 = 9.80665;           // standard gravity (for Isp)
constexpr double DAY = 86400.0;
constexpr double AU = 1.495978707e11;
constexpr double INF = std::numeric_limits<double>::infinity();
constexpr int SUN = 0, EARTH = 3, MOON = 9, NB = 10;
extern const double EARTH_SPIN;          // rad/s, one turn per sidereal day

struct Body {
  const char* name;
  double GM, R, a, L0deg;
  unsigned color;                         // 0xRRGGBB
  double arrAlt;                          // altitude we aim for when arriving
  // filled in by initBodies()
  double n = 0, L0r = 0, soi = 0;
};
extern std::array<Body, NB> BODIES;

struct Bodies { double px[NB], py[NB], vx[NB], vy[NB], ax[NB], ay[NB]; };
void computeBodies(double t, Bodies& B);
int refOf(double x, double y, const Bodies& B);
void bodyPos(int i, double t, double& x, double& y);   // one body's position at time t
double airDensity(double altitudeMeters);

struct Elements {
  double r, v, rv, h, e, ex, ey, energy, a, p, rp, ra, omega, nu, period, tToApo, tToPeri, mu;
};
Elements elements(double x, double y, double vx, double vy, double mu);

struct Hohmann { double dv1, dv2, tTransfer; };
Hohmann hohmann(double mu, double r1, double r2);

struct MissionPlan { double dep, vInfDep, vInfArr, T, capCirc, capBound, tcm, rp; };
MissionPlan missionPlan(int target, double r0);
double nextWindow(int target, double tNow);

double nowJ2000();                        // seconds since 2000-01-01 12:00 UTC
std::string dateStr(double t);            // "YYYY-MM-DD HH:MM"
std::string fmtKm(double meters);
std::string fmtSpeed(double v);
std::string fmtNum(double x, int decimals = 0);

struct Stage { double dry, fuel, thrust, isp; };   // kg, kg, N, s
struct Config {
  double payload = 1500, diameter = 3.5, parkAlt = 200e3;
  int target = -1;                        // -1 = Earth orbit only
  std::vector<Stage> stages;
  bool probe = false;                     // true for the quick pre-launch test flight
};
double stagedDv(const Config& c);

struct Vec2 { double x, y; };
struct State { double x, y, vx, vy; };
struct Event { double t; std::string msg; int kind; };   // kind: 0 info, 1 good, 2 bad
struct TrailPt { double t; int ref; double x, y, X, Y, tx, ty, ex, ey; };   // rel to ref, absolute, target, Earth (same as route points)

enum class Phase { Prelaunch, Ascent, Parking, Depart, Cruise, Tcm, Capture, Trim, Orbit, Free, Hoh1, HohCoast, Hoh2, Crashed, Stuck };
const char* phaseName(Phase p);

struct Mission {
  int target = -1;
  MissionPlan plan{};
  double T = 0, tDep = 0, tArr = 0, minDist = INF;
  std::vector<double> tcmTimes;
  size_t tcmIdx = 0;
  bool entered = false, soiFix = false, reachChecked = false;
  bool trimmed = false, trimBurning = false;          // one extra burn to round off an oval capture
};
struct Burn { double dv = 0, done = 0; Vec2 dir{0, 0}; double stopRa = 0, stopEnergy = 0; bool byRa = false, byEnergy = false; };
struct HohInfo { double r1, r2, dv1, dv2, tTransfer, dvStart, dvMid, dv1Actual, dv2Actual; bool up; int body; };
struct Outcome { bool has = false; std::string text; bool good = false; };

// One saved moment of the flight (for rewind)
struct Snapshot {
  double t; State s; Phase phase; int ref, stage; std::vector<double> fuelLeft;
  double dvUsed; Vec2 thrustDir; double dragAcc, maxAlt, nextIn, prevE; int awSeg; double awWarp;
  bool hasMission; Mission mission; Outcome outcome; Burn burn; bool hasHoh; HohInfo hoh;
  size_t nEvents, trailTotal;
  long planGen;
};
long nextGen();                                 // new id whenever the planned route changes

class Sim {
 public:
  explicit Sim(const Config& cfg);
  void reset(const Config& cfg, double t0 = NAN);
  void launch();
  std::string startHohmann(double targetAlt);
  void note(const std::string& msg, int kind = 0) { log(msg, kind); }   // add a line to the mission log from outside   // returns error text, empty if started
  double step(double dtMax);                    // returns seconds actually simulated
  double autoWarp();                            // recommended time warp right now
  void saveSnapshot();                          // rewind: remember this moment
  void restoreSnapshot(int i);                  // rewind: jump back to saved moment i
  int snapIndex() const { return snapCursor >= 0 ? snapCursor : (int)snaps.size() - 1; }
  void applySnapshot(const Snapshot& sn);
  std::unique_ptr<Sim> ghost() const;           // identical copy of this flight (for route prediction)
  int autoSeg();                                // which stretch of the flight Auto is in

  // rocket equation helpers
  double mass() const;
  const Stage& stageInfo() const { return stages[stage]; }
  bool hasFuel() const;
  double dvRemaining() const;
  double dvBudget() const { return stagedDv(cfg); }
  double burnTimeFor(double dv) const;
  double burnTimeAll() const { return burnTimeFor(dvRemaining()); }

  State rel(int body = -1) const;
  Elements relElements(int body = -1) const;

  // public state (read by the UI)
  Config cfg;
  std::vector<Stage> stages;
  std::vector<double> fuelLeft;
  int stage = 0;
  double t = 0, tLaunch = 0, m0 = 0;
  Phase phase = Phase::Prelaunch;
  int ref = EARTH;
  State s{};
  Bodies B{};
  double dvUsed = 0;
  int manual = 0;                               // +1 prograde, -1 retrograde
  Vec2 thrustDir{0, 1};
  bool burning = false;
  double thrust = 0, dragAcc = 0, maxAlt = 0, nextIn = INF;
  double ascentTime = 600;                      // predicted launch duration (from a test flight)
  bool hasMission = false;
  Mission mission;
  Outcome outcome;
  Burn burn;
  bool hasHoh = false;
  HohInfo hoh{};
  std::vector<Event> events;
  std::vector<TrailPt> trail;
  size_t trailDropped = 0;
  std::vector<Snapshot> snaps;                  // saved moments to rewind to
  int snapCursor = -1;                          // which one we rewound to (-1 = live)
  long planGen = 0;                             // changes whenever the future route changes

 private:
  struct Cmd { bool engine = false; Vec2 dir{0, 0}; double dtCap = INF, dvLeft = INF, next = INF; };
  void placeOnPad();
  void log(const std::string& msg, int kind = 0);
  void finishOutcome(const std::string& text, bool good);
  Cmd guide(const State& rel, const Elements& el);
  double ascentSteer(double r, double h, double vr, double vh, double park, double mu) const;
  double burnRemaining() const;
  void startCruise();
  void courseCorrection(const std::string& label);
  void endCapture(const Elements& el);
  void onNoFuel(const Elements& el);
  void afterStep();
  double prevE = INF;
  int awSeg = -1;                               // which stretch of the flight Auto picked a speed for
  double awWarp = 1;
};

// ---------- route prediction: fly an identical copy ahead in time and record its path ----------
struct RoutePt { double t; int ref; double x, y, X, Y, tx, ty, ex, ey; };   // rel to ref, absolute, target, Earth
struct RouteSeg { int ref, i0, i1; double ta, rmin; };                       // run of points near one body
class RoutePredictor {
 public:
  explicit RoutePredictor(const Sim& sim);
  bool work(double ms);                         // do up to ms milliseconds of work; true when finished
  long gen;
  int target;
  bool done = false;
  std::vector<RoutePt> pts;
  std::vector<RouteSeg> segs;
 private:
  void record(bool force);
  void checkStop();
  std::unique_ptr<Sim> g;
  double tStop = INF;
  long steps = 0;
};

struct AscentEstimate { bool ok; double dvLeft, dvUsed, time; };
AscentEstimate estimateAscent(Config cfg);

}  // namespace phys
