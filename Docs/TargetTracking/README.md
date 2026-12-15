# Air-to-air target tracking scene

`/Game/Talon1400/L_TargetTrackingTest` is the repeatable air-to-air encounter scene. It is a
scenario and sensor test harness; it is not, by itself, evidence that camera perception,
flight controls, or aerodynamic performance have been validated.

## Fidelity boundaries

- `BP_TargetAircraft` follows a deterministic waypoint trajectory with a kinematic movement
  component. It provides controlled encounters and does not use a verified JSBSim model.
- The tracking manager projects the rival's known 3D geometry into the IMX477 image. Its box,
  apparent size, and lock timer are a **ground-truth geometry oracle**. They are useful for
  checking camera projection, scenario geometry, and rule thresholds; they are not a detector.
- The `pursuit` profile in `Sim/stream_to_unreal.py` steers JSBSim toward position and velocity
  received from UDP 5507. This is a privileged ground-truth pursuit loop, not a camera-driven
  perception-and-control loop. UDP packets identify this source, and the profile ignores stopped
  scenarios and unlabelled target-state packets.
- Do not use this scene's target motion or the pursuit profile to claim validated aircraft
  dynamics, G limits, real-camera detection range, or competition-ready autonomous lock.

## Running the current scene

1. Open `/Game/Talon1400/L_TargetTrackingTest` in Unreal Editor and press **Play**.
2. Press **Space** to start or pause the rival encounter. `C` cycles IMX477, Chase Cam, and
   Air-to-Air Cam; `T` toggles the camera reticle/target box; `H` toggles the HUD.
3. For a live JSBSim cruise visualization, start the map first and run
   `Sim/.venv/bin/python Sim/stream_to_unreal.py --scenario cruise --loop`.
4. The `--scenario pursuit` profile also listens on UDP 5507, but follows the rival's world
   position and velocity from Unreal ground truth. It is a controller integration baseline, not
   a camera perception test.

## Lock reference criteria

The scene's oracle reference lock requires the target center and projected target-box center to
remain inside AV (`u = 0.25..0.75`, `v = 0.10..0.90`), the full projected aircraft box to remain
visible, at least 90% target coverage, and a configurable apparent size threshold. The default
simulated threshold is 6%, above the 2026 rule minimum of 5% to leave margin. Continuous lock
duration defaults to 4 seconds. These criteria describe the oracle box; a real perception result
must provide its own AH box before it can be evaluated as an algorithm result.

When the actual detector is connected, evaluate its AH rectangle separately: target center and
AH center in AV, target center inside AH, AH covering at least 90% of the target, horizontal and
vertical center error within half the corresponding target dimension, and target size at or above
the selected threshold. Preserve the raw camera frame and timestamp alongside every detector
result. A 5% frame-error allowance belongs to the competition video review and should not be
implemented as extra detector lock time at the start or end of the interval.

## Staged completion plan

1. Keep scene creation non-destructive to `L_FlightTest` and existing aircraft assets. Flush
   queued SceneCapture rendering before exporting each verification frame so saved images match
   the named camera and do not read a stale render target.
2. Use the oracle lock only to validate the camera projection and encounter setup. Capture image
   and ground-truth samples with the same frame ID and simulation timestamp.
3. Connect the vision team's detections as a separate input. Record detector source, confidence,
   AH rectangle, target identity, and latency; never replace those fields with ground truth.
4. Close the control loop from detection error to controller command, JSBSim response, and the next
   camera frame. Keep a manual/oracle baseline and a vision-driven run distinguishable in logs.
5. Repeat fixed-seed encounters across approach, lateral pass, distant, close-follow, and
   exit/re-entry cases. Report image-plane error, target size, coverage, continuous lock,
   reacquisition time, commands, attitude, speed, altitude, and latency.
6. Add QR dive/pass-over and dynamic HSS/no-fly-zone cases as separate task scenarios. The
   air-to-air scene remains focused on §6.1; those cases map to KTR §4.2, §5, and §8.3.

## Evidence and limits

Use the scene's synchronized CSV/JSON output and raw frames for engineering plots. The images
exported by the scene builder are visual diagnostics, not competition evidence. Competition
recording requirements such as the specified server clock, minimum frame rate/resolution, raw
camera view, and red lock rectangle need a separate recording path and must be checked against
the current official communication document before submission.

For the 2026 KTR, this scene contributes evidence to §4.1 (autonomous lock) and §8.3 (task tests).
It does not cover kamikaze, HSS, or prove physical flight performance. Update aircraft mass,
inertia, CG, propulsion, and aerodynamic inputs from current measured data before making physical
performance claims.
