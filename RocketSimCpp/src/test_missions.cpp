// ============================================================
//  test_missions.cpp : flies every preset rocket to every destination
//  with no graphics and prints what happened. Good for checking the physics.
// ============================================================
#include <chrono>
#include <cstdio>

#include "physics.h"
#include "rockets.h"

using namespace phys;

static void fly(const char* rocketName, const Config& cfg) {
  auto c0 = std::chrono::steady_clock::now();
  Sim sim(cfg);
  sim.launch();
  long steps = 0;
  double tEnd = sim.t + 40000 * DAY;
  while (steps++ < 50000000) {
    sim.step(1e6);
    bool busy = sim.phase == Phase::Ascent || sim.phase == Phase::Parking || sim.phase == Phase::Depart ||
                sim.phase == Phase::Tcm || sim.phase == Phase::Capture || sim.phase == Phase::Cruise;
    if ((sim.outcome.has && !busy) || sim.phase == Phase::Crashed || sim.t > tEnd) break;
  }
  double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - c0).count();
  const char* dest = cfg.target < 0 ? "Earth orbit" : BODIES[cfg.target].name;
  std::printf("%-14s -> %-11s  %s  [%s, %.0f ms]\n", rocketName, dest,
              sim.outcome.has ? sim.outcome.text.c_str() : phaseName(sim.phase), dateStr(sim.t).substr(0, 10).c_str(), ms);
}

int main() {
  std::printf("Rocket Mission Simulator: physics test flights\n\n");
  struct Trip { const char* preset; int target; };
  const Trip trips[] = {
      {"small", -1}, {"small", MOON}, {"moon", MOON}, {"moon", 4}, {"heavy", 4}, {"heavy", 2}, {"heavy", 5},
      {"heavy", 6}, {"super", 5}, {"super", 6}, {"super", 7}, {"super", 8}, {"super", 1}, {"ssto", -1},
  };
  for (const Trip& tr : trips) {
    const RocketPreset* p = findPreset(tr.preset);
    Config cfg = buildConfig(p->build, tr.target);
    fly(p->label, cfg);
  }

  // Conservation check: coast in a 1,000 km orbit for 60 days
  std::printf("\nOrbit stability check (60 days at ~1,000 km):\n");
  Config cfg = buildConfig(findPreset("heavy")->build, -1);
  Sim sim(cfg);
  sim.launch();
  while (sim.phase == Phase::Ascent) sim.step(1);
  std::string err = sim.startHohmann(1000e3);
  while (sim.phase != Phase::Orbit) sim.step(10);
  Elements e0 = sim.relElements();
  std::printf("  Hohmann predicted %.1f + %.1f m/s, actually used %.1f + %.1f m/s\n", sim.hoh.dv1, sim.hoh.dv2, sim.hoh.dv1Actual, sim.hoh.dv2Actual);
  double tStart = sim.t;
  while (sim.t < tStart + 60 * DAY) sim.step(1e9);
  Elements e1 = sim.relElements();
  std::printf("  semi-major axis changed by %.1f m, angular momentum by %.2e (fraction)\n", e1.a - e0.a, (e1.h - e0.h) / e0.h);
  return 0;
}
