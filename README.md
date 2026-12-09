# Rocket Mission Simulator (AST120)

Build a rocket, pick a destination (Earth orbit, the Moon, or any planet), and launch. The simulator flies the whole mission with real physics. Whether you make it depends entirely on how you built the rocket.

## How to run it
- **Online (any device, including an iPad):** https://johnsaady.github.io/RocketSim/ (hosted free on GitHub Pages from https://github.com/johnsaady/RocketSim). On an iPad, open it in Safari, tap Share, then Add to Home Screen to get an app icon.
- **Easiest:** double-click `index.html`. It opens in any browser.
- **Visual Studio:** File > Open > Folder, pick `RocketSim`, then right-click `index.html` > View in Browser.
- **VS Code:** open the folder, install the "Live Server" extension, right-click `index.html` > Open with Live Server.

Time speed is **Auto** by default, and every mission finishes in about **2 real minutes** (always under 2.5). Auto never eases or ramps. It holds one steady speed for each stretch of the flight: **launch** (about 22 s), **leaving Earth** (parking orbit, departure burn and the first 6 hours of climbing away, about 18 s, slow enough to watch), **cruise** (the long middle, fast, about 70 s), and **arrival** (the last 12 hours plus the capture burn, about 12 s). Course corrections and capture burns still happen at exactly the right moment at any speed. Press **+ / −** to take manual control (1× to 10,000,000×), tap **Auto** to hand it back (while Auto is on, − / + hide; the speed multiplier always shows next to the date and time in the top-left readout), or use **Next event »** to jump straight to the next milestone.

**The blue route line:** the sim knows the whole route before you launch. The physics is deterministic, so it secretly flies an identical copy of your rocket all the way to the end (every burn and course correction included) and draws that path. The line stays put: around Earth while you're near Earth, fixed to the Sun in deep space, and ending at a **"Mars on arrival"** (or Moon, etc.) marker where the rocket will meet the planet. Before a planet launch it also shows **"Earth at launch"**, since the sim jumps ahead to the launch window. The route re-plans itself only when the path changes: after each burn, after a manual burn, when entering the destination's sphere of influence, or when you change the rocket. In tests the rocket never strays more than 0.2% from the line. The orange trail (where you've been) is drawn from the same point of view as the route, so near the destination, when the view switches to that body's perspective, both lines switch together and stay joined. (Seen from the Moon, a rocket arriving from Earth seems to fall in from a totally different direction, because the Moon itself is moving 1 km/s around Earth.)

**Camera:** in Auto view, the camera watches the launch up close, then keeps the rocket centered through the middle of the trip (zoomed out enough to show where it's headed), and switches to the destination when you arrive. You can also pick "Follow rocket", "Rocket close-up", "Nearby body" or "Solar System" yourself.

**Free cam:** drag the view (one finger on a phone) to look anywhere, and scroll or pinch to zoom toward the cursor. Arrow keys pan on a computer. **Rotate** by twisting two fingers on a phone, or on a computer with right-drag or Shift+drag (circle the cursor around the center like a dial, and the view spins the opposite way), the Q / E keys or the ↺ ↻ buttons on a computer. A small compass appears when the view is turned; tap it to snap back. Dragging in any view switches to Free cam automatically. The camera attaches to the nearest planet (or the Sun in deep space) and stays put while the rocket flies through the view. In Free cam, each part of the path is drawn the way it looks from the body it's near: one smooth arc around the Sun while cruising, clean orbits around a planet. The parts are joined end to end, so even a 31-year trip to Neptune is one smooth line, and the line always runs exactly through the rocket, at any zoom. (Drawing the whole trip as seen from Earth would make it loop once a year, because Earth keeps circling the Sun.) Pick "Auto view" to snap back.

**Rewind:** hold **« Rewind** to run time backward, or drag the **timeline** to jump to any earlier moment. The sim saves a snapshot every half second of playback and at every event. When you let go, it plays forward again from there with the same physics, so the replay ends exactly the same way unless you change something (like a manual burn).

## Reading the map: Pe and Ap

The two labels on the orbit mark its **lowest** and **highest** points, shown as height above the surface:

- **Pe (periapsis):** the lowest point, where the rocket comes closest to the planet or moon it's circling.
- **Ap (apoapsis):** the highest point, where it swings farthest out.

Most orbits are slightly oval, so the rocket rises and falls between these two points every lap. It's fastest at Pe and slowest at Ap. When the two numbers match, the orbit is round. In a Hohmann transfer, the first burn raises Ap to the new height and the second burn raises Pe to match. If Pe drops below 0 km, the orbit dips underground, which means the rocket is about to crash.

## Files
| File | What it does |
|---|---|
| `physics.js` | Physics engine: gravity from 10 bodies, thrust, drag, staging, orbits, autopilot, course-correction planner |
| `app.js` | Controls, drawing, the live equation panel |
| `index.html` / `styles.css` | Page layout and look |

## What gets simulated

**The Solar System.** The Sun, all 8 planets and the Moon, with their real masses, sizes and orbit sizes. Their positions match the real sky for today's date. The rocket feels the gravity of **all 10 bodies at once**, every time step.

**The rocket.** Build it by tapping parts: the number of stages (1 to 3), a booster (Small to Huge), stage 2 and stage 3 sizes (each appears once you pick enough stages), a top-stage engine (kerosene, Isp 345, or hydrogen, Isp 450), and a payload (probe, satellite, lander or crew capsule). Each part has fixed real-world-style numbers for mass, fuel and thrust. Exact numbers can still be edited under "Advanced". When a stage runs dry, it's dropped and the next one lights.

**Launch.** Earth spins (a free 465 m/s eastward), and the atmosphere causes drag using real air density at each altitude (US Standard Atmosphere). The autopilot flies a gravity turn and then steers into orbit.

## The physics (from the board)

**Newton's 2nd law, F = ma.** Every time step, the computer adds up every force on the rocket (thrust, drag, and gravity from all 10 bodies) and divides by the rocket's current mass. That gives the acceleration, which updates the velocity and position. The integrator is 4th-order Runge-Kutta, with steps from 0.01 s during burns to hours during interplanetary cruise.

**Newton's 3rd law, F₁₂ = −F₂₁.** Thrust comes from throwing exhaust backward: thrust = (mass flow) × v_exh. That sets how fast each stage burns its fuel.

**Momentum, p = mv.** Shown live, relative to the nearest body.

**Rocket equation, Δv = Isp·g₀·ln(Mᵢ/M_f).** Used every single time step to track speed gained and fuel burned. Added up stage by stage, it gives your rocket's total Δv. The pre-launch prediction compares this budget to what the mission needs. Dropping empty stages makes Mᵢ/M_f bigger for the next stage, which is why staging works. The single-stage design can't even reach orbit.

**Gravity, F = −GMm/r².** Applied from every body. The panel shows the three strongest pulls. Close to Earth, Earth wins. Halfway to Mars, the Sun wins. Where one body takes over is called its **sphere of influence**, r_SOI = a·(m/M)^(2/5).

**Energy, Ek = ½mv² and Ep = −GMm/r.** If Ek + Ep < 0, you're trapped by that body. If it's ≥ 0, you escape. Setting it to zero gives escape speed, v = √(2GM/r). The departure burn stops when the orbit's energy reaches the right value. That way, speed lost to gravity during a long burn gets made up automatically.

**Angular momentum, L = r × p.** While coasting, gravity pulls straight toward the planet, so there's no torque and L stays constant. In a 60-day test orbit it held steady to 2 parts in 10 million (the tiny change comes from the Sun and Moon tugging on it).

**Hohmann transfer.** The cheapest path between two circular orbits is half an ellipse that touches both. The trip time comes from Kepler's 3rd law, T = π√(a³/GM). That's why Mars takes 259 days and Neptune takes 31 years. Planets only line up for this every so often, so the sim waits for the next **launch window**. For Mars that's every ~26 months.

## How a mission flies
1. **Launch** to a parking orbit (200 km unless you change it under Advanced, anywhere from 150 to 1,000 km).
2. **Departure burn** at the exact point in the orbit that sends you the right direction.
3. **Course corrections.** Small errors grow over millions of km, so the computer predicts where you'll end up by simulating ahead. It then uses Newton's method to find the small push that fixes your aim. Real missions do the same thing. These are usually 1 to 50 m/s.
4. **Capture burn.** At the closest point to your target, fire backward to get captured. If the orbit comes out oval and there's fuel left, one more short burn at the low point rounds it off.

**Possible results:** a round orbit, captured into a stretched orbit, a flyby (couldn't slow down), or a miss (fell short, missed, or never reached orbit). If you crash after a success, the crash replaces the success message.

**Transfer** (changing your orbit height once you're up) checks your fuel first. If the trip costs more than you have, it tells you how much it needs and doesn't start.

## Hiding the panel

On a PC, press **Hide panel ›** at the top of the side panel (or the **P** key) and the map stretches to fill the whole window. Press **☰ Mission** in the top right of the map (or **P** again) to bring the panel back. **Space** pauses and resumes.

## On a phone

The map fills the whole screen. Tap **☰ Mission** in the top right to slide out the panel with the mission, the rocket builder, the in-flight controls, flight data, equations and the log. Tap outside it, the ×, or **☰ Mission** again to put it away. Pressing **Launch** or **Transfer** closes it automatically so you can watch. A phone turned sideways gets this same layout.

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

## Tested results
| Rocket | Earth orbit | Moon | Mars | Jupiter | Saturn | Uranus | Neptune |
|---|---|---|---|---|---|---|---|
| Small launcher | Orbit | Falls short | | | | | |
| Moon rocket | Orbit | Orbit | Captured | | | | |
| Heavy | Orbit | Orbit | Orbit | Captured | Falls short (0.4 AU) | | Fails |
| Super heavy | Orbit | Orbit | Orbit | Captured | Captured | Captured | Captured |
| Single stage | Fails | | | | | | |

Mercury is the hardest target. Even the super heavy only gets a flyby, because falling toward the Sun makes you arrive far too fast to stop.

## Simplifications (worth mentioning in the presentation)
- 2D: all orbits lie in one plane. Real orbits are tilted a few degrees.
- Planets move on perfect circles. Real orbits are slightly oval, so real launch windows and Δv differ a little.
- Isp is constant (real engines are a bit weaker at sea level).
- No atmospheres except Earth's, and no landing.

Constants: G = 6.674×10⁻¹¹ N·m²/kg², GM_Sun = 1.327×10²⁰ m³/s², GM_Earth = 3.986×10¹⁴ m³/s², R_Earth = 6,371 km, g₀ = 9.81 m/s².
