# IMX477 Nose Camera Test (`L_CameraTest`)

## Assets and level

- Test level: `/Game/Talon1400/L_CameraTest` (`Content/Talon1400/L_CameraTest.umap`).
- Reusable camera rig: `/Game/Talon1400/BP_IMX477CameraRig`.
- Lens distortion post-process shader:
  - Master material: `/Game/Talon1400/Materials/M_IMX477_LensDistortion` (`BL_SCENE_COLOR_BEFORE_DOF`)
  - Editable instance: `/Game/Talon1400/Materials/MI_IMX477_LensDistortion`
- Preview render target: `/Game/Talon1400/RT_IMX477_Preview`, `640 × 480` RGBA8.
- Full-resolution render target: `/Game/Talon1400/RT_IMX477_FullResolution`, `4056 × 3040` RGBA8 (`12.33 MP`).
- Aircraft: existing `/Game/Talon1400/BP_Talon1400` Blueprint (14 separate Static Mesh components and materials preserved).
- Canonical lit aircraft test level: `/Game/Talon1400/L_TalonTest` (promoted from `L_TalonTest_Lit`; old unlit level removed).

`L_CameraTest` contains the Talon 1400 at the world origin `(0, 0, 0)` facing `+X`, the attached IMX477 nose camera rig, a `20000 × 20000` clean neutral light grey ground plane (`MI_CameraRange_GroundGrid`, `#C2C8D0`, `Roughness = 0.94`, with soft analytic anti-aliased `2 m` / `10 m` reference grid lines that fade smoothly into the distance) at `Z = -100 cm`, clear overhead non-diagonal daylight (`DirectionalLight` at `pitch = -62°, yaw = 0°`, `intensity = 7.4`, 4 tuned shadow cascades over `60 m`, clear `SkyAtmosphere` with reduced Mie haze `0.0020`, real-time `SkyLight` at `intensity = 1.25`, low-density `ExponentialHeightFog` `0.00075` starting at `85 m` for a subtle pale-blue horizon gradient, unbound `PostProcessVolume` with balanced exposure `+0.55`, `BloomIntensity = 0.08`, and Lumen GI/Reflections/AO/MotionBlur disabled), refined `10–14 cm` non-shadow-casting 5 m ground range ticks and `12 m` lane edges, and three identical `2 m × 2 m` balanced off-white (`#E4E8EE`) and Talon-orange (`#F26A1B`) `4 × 4` checkerboard targets at `5 m`, `15 m`, and `30 m` slant range from the camera optical origin.

## Component layout, coordinate axes, and mounting

- Coordinate convention: Unreal centimeters — **`+X` forward (nose)**, **`+Y` right (lateral)**, **`+Z` up**.
- Mount pose relative to `Talon 1400`:
  - Position: **`(42.826, 0, 0) cm`** — **`[ASSUMPTION]`** (`0.5 cm` ahead of the imported `Fuselage` mesh `+X` bound; to be replaced once physical ruler measurements are completed).
  - Orientation: **`Roll = 0°, Pitch = -10°, Yaw = 0°`** (10° nose-down) — **`[ASSUMPTION]`** (from provisional side-view schematic until physical mounting angle is measured).
- Attachment chain: `Talon 1400` → `IMX477 Nose Camera Rig` (`BP_IMX477CameraRig`) → `IMX477 Active Player Camera` (`CineCameraActor`).
- Inside `BP_IMX477CameraRig`, both `IMX477_ViewCamera` (upgraded to `CineCameraComponent` with identical IMX477 filmback, `f/2.2`, `1.6784 mm` focal length, `300 cm` focus, and `MI_IMX477_LensDistortion`) and `IMX477_SceneCapture` share the exact same `(42.826, 0, 0) cm` / `(Pitch = -10°, Yaw = 0°, Roll = 0°)` local transform.
- Oversized editor camera meshes are removed/hidden; a `5 × 3 × 2 cm` editor-only module proxy (`IMX477_EditorModuleProxy`, hidden in game and scene capture, no collision, no shadows) marks the physical module location in the editor. Legacy unused `MI_CameraTest_*` materials have been removed.
- Full calibration & assumption registry (OpenCV `K` matrix, distortion vectors, and all `[ASSUMPTION]` tags): [`Docs/Camera/IMX477_Calibration.yaml`](IMX477_Calibration.yaml).

## Sensor, lens, and distortion implementation

| Specification (SAS Aerospace IMX477-160) | Target | Implemented in Unreal | Status |
|---|---:|---:|---|
| Sensor model | Sony IMX477 CMOS | `CineCameraActor` / `CineCameraComponent` Filmback | Modeled |
| Resolution / Megapixels | `4056 × 3040` (`12.33 MP`) | `RT_IMX477_FullResolution` (`4056 × 3040`), `RT_IMX477_Preview` (`640 × 480`), AR `1.33421` (`constrain_aspect_ratio = True`) | Exact |
| Pixel pitch | `1.55 × 1.55 µm` | Encoded via active sensor grid `4056 × 1.55 µm = 6.2868 mm`, `3040 × 1.55 µm = 4.7120 mm` | Derived exact |
| Active sensor diagonal | `7.9 mm` (`7.857 mm` active) | `Filmback = 6.2868 × 4.7120 mm` (`diag = 7.8566 mm`) | Exact |
| Aperture | `f/2.2` | `CurrentAperture = 2.2`, `DepthOfFieldFstop = 2.2`, `DepthOfFieldSensorWidth = 6.2868 mm`, hyperfocal manual focus `300 cm` | Exact |
| Horizontal FOV (HFOV) | `118°` | Pre-warp render `123.80°` (`focal = 1.6784 mm`) → post-distortion effective **`118.00°`** | Exact |
| Vertical FOV (VFOV) | `87°` | Post-distortion effective **`96.65°`** (improved from `102.56°` pinhole) | Bounded by `<16%` single-pass radial distortion* |
| Diagonal FOV (DFOV) | `160°` | Post-distortion effective **`133.71°`** (improved from `128.64°` pinhole) | Bounded by `<16%` single-pass radial distortion* |
| Image distortion | `< 16%` | Radial barrel distortion in `MI_IMX477_LensDistortion` (`Scale = 0.69041`, `K1 = 0.19823`, `K2 = 0.0`, `SMIA TV ≈ 15.5% < 16%`) applied identically to `CineCamera` and `SceneCapture2D` | Parametric (`<16%`), ready for physical OpenCV coefficients |

*\*Optical note:* A single radially symmetric lens cannot simultaneously satisfy `118° HFOV`, `87° VFOV`, `160° DFOV`, and `< 16%` SMIA TV distortion (an equidistant/2-term fisheye reaching `87° V / ~151° D` at `118° H` inherently has `~30%` SMIA TV distortion). The active preset enforces **exact `118.0°` HFOV** and **`15.5% < 16%` SMIA TV distortion** with zero corner clipping. All distortion coefficients (`EnableDistortion`, `DistortionScale`, `DistortionK1`, `DistortionK2`, `SensorAspectRatio`) are exposed on `MI_IMX477_LensDistortion` so measured OpenCV calibration parameters from the physical IMX477-160 module can be entered directly or toggled off (`EnableDistortion = 0`) for undistorted comparison.

## Camera views & PIE controls

- **Nose Camera (`IMX477 Active Player Camera`):** `CineCameraActor`, `AutoActivateForPlayer = Player 0`, `constrain_aspect_ratio = False` (full-screen PIE viewport without black pillarbox bars while keeping exact `118.0°` HFOV; native `4:3` `4056 × 3040` / `640 × 480` aspect is preserved in the `SceneCapture2D` Render Targets), tag `NoseCameraView`. Starts active on Play In Editor (PIE).
- **External Comparison Camera (`TalonTest Comparison Camera`):** `CameraActor` at `(-130, 0, 50) cm`, `pitch = -11°, yaw = 0°, roll = 0°`, `FOV = 118°`, `constrain_aspect_ratio = False`, `AutoActivateForPlayer = Disabled`, tag `TalonExternalView`.
- **View Switching (`C` key) & Minimal Camera Test UI:** Implemented in `TalonControlsComponent::ToggleCameraView()` (`0.75 s` smooth `VTBlend_EaseInOut` exp `2.8` transition between `NoseCameraView` and `TalonExternalView`). On `L_CameraTest`, the full flight HUD is automatically hidden and replaced by a single compact top-center camera toggle badge (`C · NOSE CAM / CHASE CAM`). On `L_TalonTest`, the full flight HUD remains intact.

## Capture and render targets

- `IMX477_SceneCapture` writes `RT_IMX477_Preview` (`640 × 480` RGBA8) by default (`SCS_FINAL_COLOR_LDR`, `CaptureEveryFrame = True`, `CaptureOnMovement = False`) using the exact same `123.80°` pre-warp FOV, `f/2.2` DOF settings, and `MI_IMX477_LensDistortion` post-process material as `IMX477 Active Player Camera`.
- To inspect full `12.33 MP` output, disable `CaptureEveryFrame`, switch `Texture Target` to `RT_IMX477_FullResolution` (`4056 × 3040`), capture a frame, and switch back to `RT_IMX477_Preview` for interactive work.

### Flight stream capture scheduling & RTP/UDP H.264 transport

`L_FlightTest` uses the dedicated `/Game/Talon1400/RT_IMX477_Stream` target (default `640 × 480`, 1:1 pixel match for YOLO `640 × 640` letterbox, configurable via `ATalonCameraStreamActor::StreamWidth` / `StreamHeight` for 4:3 profiles such as `640 × 480`, `960 × 720`, or `1280 × 960`). At runtime the stream actor binds the `SceneCaptureComponent2D` that writes its target, disables per-frame and movement-triggered capture plus heavy secondary post-process flags (`TemporalAA`, `MotionBlur`, `Bloom`, `LensFlares`, `AO`, `SSR`, `DOF`, `VolumetricFog`) while preserving `MI_IMX477_LensDistortion` and daylight tonemapping, and calls `CaptureScene()` at `TargetFps` (`25 Hz`) whenever RTP/UDP streaming is active or a legacy TCP client is connected.

- **Primary stream (RTP/UDP H.264, RFC 6184):** `ATalonCameraStreamActor` pipes async GPU readback (`FRHIGPUTextureReadback`) raw `BGRA/RGBA` frames to `ffmpeg` with ultra-low-latency encoding (`h264_nvenc` on Windows NVIDIA GPUs, `h264_videotoolbox` on macOS, automatic `libx264` fallback), `yuv420p`, `B-frames = 0`, 1-second GOP with periodic SPS/PPS headers, `payload_type = 96`, `pkt_size = 1200`, default destination `192.168.56.101:5600` at `1.5 Mbps` (`640 × 480`). Compatible directly with **ROS 2 Jazzy (`Sim/ros2_unreal_bridge_node.py` + GStreamer)**, **QGroundControl** (`UDP h.264 Video Stream`, port `5600`), **GStreamer**, and **VLC** (`Sim/talon_h264_rtp.sdp` or live `Saved/talon_h264_rtp.sdp`). Optional `ExtraRtpTargets` duplicates the single encoded H.264 stream to multiple UDP endpoints via FFmpeg `tee` (e.g. simultaneous ROS 2 + QGC/VLC).
- **Legacy TCP JPEG (`5510`):** Kept optional (`bEnableTcpStream = true`) for existing lock-on/kamikaze test suites. When no TCP client is connected, JPEG encoding is completely skipped (zero CPU overhead).

Keep these settings in `Sim/tools/create_flight_test_level.py` so a later level rebuild preserves them in the saved assets. The standalone `L_CameraTest` preview retains its per-frame capture setting.

## Verification summary

- `CineCameraComponent` (both `IMX477 Active Player Camera` and `BP_IMX477CameraRig.IMX477_ViewCamera`) filmback `6.2868 × 4.7120 mm` (`diag = 7.8566 mm`), `focal = 1.6784 mm`, `f/2.2`, focus `300 cm`, render HFOV `123.80°` → effective post-distortion HFOV `118.00°`.
- Transient `+30°` aircraft yaw follow error: **`0.000000 cm`**.
- Visual parity confirmed between PIE `CineCameraActor`, `SceneCaptureComponent2D`, and `TalonTest Comparison Camera`.
- Until real-world OpenCV calibration coefficients from the physical IMX477-160 board are entered into `MI_IMX477_LensDistortion`, treat distortion as a parametric pre-calibration baseline.
