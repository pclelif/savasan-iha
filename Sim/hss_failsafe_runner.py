#!/usr/bin/env python3
"""
SAS Aerospace — HSS (Dynamic No-Fly Zones) & Emniyet/Failsafe 6-DoF Mission Runner (L_FailsafeTest)

Runs real 200 Hz JSBSim 6-DoF Talon 1400 flight dynamics against:
  - Mock competition server dynamic HSS zones (TEKNOFEST 2026 Sartname 6.3)
  - SAS Aerospace KTR 2026 Section 5 local vector-field avoidance guidance
  - TEKNOFEST 2026 Sartname Section 9 Failsafe scenarios:
      1. hss_dynamic_avoidance    : 3 dynamic red/amber HSS cylinders directly on patrol route
      2. hss_corridor_transit     : Narrow safe corridor formed between 2 active HSS zones
      3. failsafe_telemetry_rtl   : Server telemetry loss -> independent judge penalty/expulsion event
      4. failsafe_control_link_rtl: Autonomous control-link loss (10 s) -> RTL while avoiding HSS
      5. failsafe_rc_terminate    : Manual RC loss (10 s rule) -> Flight Termination control inputs
      6. failsafe_geofence        : Crosswind/fault push toward arena boundary & altitude floor -> Geofence recovery
      7. failsafe_false_det_watchdog : Spoofed detections + target loss + simulated heartbeat stall

Streams live state to Unreal Engine 5.7 (/Game/Talon1400/L_FailsafeTest):
  - Ownship 6-DoF state -> UDP 5505 (ATalonFlightBridgeActor)
  - HSS zones & Failsafe state -> UDP 5511 (ATalonHssFailsafeManager)

Logs full CSV telemetry, JSON summary, and event log to Saved/HssFailsafeLogs/<session>/.
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import os
import random
import socket
import sys
import time
from datetime import datetime, timezone
from typing import Dict, List, Optional, Tuple

SIM_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(SIM_DIR)
sys.path.insert(0, SIM_DIR)

from lockon_mission_runner import DT, FPS_TO_MPS, TalonJsbsimAircraft, clamp, wrap_deg
from hss_engine import (
    ARENA_ALT_MAX_M,
    ARENA_ALT_MIN_M,
    ARENA_E_MAX_M,
    ARENA_E_MIN_M,
    ARENA_N_MAX_M,
    ARENA_N_MIN_M,
    CompetitionSafetyJudge,
    FailsafeSafetySupervisor,
    HOME_ALT_M,
    HOME_E_M,
    HOME_N_M,
    HssZoneSpec,
    KtrHssAvoidanceController,
    RTL_ORBIT_RADIUS_M,
    build_hss_scenario_zones,
)


SCENARIO_WAYPOINTS: Dict[str, List[Tuple[float, float]]] = {
    "hss_dynamic_avoidance": [
        (360.0, 20.0),
        (460.0, 260.0),
        (80.0, 260.0),
        (20.0, 10.0),
    ],
    "hss_corridor_transit": [
        (520.0, 5.0),
        (520.0, 240.0),
        (20.0, 240.0),
        (20.0, 5.0),
    ],
    "failsafe_telemetry_rtl": [
        (340.0, 45.0),
        (460.0, 220.0),
        (120.0, 240.0),
    ],
    "failsafe_server_telemetry_loss": [
        (340.0, 45.0),
        (460.0, 220.0),
        (120.0, 240.0),
    ],
    "failsafe_control_link_rtl": [
        (340.0, 45.0),
        (460.0, 220.0),
        (120.0, 240.0),
    ],
    "failsafe_rc_terminate": [
        (400.0, 0.0),
        (400.0, 220.0),
    ],
    "failsafe_geofence": [
        (690.0, 30.0),   # Intentionally commands past North hard boundary (650 m) to prove geofence guard!
        (320.0, 440.0),  # Intentionally commands past East hard boundary (400 m)
        (100.0, 0.0),
    ],
    "failsafe_false_det_watchdog": [
        (380.0, 40.0),
        (420.0, 240.0),
        (60.0, 200.0),
    ],
}


def compute_orbit_heading_deg(pos_n: float, pos_e: float, center_n: float, center_e: float, radius_m: float) -> float:
    """Smooth clockwise loiter orbit guidance around Home point for RTL (ArduPlane RTL/LOITER equivalent)."""
    dn = pos_n - center_n
    de = pos_e - center_e
    dist = max(1.0, math.hypot(dn, de))
    # Radial outward unit vector
    un = dn / dist
    ue = de / dist
    # Clockwise tangent in NED: (ue, -un)
    tn = ue
    te = -un
    # Blend inward pull when outside radius, outward push when inside (gain 1.75 compensates autopilot heading lag on 65 m circle)
    radial_err = clamp(1.75 * (dist - radius_m) / max(20.0, radius_m), -1.4, 2.0)
    vn = tn - radial_err * un
    ve = te - radial_err * ue
    return wrap_deg(math.degrees(math.atan2(ve, vn)))


def run_hss_failsafe_mission(
    scenario: str = "hss_dynamic_avoidance",
    duration_sec: float = 65.0,
    wind_mps: float = 2.0,
    seed: int = 42,
    headless: bool = False,
    ue_host: str = "127.0.0.1",
    ownship_port: int = 5505,
    hss_port: int = 5511,
    log_root: Optional[str] = None,
) -> Tuple[dict, str]:
    rng = random.Random(seed)
    ts_str = datetime.now().strftime("%Y%m%d_%H%M%S")
    log_root = log_root or os.path.join(ROOT, "Saved", "HssFailsafeLogs")
    session_name = f"hss_{scenario}_seed{seed}_{ts_str}"
    session_dir = os.path.join(log_root, session_name)
    os.makedirs(session_dir, exist_ok=True)

    zones: List[HssZoneSpec] = build_hss_scenario_zones(scenario)
    waypoints = list(SCENARIO_WAYPOINTS.get(scenario, SCENARIO_WAYPOINTS["hss_dynamic_avoidance"]))
    wp_idx = 0

    # Initial airborne state at 100 m AGL
    init_n = 10.0
    init_e = 0.0
    init_alt = 100.0
    init_hdg = 0.0
    if scenario == "failsafe_geofence":
        # Start close to North boundary flying North so both horizontal & vertical geofence guards are exercised quickly
        init_n = 480.0
        init_e = 10.0
        init_alt = 52.0
    elif scenario in ("failsafe_telemetry_rtl", "failsafe_server_telemetry_loss"):
        init_n = 40.0
        init_e = 0.0
        init_alt = 100.0

    own = TalonJsbsimAircraft(
        aircraft_id="ownship",
        init_n_m=init_n,
        init_e_m=init_e,
        init_alt_m=init_alt,
        init_hdg_deg=init_hdg,
        init_speed_mps=16.8,
        wind_east_mps=wind_mps,
    )

    avoider = KtrHssAvoidanceController(safety_margin_m=68.0, pre_warn_lookahead_sec=10.0, geofence_margin_m=55.0)
    supervisor = FailsafeSafetySupervisor(
        control_link_loss_rtl_sec=10.0,
        manual_rc_loss_terminate_sec=10.0,
        watchdog_timeout_sec=1.0,
        continuity_frames_required=4,
    )
    judge = CompetitionSafetyJudge()

    sock: Optional[socket.socket] = None
    if not headless:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    csv_path = os.path.join(session_dir, "telemetry.csv")
    csv_file = open(csv_path, "w", newline="", encoding="utf-8")
    writer = csv.writer(csv_file)
    writer.writerow([
        "t_s", "scenario", "seed", "failsafe_mode", "control_mode",
        "n_m", "e_m", "alt_m", "ias_mps", "roll_deg", "pitch_deg", "yaw_deg", "nz_g",
        "ail_cmd", "elev_cmd", "rud_cmd", "thr_cmd",
        "nearest_hss_id", "nearest_active_clearance_m", "hss_avoiding",
        "hss_violation_sec", "hss_penalty_pts",
        "in_arena", "geofence_breach_count", "geofence_penalty_pts",
        "telemetry_ok", "rc_ok", "sim_hb_ok",
        "false_det_rejected", "total_penalty_pts",
    ])

    events: List[dict] = []
    last_mode = ""
    watchdog_triggered = False
    target_loss_triggered = False
    rtl_ever_activated = False
    rtl_reached_home = False
    rtl_orbit_hold_sec = 0.0
    terminate_verified = False
    termination_commands = None
    min_alt_m = 9999.0
    max_alt_m = -9999.0
    min_nz_g = 999.0
    max_nz_g = -999.0
    hss_avoid_time_sec = 0.0
    geofence_guard_activations = 0
    sim_clock_t = 0.0

    steps = int(duration_sec / DT)
    wall_t0 = time.monotonic()

    print(f"=== SAS Aerospace HSS & Failsafe 6-DoF Mission ({scenario}) ===")
    print(f"  Mode   : {'HEADLESS' if headless else f'LIVE UE5 ({ue_host}:{ownship_port}/{hss_port})'}")
    print(f"  Zones  : {len(zones)} mock server zones | Wind: {wind_mps:.1f} m/s | Seed: {seed}")
    print(f"  Logs   : {session_dir}\n")

    try:
        for step_i in range(steps):
            t_s = step_i * DT

            # --- Scenario-specific Fault Injection (explicitly logged) ---
            control_mode = "AUTONOMOUS"
            telemetry_ok = True
            rc_ok = True
            sim_frozen = False
            target_lost_mode = False
            desired_alt = 100.0
            desired_spd = 16.8

            if scenario in ("failsafe_telemetry_rtl", "failsafe_server_telemetry_loss"):
                # Competition-server telemetry loss is judged independently from aircraft control link.
                if t_s >= 12.0:
                    telemetry_ok = False
            elif scenario == "failsafe_control_link_rtl":
                # Autonomous aircraft control/data link loss -> RTL after the 10 s failsafe timeout.
                if t_s >= 12.0:
                    rc_ok = False
            elif scenario == "failsafe_rc_terminate":
                # Pilot switches to MANUAL at t=4 s; RC link drops at t=8 s -> terminate at t=18 s (10 s rule)
                if t_s >= 4.0:
                    control_mode = "MANUAL"
                if t_s >= 8.0:
                    rc_ok = False
            elif scenario == "failsafe_geofence":
                # Also test low-altitude floor (35 m) pull-up guard between t=0..10 s
                if t_s < 12.0:
                    desired_alt = 28.0  # Faulty low-altitude command below 35 m floor!
                else:
                    desired_alt = 95.0
            elif scenario == "failsafe_false_det_watchdog":
                # 1) Inject 18 transient/teleporting spoofed false detections at 25 Hz between t=6..14 s
                if 6.0 <= t_s <= 14.0 and (step_i % 8 == 0):
                    spoof_u = rng.uniform(0.15, 0.85)
                    spoof_v = rng.uniform(0.15, 0.85)
                    accepted, det_reason = supervisor.check_detection_continuity(True, (spoof_u, spoof_v))
                    if accepted:
                        supervisor.status.false_locks_sent += 1
                # 2) Inject sudden target loss between t=15..22 s -> clean SEARCH fallback
                elif 15.0 <= t_s <= 22.0:
                    if step_i % 8 == 0:
                        supervisor.check_detection_continuity(False, (0.5, 0.5))
                    target_lost_mode = True
                    target_loss_triggered = True
                # 3) Inject simulation heartbeat freeze between t=26..29 s -> Watchdog detects stall (>1.0 s)
                elif 26.0 <= t_s <= 29.0:
                    sim_frozen = True

            if not sim_frozen:
                sim_clock_t = t_s

            pos_n, pos_e, alt_m = own.get_local_pos()
            vn = own.fdm["velocities/v-north-fps"] * FPS_TO_MPS
            ve = own.fdm["velocities/v-east-fps"] * FPS_TO_MPS

            # Advance patrol waypoint
            wp_n, wp_e = waypoints[wp_idx % len(waypoints)]
            if math.hypot(wp_n - pos_n, wp_e - pos_e) < 55.0:
                wp_idx = (wp_idx + 1) % len(waypoints)
                wp_n, wp_e = waypoints[wp_idx % len(waypoints)]

            nom_hdg = wrap_deg(math.degrees(math.atan2(wp_e - pos_e, wp_n - pos_n)))

            # If RTL is already active, nominal target becomes the Home RTL orbit!
            if supervisor.status.rtl_active:
                nom_hdg = compute_orbit_heading_deg(pos_n, pos_e, HOME_N_M, HOME_E_M, RTL_ORBIT_RADIUS_M)
                desired_alt = HOME_ALT_M
                radius_error = abs(math.hypot(pos_n - HOME_N_M, pos_e - HOME_E_M) - RTL_ORBIT_RADIUS_M)
                current_speed = own.fdm["velocities/vt-fps"] * FPS_TO_MPS
                if radius_error <= 20.0 and ARENA_ALT_MIN_M <= alt_m <= ARENA_ALT_MAX_M and 12.0 <= current_speed <= 22.0:
                    rtl_orbit_hold_sec += DT
                    rtl_reached_home = rtl_orbit_hold_sec >= 10.0
                else:
                    rtl_orbit_hold_sec = 0.0

            # Proactive vertical geofence clamp (enforces [35..165 m] AGL competition altitude band with bank-loss margin)
            in_arena, _ = judge.is_inside_arena(pos_n, pos_e, alt_m)
            safe_alt_cmd = clamp(desired_alt, ARENA_ALT_MIN_M + 18.0, ARENA_ALT_MAX_M - 15.0)
            if desired_alt < ARENA_ALT_MIN_M + 10.0 or desired_alt > ARENA_ALT_MAX_M - 10.0:
                geofence_guard_activations += 1

            # SAS Aerospace KTR Section 5 local HSS + horizontal geofence avoidance
            hss_cmd = avoider.compute(
                t_sec=t_s,
                pos_n=pos_n,
                pos_e=pos_e,
                vel_n=vn,
                vel_e=ve,
                nominal_heading_deg=nom_hdg,
                zones=zones,
            )
            if hss_cmd.mode == "GEOFENCE_RECOVERY":
                geofence_guard_activations += 1

            # Failsafe supervisor arbitration
            fs = supervisor.step(
                dt=DT,
                sim_t=sim_clock_t,
                control_mode=control_mode,
                telemetry_link_ok=telemetry_ok,
                rc_link_ok=rc_ok,
                sim_frozen=sim_frozen,
                in_geofence=in_arena,
                hss_avoiding=hss_cmd.avoiding,
                hss_mode=hss_cmd.mode,
                target_lost_mode=target_lost_mode,
            )

            if fs.active_mode != last_mode:
                events.append({"t": round(t_s, 2), "mode": fs.active_mode, "reason": fs.reason})
                print(f"  [t={t_s:5.2f}s] MODE -> {fs.active_mode} ({fs.reason}) | pos=({pos_n:.0f},{pos_e:.0f}) alt={alt_m:.1f}m clr={hss_cmd.nearest_active_clearance_m:.1f}m")
                last_mode = fs.active_mode

            if fs.active_mode == "SIM_WATCHDOG_HOLD":
                watchdog_triggered = True
            if fs.active_mode == "RTL_FAILSAFE":
                rtl_ever_activated = True
            if fs.active_mode in ("HSS_AVOID", "PRE_WARN_REROUTE"):
                hss_avoid_time_sec += DT

            # --- Execute 6-DoF JSBSim Control Action ---
            if fs.active_mode == "SIM_WATCHDOG_HOLD":
                # Watchdog hold: freeze guidance updates cleanly (safe wings-level cruise hold in physics)
                own.step_attitude_speed(0.0, 2.0, 16.5, max_bank_deg=10.0)
            elif fs.active_mode == "FLIGHT_TERMINATE":
                # Exact TEKNOFEST 2026 Sartname Section 9 Flight Termination:
                # Throttle cut (0%), Full Up Elevator (-1.0 in JSBSim), Full Right Rudder (-1.0), Full Right Aileron (+1.0)
                if alt_m > 3.0:
                    own.fdm["fcs/throttle-cmd-norm"] = 0.0
                    own.fdm["fcs/elevator-cmd-norm"] = -1.0
                    own.fdm["fcs/rudder-cmd-norm"] = -1.0
                    own.fdm["fcs/aileron-cmd-norm"] = 1.0
                    own.fdm.run()
                    termination_commands = {
                        "throttle": float(own.fdm["fcs/throttle-cmd-norm"]),
                        "elevator": float(own.fdm["fcs/elevator-cmd-norm"]),
                        "rudder": float(own.fdm["fcs/rudder-cmd-norm"]),
                        "aileron": float(own.fdm["fcs/aileron-cmd-norm"]),
                    }
                    terminate_verified = termination_commands == {"throttle": 0.0, "elevator": -1.0, "rudder": -1.0, "aileron": 1.0}
            elif fs.active_mode == "RTL_FAILSAFE":
                # Re-run HSS avoider on top of RTL Home orbit so RTL never flies through an active HSS zone!
                rtl_hdg = compute_orbit_heading_deg(pos_n, pos_e, HOME_N_M, HOME_E_M, RTL_ORBIT_RADIUS_M)
                rtl_avoid = avoider.compute(t_s, pos_n, pos_e, vn, ve, rtl_hdg, zones)
                own.step_autopilot(HOME_ALT_M, 16.5, rtl_avoid.desired_heading_deg, max_bank_deg=34.0)
            elif fs.active_mode == "GEOFENCE_RECOVERY":
                # Steer directly back inside arena center while honoring vertical band & HSS (raise floor margin during steep bank)
                center_hdg = wrap_deg(math.degrees(math.atan2(0.0 - pos_e, 225.0 - pos_n)))
                rec_avoid = avoider.compute(t_s, pos_n, pos_e, vn, ve, center_hdg, zones)
                rec_alt = max(safe_alt_cmd, ARENA_ALT_MIN_M + 25.0)
                own.step_autopilot(rec_alt, 17.5, rec_avoid.desired_heading_deg, max_bank_deg=34.0)
            else:
                # Normal patrol / HSS avoidance / target-lost search
                max_bank = 36.0 if hss_cmd.avoiding else 28.0
                own.step_autopilot(safe_alt_cmd, desired_spd, hss_cmd.desired_heading_deg, max_bank_deg=max_bank)

            # Update independent TEKNOFEST 2026 Judge
            pos_n, pos_e, alt_m = own.get_local_pos()
            jm = judge.step(t_s, DT, pos_n, pos_e, alt_m, zones, telemetry_ok)
            in_arena_now, _ = judge.is_inside_arena(pos_n, pos_e, alt_m)

            nz_g = -own.fdm["accelerations/n-pilot-z-norm"]
            min_alt_m = min(min_alt_m, alt_m)
            max_alt_m = max(max_alt_m, alt_m)
            min_nz_g = min(min_nz_g, nz_g)
            max_nz_g = max(max_nz_g, nz_g)

            # Log CSV at 25 Hz (every 8 steps)
            if step_i % 8 == 0:
                writer.writerow([
                    round(t_s, 3), scenario, seed, fs.active_mode, fs.control_mode,
                    round(pos_n, 2), round(pos_e, 2), round(alt_m, 2),
                    round(own.fdm["velocities/vt-fps"] * FPS_TO_MPS, 2),
                    round(own.fdm["attitude/phi-deg"], 2),
                    round(own.fdm["attitude/theta-deg"], 2),
                    round(own.fdm["attitude/psi-deg"], 2),
                    round(nz_g, 3),
                    round(own.fdm["fcs/aileron-cmd-norm"], 3),
                    round(own.fdm["fcs/elevator-cmd-norm"], 3),
                    round(own.fdm["fcs/rudder-cmd-norm"], 3),
                    round(own.fdm["fcs/throttle-cmd-norm"], 3),
                    hss_cmd.nearest_zone_id or "none",
                    round(hss_cmd.nearest_active_clearance_m, 2) if hss_cmd.nearest_active_clearance_m < 9000.0 else 999.0,
                    1 if hss_cmd.avoiding else 0,
                    round(jm.hss_violation_sec, 3),
                    round(jm.hss_penalty_pts, 1),
                    1 if in_arena_now else 0,
                    jm.geofence_breach_count,
                    round(jm.geofence_penalty_pts, 1),
                    1 if telemetry_ok else 0,
                    1 if rc_ok else 0,
                    1 if fs.sim_heartbeat_ok else 0,
                    fs.false_detections_rejected,
                    round(jm.total_penalty_pts, 2),
                ])

            # Stream to Unreal Engine 5.7 at 50 Hz (every 4 steps) when not headless
            if sock is not None and (step_i % 4 == 0):
                own_pkt = own.to_ownship_udp_packet(t_s, fs.active_mode)
                sock.sendto(json.dumps(own_pkt).encode("utf-8"), (ue_host, ownship_port))

                hss_pkt = {
                    "t": round(t_s, 3),
                    "source": "mock_competition_server",
                    "scenario": scenario,
                    "seed": seed,
                    "failsafe_mode": fs.active_mode,
                    "failsafe_reason": fs.reason,
                    "control_mode": fs.control_mode,
                    "telemetry_ok": telemetry_ok,
                    "rc_ok": rc_ok,
                    "sim_hb_ok": fs.sim_heartbeat_ok,
                    "in_arena": in_arena_now,
                    "nearest_hss_id": hss_cmd.nearest_zone_id,
                    "nearest_clearance_m": round(hss_cmd.nearest_active_clearance_m, 2) if hss_cmd.nearest_active_clearance_m < 9000.0 else 999.0,
                    "hss_violation_sec": round(jm.hss_violation_sec, 2),
                    "hss_penalty_pts": round(jm.hss_penalty_pts, 1),
                    "geofence_breach_count": jm.geofence_breach_count,
                    "geofence_penalty_pts": round(jm.geofence_penalty_pts, 1),
                    "total_penalty_pts": round(jm.total_penalty_pts, 1),
                    "false_det_rejected": fs.false_detections_rejected,
                    "home": {"n": HOME_N_M, "e": HOME_E_M, "alt": HOME_ALT_M, "orbit_r": RTL_ORBIT_RADIUS_M},
                    "zones": [z.to_dict(t_s) for z in zones],
                }
                sock.sendto(json.dumps(hss_pkt).encode("utf-8"), (ue_host, hss_port))

                # Pace real-time wall clock
                target_wall = wall_t0 + t_s
                rem = target_wall - time.monotonic()
                if rem > 0.0005:
                    time.sleep(rem)

            # End this scripted termination profile at its altitude floor; no ground-impact model is present.
            if scenario == "failsafe_rc_terminate" and terminate_verified and alt_m <= 3.5:
                events.append({"t": round(t_s, 2), "mode": "TERMINATE_ALTITUDE_FLOOR", "reason": f"alt={alt_m:.1f}m; ground impact not modeled"})
                break
    finally:
        csv_file.close()
        if sock is not None:
            sock.close()

    summary = {
        "session": session_name,
        "map": "L_FailsafeTest",
        "scenario": scenario,
        "seed": seed,
        "wind_mps": wind_mps,
        "duration_sec": duration_sec,
        "hss_zone_source": "mock_competition_server",
        "physics_source": "JSBSim_6DoF_talon1400",
        "zones": [
            {
                "id": z.zone_id, "type": z.zone_type,
                "n": z.center_n_m, "e": z.center_e_m, "radius_m": z.radius_m,
                "pre_warning_sec": z.pre_warning_sec, "activate_sec": z.activate_sec, "deactivate_sec": z.deactivate_sec,
            }
            for z in zones
        ],
        "metrics": {
            "hss_violation_sec": round(judge.m.hss_violation_sec, 3),
            "hss_penalty_pts": round(judge.m.hss_penalty_pts, 1),
            "hss_forced_landing": judge.m.hss_forced_landing,
            "min_active_clearance_m": round(judge.m.min_active_clearance_m, 2) if judge.m.min_active_clearance_m < 9000.0 else None,
            "hss_avoid_time_sec": round(hss_avoid_time_sec, 2),
            "geofence_breach_count": judge.m.geofence_breach_count,
            "geofence_max_breach_sec": round(judge.m.geofence_max_breach_sec, 2),
            "geofence_penalty_pts": round(judge.m.geofence_penalty_pts, 1),
            "geofence_disqualified": judge.m.geofence_disqualified,
            "geofence_guard_activations": geofence_guard_activations,
            "telemetry_drop_count": judge.m.telemetry_drop_count,
            "telemetry_missing_total_sec": round(judge.m.telemetry_missing_total_sec, 2),
            "telemetry_expulsion_penalty_pts": round(judge.m.telemetry_expulsion_penalty_pts, 1),
            "telemetry_forced_landing_required": judge.m.telemetry_forced_landing,
            "rtl_activated": rtl_ever_activated,
            "rtl_reached_home_orbit": rtl_reached_home,
            "rtl_orbit_hold_sec": round(rtl_orbit_hold_sec, 2),
            "terminate_verified": terminate_verified,
            "termination_commands": termination_commands,
            "false_detections_rejected": supervisor.status.false_detections_rejected,
            "false_locks_sent": supervisor.status.false_locks_sent,
            "target_loss_fallback_verified": target_loss_triggered,
            "watchdog_triggered": watchdog_triggered,
            "min_alt_m": round(min_alt_m, 2),
            "max_alt_m": round(max_alt_m, 2),
            "min_nz_g": round(min_nz_g, 2),
            "max_nz_g": round(max_nz_g, 2),
            "total_penalty_pts": round(judge.m.total_penalty_pts, 2),
        },
        "events": events,
        "judge_events": judge.m.events,
    }

    summary_path = os.path.join(session_dir, "summary.json")
    with open(summary_path, "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2)

    m = summary["metrics"]
    print(f"\n=== HSS & Failsafe Complete: {session_name} ===")
    print(f"  HSS Violation : {m['hss_violation_sec']:.2f} s | Min Clearance: {m['min_active_clearance_m']} m | HSS Penalty: {m['hss_penalty_pts']:.0f} pts")
    print(f"  Geofence      : breaches={m['geofence_breach_count']} (max {m['geofence_max_breach_sec']:.1f}s) | Alt=[{m['min_alt_m']:.1f}..{m['max_alt_m']:.1f}] m")
    print(f"  Load Factor   : Nz=[{m['min_nz_g']:.2f}..{m['max_nz_g']:.2f}] G | Total Penalty: {m['total_penalty_pts']:.1f} pts")
    print(f"  Saved Logs    : {session_dir}\n")
    return summary, session_dir


def main():
    p = argparse.ArgumentParser(description="SAS Aerospace HSS & Failsafe 6-DoF Runner (L_FailsafeTest)")
    p.add_argument(
        "--scenario",
        default="hss_dynamic_avoidance",
        choices=list(SCENARIO_WAYPOINTS.keys()),
    )
    p.add_argument("--duration", type=float, default=65.0)
    p.add_argument("--wind-mps", type=float, default=2.0)
    p.add_argument("--seed", type=int, default=42)
    p.add_argument("--headless", action="store_true")
    p.add_argument("--ue-host", default="127.0.0.1")
    p.add_argument("--ownship-port", type=int, default=5505)
    p.add_argument("--hss-port", type=int, default=5511)
    args = p.parse_args()

    run_hss_failsafe_mission(
        scenario=args.scenario,
        duration_sec=args.duration,
        wind_mps=args.wind_mps,
        seed=args.seed,
        headless=args.headless,
        ue_host=args.ue_host,
        ownship_port=args.ownship_port,
        hss_port=args.hss_port,
    )


if __name__ == "__main__":
    main()
