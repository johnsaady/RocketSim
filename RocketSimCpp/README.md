# Rocket Mission Simulator: C++ version (AST120)

Build a rocket, pick a destination (Earth orbit, the Moon, or any planet), and launch. The simulator flies the whole mission with real physics. Whether you make it depends on how you built the rocket.

This is a native Windows app written in **C++17**. It uses **Win32** for the window and **GDI+** for anti-aliased drawing. Both come with Windows, so there's nothing extra to install.

## How to run it in Visual Studio
1. Install **Visual Studio 2022** (Community is free) with the **"Desktop development with C++"** workload. That workload includes CMake support.
2. **File > Open > Folder…** and pick the `RocketSimCpp` folder.
3. Wait a few seconds while Visual Studio configures CMake (watch the Output window).
4. In the configuration dropdown at the top, pick **x64 Release (smoothest)**.
5. In the green ▶ dropdown next to it, pick **RocketSim.exe**, then press **F5** (or Ctrl+F5).

To see the automated test flights instead, pick **RocketSimTest.exe** and run it. It flies every preset rocket to every destination and prints the results in about 2 seconds.

## Controls
- **Panel on the right:** tap a destination, pick a rocket (or build your own from parts), then **Launch**. Scroll the panel with the mouse wheel.
- **Toolbar at the bottom:** Pause, **Auto** speed (on by default), − / + for manual speed (they only show when Auto is off; the speed multiplier always shows next to the date and time in the top-left readout), **Next event »** to jump ahead, view mode, and zoom.
- **Auto speed** holds one steady speed per stretch, with no easing: launch (~22 s), leaving Earth (~18 s, slow enough to watch the departure), cruise (~70 s, fast), arrival (~12 s). Every mission finishes in about 2 real minutes, even Neptune.
- **The blue route line** is the whole mission, predicted before launch by flying an identical copy of the rocket ahead in time. It stays fixed in space, ends at a "<planet> on arrival" marker, and re-plans after each burn. The rocket stays within 0.2% of it. The orange trail behind the rocket uses the same point of view, so the two lines always stay joined, even when the view switches to the destination's perspective on arrival.
- **Rewind row:** hold **« Rewind** to run time backward, or drag the **timeline bar** to jump to any earlier moment. Let go and it plays forward again from there, with the same physics.
- **Camera:** Auto view watches the launch up close, keeps the rocket centered through the middle of the trip, then switches to the destination on arrival.
- **Free cam:** drag the space view to look anywhere, and scroll to zoom toward the cursor (arrow keys pan too). Rotate with right-drag or Shift+drag (circle the cursor around the center like a dial, and the view spins the opposite way), Q / E, or the Turn L / Turn R buttons; click the compass that appears to snap back. Dragging in any view switches to Free cam. It stays attached to the nearest planet (or the Sun in deep space) while the rocket flies through. Each part of the path is drawn the way it looks from the body it's near: one smooth arc around the Sun while cruising, clean orbits around a planet. The parts are joined end to end, so even a 31-year trip to Neptune is one smooth line, and the line always runs exactly through the rocket, at any zoom. (Drawing the whole trip as seen from Earth would make it loop once a year, because Earth keeps circling the Sun.) Click the view button until it says "Auto view" to snap back.
- **Mouse wheel over space:** zoom.
- **Transfer** checks your fuel first. If the trip costs more than you have, it shows how much it needs and doesn't start. A crash after a success replaces the success message.
- **Keyboard:** P = hide or show the panel, Space = pause, A = auto speed, + / − = speed, N = next event, V = change view, arrow keys = pan (free cam), Q / E = rotate (free cam), R = jump back ~5 seconds, L = launch.

## Reading the map: Pe and Ap

The two labels on the orbit mark its **lowest** and **highest** points, shown as height above the surface:

- **Pe (periapsis):** the lowest point, where the rocket comes closest to the planet or moon it's circling.
- **Ap (apoapsis):** the highest point, where it swings farthest out.

Most orbits are slightly oval, so the rocket rises and falls between these two points every lap. It's fastest at Pe and slowest at Ap. When the two numbers match, the orbit is round. In a Hohmann transfer, the first burn raises Ap to the new height and the second burn raises Pe to match. If Pe drops below 0 km, the orbit dips underground, which means the rocket is about to crash.

## Files
| File | What it does |
|---|---|
| `src/physics.h`, `src/physics.cpp` | The physics engine: gravity from 10 bodies, thrust, drag, staging, orbits, autopilot, course-correction planner |
| `src/rockets.h` | The rocket parts catalog (booster sizes, stages, engines, payloads) and the presets |
| `src/main.cpp` | The Windows app: drawing, buttons, panels, automatic time warp |
| `src/test_missions.cpp` | Console program that flies every mission and checks orbit stability |
| `CMakeLists.txt`, `CMakePresets.json` | Build setup that Visual Studio reads automatically |

## What gets simulated
- **The Solar System:** the Sun, all 8 planets and the Moon, with real masses, sizes and orbit sizes, placed where they are on today's date. The rocket feels the gravity of **all 10 bodies at once** on every time step.
- **The rocket:** pick the number of stages (1 to 3), then a booster, the sizes of the upper stages, a top-stage engine and a payload. Empty stages drop off.
- **Launch:** Earth's spin gives a free 465 m/s. Air drag uses real air density at each altitude.
- **Missions:** the sim waits for the real launch window, flies a Hohmann transfer, makes small course corrections, and fires a capture burn at the target.

## The physics (from the board)
- **F = ma:** every time step, add up all forces (thrust, drag, gravity from 10 bodies) and divide by the current mass. Uses a 4th-order Runge-Kutta integrator with steps from 0.01 s during burns up to hours in deep space.
- **F₁₂ = −F₂₁:** thrust = (mass of exhaust per second) × (exhaust speed).
- **p = mv:** shown live.
- **Δv = Isp·g₀·ln(Mᵢ/M_f):** applied every step and stage by stage. It sets your Δv budget and how long burns take.
- **F = −GMm/r²:** from every body. Where one body's pull takes over is its sphere of influence, r_SOI = a(m/M)^(2/5).
- **Ek = ½mv², Ep = −GMm/r:** if Ek + Ep < 0 you're trapped, if it's ≥ 0 you escape. The departure burn stops when the energy is exactly right.
- **L = r × p:** constant while coasting. In the test program it held to 4 parts in 100 million over 60 days.
- **Hohmann transfer:** half an ellipse between two orbits. Trip time from Kepler's 3rd law, T = π√(a³/GM).

## Hiding the panel

Press **Hide panel ›** at the top of the side panel (or the **P** key) and the map stretches to fill the whole window. Press **‹ Show panel** in the top right of the map (or **P** again) to bring the panel back.

## The "i" buttons

Building starts with **Number of stages** (1, 2 or 3). The Stage 2 picker only shows up once you pick 2 or more stages, and Stage 3 only with 3. Top stage engine also needs 2 or more, since the booster always burns kerosene.

Every part of the build (number of stages, booster, stage 2, stage 3, top stage engine, payload) has an **i** button next to its name. Tapping it opens a small pop-up beside the button (to the left of the panel on a PC, right under the button on a phone). It explains what that part does in plain, everyday words (no equations, so anyone can follow it) and shows a live table of every option. Tap the map or empty space, press ×, or hit Esc to close it.

- **Speed budget** (the rocket's total Δv) with that option, and how much it goes up or down compared to what's picked now.
- **Lift-off push**: how hard the engines push compared to the rocket's weight. Below 1×, the rocket sits on the pad burning fuel until it's light enough to lift off, which wastes a lot of fuel. With no push at all, it never leaves and the mission ends.
- **Trip**: what would happen on the destination you picked (orbits it, captured, flyby, falls short, or no orbit), from the same quick test flight the prediction box uses.

The web version also has an **i** on "Advanced: exact numbers" that explains each field (dry mass, fuel, thrust, Isp, diameter, parking orbit).

The two in-flight controls have **i** buttons too, and their pop-ups update live while you fly:

- **Hohmann transfer:** your current orbit, the Δv you have, and for each new height the fuel it costs, the trip time, and whether you have enough fuel.
- **Manual burns:** speed, engine strength, the rocket's weight, how much speed one second of holding adds, the speed budget left, and how long the fuel lasts if you keep holding. Pressing other buttons leaves the pop-up open, so you can hold Prograde and watch the numbers change.

## What the rocket looks like

The rocket is drawn from its real stages, so every build looks different:

- **Height:** each tank is as long as its propellant needs (volume = mass / density, spread over the rocket's cross-section). Kerosene + oxygen is about 1030 kg/m³ and hydrogen + oxygen only about 360 kg/m³, so hydrogen stages are much longer for their weight. The builder shows the whole stack standing on the pad with its height in metres.
- **Width:** stage 1 uses the rocket diameter; upper stages keep that width unless they're much lighter, then they narrow with an adapter. Widths are squeezed a little so small rockets stay visible.
- **Engines:** more booster thrust means more engine bells (1, 3, 4 or 5). The XL booster gets two strap-on side boosters.
- **Fuel:** kerosene stages are white with dark bands and burn orange. Hydrogen stages are orange (like foam-insulated tanks) and burn pale blue.
- **Payload:** a gold cone for a probe, a pointed fairing for a satellite, a wide fairing for a lander, and a capsule with an escape tower for a crew.
- **Staging:** when a stage runs dry it separates and tumbles away, and the rocket gets shorter. By the time it reaches the Moon or a planet, only the top stage and payload are left. A crash shows a blast.

## Tested results (from RocketSimTest)
| Rocket | Earth orbit | Moon | Mars | Jupiter | Saturn | Uranus | Neptune |
|---|---|---|---|---|---|---|---|
| Small launcher | Orbit | Falls short | | | | | |
| Moon rocket | Orbit | Orbit | Captured | | | | |
| Heavy | Orbit | Orbit | Orbit | Captured | Falls short (0.4 AU) | | |
| Super heavy | Orbit | Orbit | Orbit | Captured | Captured | Captured | Captured |
| Single stage | Fails | | | | | | |

**Captured** means a long, stretched orbit (not enough fuel to make it round). When a capture comes out only slightly oval and there's fuel left, one more short burn at the low point rounds it off.

## Simplifications
- 2D: all orbits lie in one plane.
- Planets move on perfect circles (real orbits are slightly oval).
- Isp is constant, there are no atmospheres except Earth's, and there's no landing.
