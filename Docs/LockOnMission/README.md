# Airborne Autonomous Lock-On Mission (`L_LockOnTest`)

`/Game/Talon1400/L_LockOnTest` is the dedicated **air-to-air autonomous lock-on mission scene** designed for TEKNOFEST 2026 Savaşan İHA §6.1.1, KTR §4.1 / §8.3, and direct **AI team detector integration**.

- `L_TargetTrackingTest` (stationary-ownship tracking bench), `L_FlightTest`, `L_CameraTest`, `L_TalonTest`, `BP_Talon1400`, `BP_IMX477CameraRig`, and `BP_TargetAircraft` remain **completely untouched**.
- The physical IMX477 nose camera mount angle (**`-10°` pitch, `(42.826, 0, 0) cm`**) is preserved identically.

---

## 1. Architecture & Network Ports

Both our Talon 1400 (`BP_Talon1400`) and the rival aircraft(s) (`BP_TargetAircraft` Crimson Red + optional `BP_TargetAircraft_Blue` Cobalt Blue) fly simultaneous **200 Hz JSBSim 6-DoF** fixed-wing dynamics inside an `850 m × 800 m` competition arena (`N ∈ [-200, 650] m`, `E ∈ [-400, 400] m`, `Alt ∈ [35, 165] m AGL`).

| Channel | Direction | Purpose |
|---|---|---|
| `UDP 5505` | Python JSBSim → Unreal (`ATalonFlightBridgeActor`) | Ownship Talon 1400 6-DoF pose, velocity, surfaces, RPM |
| `UDP 5509` | Python Multi-JSBSim → Unreal (`ATalonLockOnMissionManager`) | Rival 1 (Red) & Rival 2 (Blue) 6-DoF poses & surface animation |
| `TCP 5510` | Unreal (`ATalonCameraStreamActor`) → Vision / AI | **Raw** IMX477 `1280×960` JPEG stream (`25 FPS`, zero HUD/overlay pollution) |
| `UDP 5506` | Unreal → ROS 2 / Receiver | Ownship 6-DoF telemetry JSON (`50 Hz`) |
| `UDP 5507` | Unreal → Judge / AI Dataset Logger | Synchronized Ground-Truth `HH` projections (`source: "ground_truth_oracle"`) |
| `UDP 5508` | Detector / Mission Runner → Unreal HUD & Judge | Live Detector `AH` bounding box, FSM state, server clock & lock status |
| `UDP 5512` | External AI Node → Mission Runner (`--detector external`) | Drop-in port for AI team YOLO / RT-DETR / OpenCV detections |

---

## 2. How to Run

### Step 1: Open in Unreal Editor
1. Open `/Game/Talon1400/L_LockOnTest` in Unreal Engine 5.7 and press **Play (PIE)**.
2. Our aircraft starts cleanly airborne at **`100 m AGL`** with Rival 1 in airborne standby formation ahead of the `-10°` nose camera.

### Step 2: Launch Live Dual-Aircraft 6-DoF Lock-On Mission
**macOS:**
```zsh
# Live vision-driven 6-DoF lock-on (TCP 5510 raw IMX477 -> KTR 4.1 CV + adaptive 3x3 tiled search -> PID -> JSBSim)
./Sim/run_lockon_mission.sh

# Selectable SAHI-style adaptive tiled search grid when target is distant/lost (off | 2x2 | 3x3 | 4x3)
./Sim/run_lockon_mission.sh --tile-grid 4x3 --tiles-per-frame 2

# Dual-rival competition test (lock Rival 1 Red -> switch -> lock Rival 2 Blue)
./Sim/run_lockon_mission.sh --scenario dual_rival_swap --rivals 2 --duration 90

# Evasive weaving rival + 4 m/s crosswind + competition annotated video recording
./Sim/run_lockon_mission.sh --scenario evasive_weave --wind-mps 4.0 --record-video

# Racetrack patrol / altitude change / manual-mode rule verification
./Sim/run_lockon_mission.sh --scenario racetrack_patrol
./Sim/run_lockon_mission.sh --scenario altitude_change
./Sim/run_lockon_mission.sh --scenario manual_mode_rule
```

**Windows:**
```bat
Sim\run_lockon_mission.bat
Sim\run_lockon_mission.bat --scenario dual_rival_swap --rivals 2 --duration 90
```

### Keyboard Shortcuts in PIE (`L_LockOnTest`)
- **`C`**: Cycle 4 tactical cameras — `IMX477 Nose` → `Ownship Chase` → `Air-to-Air Tactical` → `Rival Wingman`
- **`TAB`**: Open / close the collapsible **Tools Drawer** (JSBSim start/stop, SAHI tiled search `OFF / 2×2 / 3×3 / 4×3`, Rival 2, overlays, 4K raw capture)
- **`H`**: Toggle the minimalist broadcast OSD
- **`T`**: Toggle `AV` hit zone + Detector `AH` reticle + adaptive scan grid + top-right millisecond server clock
- **`G`**: Toggle Ground-Truth `HH` verification corner brackets (OFF by default; enable to compare Detector `AH` vs GT `HH` live)
- **`F`**: Toggle 3D flight trails (external cameras only; never pollutes IMX477 nose feed)
- **`2`**: Show/hide Rival 2 (Cobalt Blue + Yellow) in standby preview
- **`SPACE`**: Pause / resume standby airborne preview | **`R`**: Reset flight

---

## 3. AI Team Integration Guide (YOLO / RT-DETR / OpenCV)

The AI team can plug any external detector directly into the live closed-loop flight without modifying Unreal or JSBSim:

1. Read raw IMX477 frames from **`TCP <UNREAL_IP>:5510`** (28-byte `"TJPG"` header + raw JPEG, see `Sim/receive_from_unreal.py`).
2. Start the mission runner in external detector mode:
   ```zsh
   ./Sim/run_lockon_mission.sh --detector external --external-det-port 5512 --rivals 2
   ```
3. For each processed frame, send one compact UDP JSON packet to **`127.0.0.1:5512`**:
   ```json
   {
     "detector_source": "yolov8n_uav",
     "target_id": "rival_1",
     "detected": true,
     "confidence": 0.91,
     "latency_ms": 12.4,
     "ah_box_uv": [0.46, 0.44, 0.54, 0.52],
     "scan_mode": "TILE_3X3",
     "scan_grid": [3, 3],
     "scan_tile_idx": 4,
     "scan_tile_count": 9,
     "scan_tile_uv": [0.30, 0.30, 0.70, 0.70]
   }
   ```
   - `ah_box_uv` is normalized `[u_min, v_min, u_max, v_max]` in `[0..1]`.
   - `scan_mode`, `scan_grid`, `scan_tile_idx`, `scan_tile_count`, and `scan_tile_uv` are optional; when supplied during `detected: false`, Unreal displays the subtle active SAHI scan tile on the nose-cam OSD.
   - The runner immediately steers JSBSim via KTR §4.1 PID controllers, displays your `AH` box in Unreal (`#FF0000` red during lock-on), and audits your detector honestly against Ground-Truth `HH` (`UDP 5507`) for **coverage (`>= 90%`)**, **IoU**, **center offset (`<= w_HH/2, h_HH/2`)**, **size (`>= 5%` rule / `>= 6%` recommended)**, and **4.0 s continuous lock**!
4. Need labeled 4K training data? Click **Capture 4K Raw + YOLO Label** in the HUD to export raw `4056×3040` IMX477 PNG + multi-target YOLO `.txt` labels to `Saved/LockOnMissionLogs/snapshots/`.

---

## 4. KTR §8.3 Charts & Automated Verification

```zsh
# Generate 6-panel KTR 8.3 engineering chart from latest mission log
Sim/.venv/bin/python Sim/tools/analyze_lockon_log.py --latest

# Run full automated verification suite (Judge rules + real UE5 CV + headless Multi-JSBSim + KTR chart)
Sim/.venv/bin/python Sim/test_lockon_mission.py
```

---

## 5. Fidelity Boundaries (No Unverified Claims)

- **Physics**: Ownship and rivals both run `Sim/JSBSim/aircraft/talon1400/talon1400.xml`, whose inertia/aero derivatives remain tagged `[ASSUMPTION]` until flight-test identification (see `Docs/FlightDynamics/README.md`).
- **Detector Separation**: `vision` (real pixel CV on `TCP 5510`), `external` (AI team `UDP 5512`), and `oracle_baseline` (privileged ground-truth baseline used in `--headless` tests) are explicitly tagged in every CSV, JSON, HUD, and chart title and are **never** conflated.
- **1 Hz Server Telemetry**: During `SEARCH`, ownship intercepts using 1 Hz rival position packets matching TEKNOFEST 2026 §6.1.3; once visually acquired (`DETECT → TRACK → LOCK_CANDIDATE`), steering is driven from image-plane errors `(ex, ey, size)`.
- **Visual Detector Input**: The built-in `vision` detector receives pixel frames and target identity selection only. Ground-truth image projections are reserved for the independent judge audit and are not supplied as detector location hints.
- **Packet Timing Boundary**: The local runner forms lock packets synchronously. Its `packet_delay_ms` reports local simulation scheduling overrun only; it does not verify network delivery or an external judge/server response deadline.
