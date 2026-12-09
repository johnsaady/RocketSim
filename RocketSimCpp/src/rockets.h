// ============================================================
//  rockets.h : the pick-a-part rocket catalog and presets
//  Thrust in kN here (converted to newtons in buildConfig).
// ============================================================
#pragma once
#include <algorithm>
#include <cstring>

#include "physics.h"

struct Part { const char* name; double dry, fuel, thrustKN, diameter; };
struct Choice { const char* name; double value; };

// Booster (stage 1): kerosene, Isp 295 s at liftoff
inline const Part BOOSTERS[] = {
    {"Small", 2500, 25000, 450, 1.5}, {"Medium", 12000, 160000, 3300, 3.5},
    {"Large", 15000, 250000, 5000, 4.0}, {"Huge", 30000, 600000, 11000, 6.0}};
inline const Part STAGE2[] = {
    {"Small", 500, 4500, 60, 0}, {"Medium", 3000, 40000, 500, 0}, {"Large", 4000, 60000, 800, 0}, {"Huge", 8000, 120000, 1500, 0}};
inline const Part STAGE3[] = {{"Small", 900, 12000, 90, 0}, {"Medium", 1500, 15000, 110, 0}, {"Large", 2000, 25000, 150, 0}};
inline const Choice ENGINES[] = {{"Kerosene", 345}, {"Hydrogen", 450}};          // Isp of the top stage
inline const Choice PAYLOADS[] = {{"Probe", 500}, {"Satellite", 1500}, {"Lander", 5000}, {"Crew capsule", 10000}};
inline const Choice HOHMANN_ALTS[] = {{"500 km", 500}, {"2,000 km", 2000}, {"10,000 km", 10000}, {"35,786 km (geostationary)", 35786}};
constexpr double BOOSTER_ISP = 295, UPPER_ISP = 345;

// stages = how many stages (1 to 3); the rest are indexes into the tables above.
// Stage 2, stage 3 and the top engine only count once there are enough stages.
struct Build { int stages, booster, s2, s3, engine, payload; };
inline bool operator==(const Build& a, const Build& b) {
  if (a.stages != b.stages || a.booster != b.booster || a.payload != b.payload) return false;
  if (a.stages >= 2 && (a.s2 != b.s2 || a.engine != b.engine)) return false;
  return a.stages < 3 || a.s3 == b.s3;
}

struct RocketPreset { const char* key; const char* label; Build build; };
inline const RocketPreset PRESETS[] = {
    {"small", "Small launcher", {2, 0, 0, 0, 0, 0}},
    {"moon", "Moon rocket", {3, 1, 1, 0, 0, 1}},
    {"heavy", "Heavy", {3, 2, 2, 1, 1, 1}},
    {"super", "Super heavy", {3, 3, 3, 2, 1, 0}},
    {"ssto", "Single stage", {1, 0, 1, 0, 0, 0}},
};
inline const RocketPreset* findPreset(const char* key) {
  for (const auto& p : PRESETS) if (std::strcmp(p.key, key) == 0) return &p;
  return &PRESETS[1];
}

// Turn the picks into exact numbers for the physics engine
inline phys::Config buildConfig(const Build& b, int target) {
  phys::Config c;
  const Part& bo = BOOSTERS[b.booster];
  c.payload = PAYLOADS[b.payload].value;
  c.diameter = bo.diameter;
  c.parkAlt = 200e3;
  c.target = target;
  c.stages.push_back({bo.dry, bo.fuel, bo.thrustKN * 1000, BOOSTER_ISP});
  const Part* ups[2] = {&STAGE2[b.s2], &STAGE3[b.s3]};
  int nUp = std::max(0, std::min(2, b.stages - 1));
  for (int k = 0; k < nUp; k++) {
    const Part* p = ups[k];
    c.stages.push_back({p->dry, p->fuel, p->thrustKN * 1000, k == nUp - 1 ? ENGINES[b.engine].value : UPPER_ISP});
  }
  return c;
}
