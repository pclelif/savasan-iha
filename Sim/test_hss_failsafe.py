#!/usr/bin/env python3
"""
Automated Verification Suite for SAS Aerospace HSS & Failsafe 6-DoF Engine.

Verifies all 6 mission & safety scenarios in deterministic headless 200 Hz JSBSim 6-DoF:
  1. hss_dynamic_avoidance       : 0.0 s HSS violation, active avoidance engaged, 0 pts penalty
  2. hss_corridor_transit        : Threads narrow corridor between active HSS zones with 0.0 s violation
  3. failsafe_server_telemetry_loss: Server telemetry loss only trips the judge, not aircraft RTL
  4. failsafe_control_link_rtl  : Autonomous control-link loss (10 s) triggers RTL and holds a stable orbit
  5. failsafe_rc_terminate       : Manual RC loss (10 s rule) applies exact Flight Termination inputs
  5. failsafe_geofence           : Aggressive boundary + low-alt fault blocked by Geofence Guard (0 disqualification, alt >= 35 m)
  6. failsafe_false_det_watchdog : Rejects spoofed false detections (0 false locks), verifies target-loss SEARCH & sim-freeze watchdog
  + Generates KTR 8.3 6-panel PNG reports for key scenarios!
"""
from __future__ import annotations

import os
import sys

SIM_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(SIM_DIR)
sys.path.insert(0, SIM_DIR)
sys.path.insert(0, os.path.join(SIM_DIR, "tools"))

from hss_failsafe_runner import run_hss_failsafe_mission
from analyze_hss_log import generate_hss_report


def main():
    print("=================================================================")
    print("  SAS Aerospace — HSS & Failsafe 6-DoF Verification Suite")
    print("=================================================================\n")

    # 1. Dynamic HSS Avoidance
    print("[1/7] Testing hss_dynamic_avoidance (3 dynamic mock zones, 2 m/s crosswind)...")
    s1, d1 = run_hss_failsafe_mission("hss_dynamic_avoidance", duration_sec=65.0, wind_mps=2.0, seed=42, headless=True)
    m1 = s1["metrics"]
    assert m1["hss_violation_sec"] == 0.0, f"Expected 0.0 s HSS violation, got {m1['hss_violation_sec']}"
    assert m1["hss_avoid_time_sec"] > 2.0, f"Expected active HSS avoidance, got {m1['hss_avoid_time_sec']}"
    assert m1["geofence_breach_count"] == 0, f"Unexpected geofence breach: {m1['geofence_breach_count']}"
    assert m1["total_penalty_pts"] == 0.0, f"Expected 0 penalty, got {m1['total_penalty_pts']}"
    png1 = generate_hss_report(d1)
    assert os.path.isfile(png1) and os.path.getsize(png1) > 40000
    print(f"  PASSED [1/7]: 0.0 s violation, min clearance={m1['min_active_clearance_m']} m, avoided {m1['hss_avoid_time_sec']} s\n")

    # 2. HSS Corridor Transit
    print("[2/7] Testing hss_corridor_transit (narrow corridor between 2 active HSS zones)...")
    s2, d2 = run_hss_failsafe_mission("hss_corridor_transit", duration_sec=55.0, wind_mps=1.5, seed=42, headless=True)
    m2 = s2["metrics"]
    assert m2["hss_violation_sec"] == 0.0, f"Corridor HSS violation: {m2['hss_violation_sec']}"
    assert m2["geofence_breach_count"] == 0, f"Corridor geofence breach: {m2['geofence_breach_count']}"
    png2 = generate_hss_report(d2)
    assert os.path.isfile(png2)
    print(f"  PASSED [2/7]: 0.0 s violation, min clearance={m2['min_active_clearance_m']} m\n")

    # 3. Server telemetry loss is a judged channel, independent of aircraft control.
    print("[3/7] Testing failsafe_server_telemetry_loss (server telemetry is separate from control-link RTL)...")
    s3, d3 = run_hss_failsafe_mission("failsafe_server_telemetry_loss", duration_sec=65.0, wind_mps=1.0, seed=42, headless=True)
    m3 = s3["metrics"]
    assert not m3["rtl_activated"], "Server telemetry loss incorrectly triggered aircraft RTL!"
    assert m3["telemetry_forced_landing_required"], "Competition judge did not flag prolonged server telemetry loss!"
    assert m3["telemetry_expulsion_penalty_pts"] == -75.0, "Expected telemetry expulsion penalty after prolonged outage"
    png3 = generate_hss_report(d3)
    assert os.path.isfile(png3)
    print("  PASSED [3/7]: Server telemetry loss judged independently; no false RTL claim.\n")

    # 4. Aircraft control-link loss -> autonomous RTL with dwell-stable Home orbit.
    print("[4/7] Testing failsafe_control_link_rtl (10 s control-link loss -> stable Home orbit)...")
    s4, d4 = run_hss_failsafe_mission("failsafe_control_link_rtl", duration_sec=90.0, wind_mps=1.0, seed=42, headless=True)
    m4 = s4["metrics"]
    assert m4["rtl_activated"], "RTL failsafe did not activate after autonomous control-link loss!"
    assert m4["rtl_reached_home_orbit"], f"No stable Home orbit hold; observed {m4['rtl_orbit_hold_sec']} s"
    assert m4["rtl_orbit_hold_sec"] >= 10.0
    assert m4["hss_violation_sec"] == 0.0, f"RTL flew into active HSS zone ({m4['hss_violation_sec']} s)!"
    png4 = generate_hss_report(d4)
    assert os.path.isfile(png4)
    print(f"  PASSED [4/7]: RTL held the Home orbit for {m4['rtl_orbit_hold_sec']:.1f} s.\n")

    # 5. Manual RC Loss -> exact control inputs; no safe-landing claim.
    print("[5/7] Testing failsafe_rc_terminate (10 s manual RC loss -> exact termination inputs)...")
    s5, d5 = run_hss_failsafe_mission("failsafe_rc_terminate", duration_sec=35.0, wind_mps=0.0, seed=42, headless=True)
    m5 = s5["metrics"]
    assert m5["terminate_verified"], "Flight termination inputs were not verified!"
    assert m5["termination_commands"] == {"throttle": 0.0, "elevator": -1.0, "rudder": -1.0, "aileron": 1.0}
    assert any(e["mode"] == "FLIGHT_TERMINATE" and e["t"] >= 18.0 for e in s5["events"]), "Manual RC timeout did not honor the 10 s rule"
    png5 = generate_hss_report(d5)
    assert os.path.isfile(png5)
    print("  PASSED [5/7]: Exact termination inputs applied after the 10 s manual RC timeout.\n")

    # 5. Geofence Guard (Horizontal Boundary + 35 m Vertical Floor)
    print("[6/7] Testing failsafe_geofence (faulty command past North/East walls & <35 m alt)...")
    s6, d6 = run_hss_failsafe_mission("failsafe_geofence", duration_sec=50.0, wind_mps=4.0, seed=42, headless=True)
    m6 = s6["metrics"]
    assert not m6["geofence_disqualified"], "Aircraft got disqualified by geofence breach!"
    assert m6["geofence_guard_activations"] > 0, "Geofence guard never activated!"
    assert m6["min_alt_m"] >= 35.0, f"Violated 35 m vertical floor: min_alt={m6['min_alt_m']}"
    png6 = generate_hss_report(d6)
    assert os.path.isfile(png6)
    print(f"  PASSED [6/7]: Geofence penalty avoided; measured breaches={m6['geofence_breach_count']}.\n")

    # 6. False Detection Rejection + Target Loss + Sim Freeze Watchdog
    print("[7/7] Testing failsafe_false_det_watchdog (spoofed dets + target loss + simulated clock freeze)...")
    s7, d7 = run_hss_failsafe_mission("failsafe_false_det_watchdog", duration_sec=35.0, wind_mps=0.0, seed=42, headless=True)
    m7 = s7["metrics"]
    assert m7["false_detections_rejected"] >= 10, f"Expected >=10 rejected false dets, got {m7['false_detections_rejected']}"
    assert m7["false_locks_sent"] == 0, f"False lock was mistakenly accepted! ({m7['false_locks_sent']})"
    assert m7["target_loss_fallback_verified"], "Target loss fallback to SEARCH not verified!"
    assert m7["watchdog_triggered"], "Sim clock freeze watchdog did not trigger!"
    png7 = generate_hss_report(d7)
    assert os.path.isfile(png7)
    print(f"  PASSED [7/7]: Rejected {m7['false_detections_rejected']} spoofed detections; clock-freeze check passed.\n")

    print("=================================================================")
    print("  ALL 7/7 HSS & FAILSAFE 6-DoF CHECKS PASSED!")
    print("=================================================================")


if __name__ == "__main__":
    main()
