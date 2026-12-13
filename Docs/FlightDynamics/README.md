# Talon 1400 Flight Dynamics & JSBSim Architecture

## 1. Flight Dynamics Data Inventory (`Confirmed` / `[NEEDS_VERIFICATION]` / `[ASSUMPTION]`)

In strict compliance with SAS Aerospace simulation guidelines (no unverified claims presented as measured flight performance), every parameter is classified into the exact three inventory tiers.

### 1.1 Confirmed Data (Mevcut Veriler)
| Parameter | Value | Source |
|---|---:|---|
| Wingspan ($b$) | `1305 mm` (`1.305 m`) | Flight Dynamics Inventory / SAS spec |
| Wing Area ($S$) | `27.5 dm²` (`0.275 m²`) | Flight Dynamics Inventory / SAS spec |
| Fuselage Length | `830 mm` (`0.830 m`) | Flight Dynamics Inventory & *Ek 3.1.1* |
| Root Chord / MAC ($\bar{c}$) | `240 mm` / `211 mm` | Flight Dynamics Inventory |
| Airfoil | `Eppler E205` | Flight Dynamics Inventory |
| Center of Gravity (CG) | `63 mm` aft of wing LE (`~29.9% MAC`) | Flight Dynamics Inventory |
| Cruise Speed Band | `55–65 km/h` (`15.3–18.1 m/s`) | Flight Dynamics Inventory |
| Wing Loading Envelope | `54–120 g/dm²` (`80.0 g/dm²` at `2200 g`) | Flight Dynamics Inventory |
| Configuration | `V-tail`, rear pusher, catapult launch | Flight Dynamics Inventory |
| Nose Camera | Sony `IMX477`, `4056 × 3040`, `f/2.2` | Flight Dynamics Inventory |

### 1.2 Data Requiring Verification (`[NEEDS_VERIFICATION]` — Doğrulanması Gereken Veriler)
| Parameter | Provisional Value | Notes |
|---|---:|---|
| Takeoff Mass (AUW) | `2200 g` | Previous airframe AUW was `3228 g` |
| Aspect Ratio ($AR$) | `6.3` | Geometric $b^2/S = 6.193$ |
| $C_{L,\max}$ / Stall Angle | `≈ 1.20` / `≈ 15°` (`0.262 rad`) | Modeled in `talon1400.xml` lift polar |
| Stall Speed ($V_s$) | `11.1 m/s` (`40.0 km/h`) | Analytical ISA SL at `2200 g, CLmax=1.2` is `10.33 m/s` (`11.1 m/s` at effective $C_{L,\max}\approx 1.04$ or higher mass) |
| Reference Cruise / Dive Speed | `18.2 m/s` (`65.5 km/h`) / `25–30 m/s` (`90–108 km/h`) | Flight envelope reference |
| Target Maneuver Load Factor | `1.93 g` | Banked turn & pull-up verification reference |
| Propulsion Reference | Bench test `143 g` motor + `APC 13×6.5` (`3350 gf @ 4S 14.8 V`, `9230 RPM`) | Legacy reference: `X3520 KV780`, `3220 g` static thrust |
| Camera FOV | `160°` diag / `118°` horiz / `87°` vert | Optical calibration pending checkerboard measurement |

### 1.3 Missing Data (`[ASSUMPTION]` — Eksik Veriler, replace once CAD/XFLR5/bench/flight-test ID completes)
- **Moments of Inertia `[ASSUMPTION]`:** $I_{xx} = 0.085$, $I_{yy} = 0.068$, $I_{zz} = 0.138$, $I_{xz} = 0.004\text{ kg}\cdot\text{m}^2$ estimated from airframe dimensions and *Ek 3.1.1* layout.
- **Full-Aircraft Aero & Stability Derivatives `[ASSUMPTION]`:** Analytical finite-wing Eppler E205 ($Re \approx 2.3\times 10^5$) + V-tail $C_L, C_D, C_m$ and lateral-directional stability derivatives (`talon1400.xml`).
- **Current Motor, Propeller & Dynamic Thrust Curve `[ASSUMPTION]`:** Static $C_{T0} = 0.0953$, $C_{P0} = 0.0438$ calibrated directly to the provided 4S `APC 13×6.5` bench sheet; dynamic advance-ratio roll-off ($J_0 = 0.68$) is estimated. Confirm whether the active flight airframe uses this exact motor/prop combo.
- **Current Mass Breakdown & Battery `[ASSUMPTION]`:** Leopard Power `10000 mAh 14.8 V 4S 25C` LiPo (~`850 g` modeled in forward bay; combined AUW stays `2200 g`, CG at `63 mm` aft of wing LE).
- **CG Reference Axis Definition `[ASSUMPTION]`:** Structural origin placed at fuselage nose tip (`X` aft, `Y` right, `Z` up), wing LE at `270 mm` → CG/AERORP at `333 mm` (`13.11 in`).
- **Catapult Launch Profile `[ASSUMPTION]`:** `+12°` launch pitch, `2.0 m` rail release height (confirmed), `0.28 s` bungee impulse (`~5.6 G` axial, `~15.6 m/s` release speed).
- **V-Tail Geometry, Control Surface Limits & Servo Dynamics `[ASSUMPTION]`:** Projected tail areas (`0.50 ft²` H / `0.32 ft²` V), `±15°` surface deflection limits, ESC soft-start lag (`c1 = 20`); explicit servo rate/latency model pending bench measurement.

---

## 2. Coordinate Systems & Unit Conversion (`JSBSim NED ↔ Unreal Engine`)

| Quantity | JSBSim World / Body | Unreal Engine (`L_FlightTest` / `BP_Talon1400`) | ROS 2 / Outbound UDP `5506` |
|---|---|---|---|
| World Position | Local NED `(North, East, Down)` in meters (origin `39.9208° N, 32.8541° E` `[ASSUMPTION]`) | Left-handed `(X_UE = North*100, Y_UE = East*100, Z_UE = AltAGL*100)` cm | Strict NED (`z = -AltAGL`) or ENU (`x = East, y = North, z = +AltAGL`) + explicit `alt_agl` |
| Body Axes | FRD: `+X` forward, `+Y` right, `+Z` down | `+X` forward (nose), `+Y` right (starboard), `+Z` up | ROS 2 `base_link` FLU (`+X` fwd, `+Y` left, `+Z` up); `p/q/r`, `u/v/w`, `nx/ny/nz` streamed live |
| Time Source | Deterministic fixed-step `dt = 0.005 s` (`200 Hz`) | Driven via timestamped UDP packet from JSBSim (`100 Hz`) | Outbound `50 Hz` UDP JSON (`sim_time`, `wall_time`, `seq`) |
| Load Factor / IMU | `accelerations/n-pilot-{x,y,z}-norm` (`-1.0` Z in level 1G flight) | Logged as `nz = -n-pilot-z-norm` (`+1.0 G` level), plus `nx, ny` | Synthetic IMU, GNSS, Baro, Pitot, Mag via `Sim/sensor_models.py` (see [`Docs/SensorAndTelemetry/README.md`](../SensorAndTelemetry/README.md)) |

---

## 3. Unreal Engine ↔ ArduPilot SITL Integration Comparison (Task Doc Section 6)

| Criterion | Path A (Recommended): `ArduPlane SITL + Native JSBSim` → `ROS 2 / MAVLink / UDP` → `Unreal Engine 5.7` | Path B: `Unreal Engine + JSBSim Plugin` ↔ `ArduPlane SITL (JSON External Physics Backend)` |
|---|---|---|
| **Physics Engine** | **JSBSim** (`Sim/JSBSim/aircraft/talon1400/talon1400.xml`) — ArduPilot native support (`-f jsbsim:talon1400`) | JSBSim embedded inside UE5 C++ plugin, sending state to ArduPilot JSON backend |
| **Supported Versions** | ArduPilot 4.4–4.6+ (native JSBSim), ROS 2 Humble/Jazzy + MAVROS2 / micro-XRCE-DDS, UE 5.7 (macOS / Linux / Windows) | ArduPilot 4.4–4.6+ JSON SITL, UE 5.7 (requires building/maintaining JSBSim C++ static lib per OS/UE update) |
| **Loop Latency & Determinism** | Physics–Autopilot runs lockstep at `200–400 Hz` (`< 0.5 ms` local IPC); UE5 renders smoothly at `60 Hz` via UDP without destabilizing autopilot PIDs | Physics tied to UE5 game thread or separate thread; frame drops in UE5 can introduce jitter into SITL lockstep (`5–20 ms`) |
| **Headless Batch Testing (KTR)** | Runs 100× faster than real-time headless for Monte Carlo / KTR plots & CI repeatability | Requires launching UE5 or maintaining a separate headless harness |
| **Recommendation** | **Selected architecture.** Same `talon1400.xml` works identically in standalone Python tests now, live UE5 visualization via UDP next, and ArduPlane SITL + ROS 2 in Stage 4. | Viable fallback only if UE5 terrain collision must feed directly back into every physics substep. |

---

## 4. Files & How to Run

- JSBSim aircraft & propulsion assets:
  - `Sim/JSBSim/aircraft/talon1400/talon1400.xml`
  - `Sim/JSBSim/aircraft/talon1400/reset_catapult.xml`
  - `Sim/JSBSim/aircraft/talon1400/reset_cruise.xml`
  - `Sim/JSBSim/engine/talon_electric_4s.xml`
  - `Sim/JSBSim/engine/apc_13x6_5.xml`
- Verification & plotting runner:
  ```bash
  Sim/.venv/bin/python Sim/run_flight_tests.py
  ```
- Generated outputs (`Sim/results/`):
  - `flight_test_summary.json`
  - `catapult_cruise_calm.csv`, `catapult_cruise_crosswind4mps.csv`, `gforce_maneuver.csv`
  - `plot_1_propulsion_validation.png`, `plot_2_catapult_cruise.png`, `plot_3_gforce_maneuver.png`

---

## 5. Live JSBSim → Unreal Engine 5.7 UDP Bridge (`L_FlightTest`)

### Architecture
- **Unreal Receiver (`ATalonFlightBridgeActor`):** Lives in `/Game/Talon1400/L_FlightTest`, binds a non-blocking UDP socket on `127.0.0.1:5505` (draining queued packets every tick so latency stays zero), maps `JSBSim NED (m)` → `UE (cm)` (`X = N*100, Y = E*100, Z = AltAGL*100`) and Euler `(Pitch, Yaw, Roll)` 1:1 to `BP_Talon1400`, animates ailerons/V-tail/propeller, smoothly trails the Chase Camera (`TalonExternalView`), and feeds the live flight HUD (`IAS`, `ALT AGL`, `G-FORCE Nz`, `AOA`, `Pitch/Roll/Heading`, real `RPM`, `THR%`, `PHASE`).
- **Nose Camera (`IMX477`) & Camera Toggle:** `BP_IMX477CameraRig` (`-10°` pitch, `118°` HFOV, `<16%` radial distortion) stays rigidly attached to the nose. Press **`C`** at any moment during flight for a smooth arc transition between **Chase Cam** and **Nose Cam (IMX477)**, **`H`** to toggle HUD, **`R`** to reset.
- **Zero Impact on Existing Maps:** `L_TalonTest` and `L_CameraTest` remain completely unchanged.

### How to Fly Live in Unreal Engine 5.7
1. Open `/Game/Talon1400/L_FlightTest` in Unreal Editor and click **Play (PIE)**. The aircraft sits on the `+12°` catapult launch rail at `2.0 m` AGL (`UDP :5505` standby).
2. In a terminal, start the real-time JSBSim streamer (200 Hz physics → 60 Hz UDP):
   ```bash
   # Live catapult launch -> 50 m climb -> 60 km/h cruise -> 58 deg bank turn -> pull-up
   ./Sim/run_live_flight.sh --loop

   # Live with 4 m/s crosswind
   ./Sim/run_live_flight.sh --wind-mps 4.0

   # Deterministic replay of a verified CSV flight log
   ./Sim/run_live_flight.sh --mode replay --csv Sim/results/catapult_cruise_calm.csv
   ```
