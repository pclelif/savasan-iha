#!/usr/bin/env python3
"""
SAS Aerospace — Dedicated Airborne Air-to-Air Lock-On Mission Runner (L_LockOnTest)

Runs simultaneous 200 Hz JSBSim 6-DoF fixed-wing flight dynamics for:
  - Ownship Talon 1400   -> Unreal UDP 5505 (ATalonFlightBridgeActor)
  - Rival 1 (Red)        -> Unreal UDP 5509 (ATalonLockOnMissionManager)
  - Rival 2 (Blue, opt.) -> Unreal UDP 5509 (ATalonLockOnMissionManager)

Closes the real-time perception-to-control loop:
  - Reads raw IMX477 JPEG frames from Unreal TCP 5510 (no HUD/overlay pollution)
  - Runs KTR 4.1 Classical CV Detector (or accepts external AI YOLO/CV detections on UDP 5512)
  - Executes KTR 4.1 FSM: SEARCH -> DETECT -> TRACK -> LOCK_CANDIDATE -> LOCK_CONFIRMED -> PACKET_SENT
  - Uses 1 Hz competition server telemetry ONLY during SEARCH (per 2026 Sartname 6.1.3),
    and pure image-plane visual servoing PID (ex, ey, apparent size, p_tahmin) during TRACK/LOCK!
  - Sends live detector AH box & FSM telemetry to Unreal UDP 5508
  - Independently audits Detector AH vs Ground-Truth HH (from Unreal UDP 5507 or headless projection)
    using exact 2026 Sartname 6.1.1 judge rules (AV, >=5%/6%, >=90% coverage, center offset, 4.0s,
    autonomous-before-AV rule, and multi-target no-repeat rule).

Examples:
  # Default live vision-driven 6-DoF lock-on (open L_LockOnTest in UE5 & press Play first)
  ./Sim/run_lockon_mission.sh

  # Dual-rival competition test (lock Rival 1 Red -> switch -> lock Rival 2 Blue)
  ./Sim/run_lockon_mission.sh --scenario dual_rival_swap --rivals 2 --duration 95

  # Evasive weaving rival with 4 m/s crosswind
  ./Sim/run_lockon_mission.sh --scenario evasive_weave --wind-mps 4.0 --duration 75

  # External AI team detector mode (AI node sends AH boxes to UDP 5512)
  ./Sim/run_lockon_mission.sh --detector external --external-det-port 5512

  # Fast headless verification (no Unreal required; uses oracle_baseline to verify 6-DoF physics & judge)
  Sim/.venv/bin/python Sim/lockon_mission_runner.py --headless --scenario dual_rival_swap --rivals 2 --duration 70
"""
from __future__ import annotations

import argparse
import csv
import io
import json
import math
import os
import random
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
from dataclasses import asdict
from datetime import datetime, timezone
from typing import Dict, List, Optional, Tuple

import jsbsim
import numpy as np
from PIL import Image, ImageDraw

SIM_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(SIM_DIR)
JSBSIM_ROOT = os.path.join(SIM_DIR, "JSBSim")
sys.path.insert(0, SIM_DIR)

from vision_detector import DetectionResult, KtrClassicCvDetector, parse_tile_grid
from lockon_judge import (
    AV_U_MAX,
    AV_U_MIN,
    AV_V_MAX,
    AV_V_MIN,
    CompetitionJudgeEvaluator,
    JudgeFrameAudit,
    LockOnStateMachine,
    LockPacket,
    format_server_clock,
)

DT = 0.005  # 200 Hz deterministic JSBSim physics step
FT_TO_M = 0.3048
FPS_TO_MPS = 0.3048
MPS_TO_KMH = 3.6
MPS_TO_FPS = 1.0 / 0.3048
RAD_TO_DEG = 180.0 / math.pi
PSF_TO_PA = 47.88025898
LBF_TO_N = 4.448221615
HP_TO_W = 745.699872
EARTH_R_M = 6371000.0

TJPG_HEADER_FMT = "!4sIdHHII"
TJPG_HEADER_SIZE = struct.calcsize(TJPG_HEADER_FMT)

# Arena bounds (matching ATalonLockOnMissionManager)
ARENA_N_MIN, ARENA_N_MAX = -200.0, 650.0
ARENA_E_MIN, ARENA_E_MAX = -400.0, 400.0
ARENA_ALT_MIN, ARENA_ALT_MAX = 35.0, 165.0

# Fixed IMX477 camera calibration (matching BP_IMX477CameraRig & Docs/Camera/IMX477_Calibration.yaml)
CAM_MOUNT_FWD_M = 0.42826
CAM_MOUNT_PITCH_DEG = -10.0  # Fixed physical mount angle on nose cone
CAM_PREWARP_HFOV_DEG = 123.80
CAM_SENSOR_ASPECT = 4056.0 / 3040.0
CAM_DIST_SCALE = 0.690413
CAM_DIST_K1 = 0.1982295


def wrap_deg(angle: float) -> float:
    return ((angle + 180.0) % 360.0) - 180.0


def clamp(v: float, lo: float, hi: float) -> float:
    return lo if v < lo else (hi if v > hi else v)


def _solve_inverse_radial(target_r: float, a0: float, a1: float) -> float:
    if target_r <= 1e-12:
        return 0.0
    r = target_r / max(0.05, a0)
    for _ in range(8):
        r2 = r * r
        f = r * (a0 + a1 * r2) - target_r
        df = a0 + 3.0 * a1 * r2
        if abs(df) < 1e-12:
            break
        nxt = max(0.0, r - f / df)
        if abs(nxt - r) < 1e-9:
            r = nxt
            break
        r = nxt
    return r


def project_rival_to_imx477(own_state: dict, rival_state: dict) -> dict:
    """
    Exact analytical IMX477 projection (matching ATalonLockOnMissionManager::ComputeRivalGroundTruth)
    for headless verification and 1 Hz telemetry hint projection.
    """
    roll = math.radians(own_state["roll"])
    pitch = math.radians(own_state["pitch"])
    yaw = math.radians(own_state["yaw"])

    # Rotation matrix body (FRD-like UE: +X fwd, +Y right, +Z up) -> world (+X N, +Y E, +Z Up)
    cy, sy = math.cos(yaw), math.sin(yaw)
    cp, sp = math.cos(pitch), math.sin(pitch)
    cr, sr = math.cos(roll), math.sin(roll)

    # UE FRotator(Pitch, Yaw, Roll) basis vectors in World (N, E, Up):
    fwd = np.array([cp * cy, cp * sy, sp], dtype=np.float64)
    right = np.array([-cr * sy + sr * sp * cy, cr * cy + sr * sp * sy, -sr * cp], dtype=np.float64)
    up = np.array([-sr * sy - cr * sp * cy, sr * cy - cr * sp * sy, cr * cp], dtype=np.float64)

    # Apply fixed -10 deg nose camera mount pitch around aircraft +Right axis
    cp_c = math.cos(math.radians(CAM_MOUNT_PITCH_DEG))
    sp_c = math.sin(math.radians(CAM_MOUNT_PITCH_DEG))
    cam_fwd = cp_c * fwd + sp_c * up
    cam_right = right
    cam_up = -sp_c * fwd + cp_c * up

    own_pos = np.array([own_state["n"], own_state["e"], own_state["alt"]], dtype=np.float64)
    cam_pos = own_pos + fwd * CAM_MOUNT_FWD_M

    r_pos = np.array([rival_state["n"], rival_state["e"], rival_state["alt"]], dtype=np.float64)
    rel_w = r_pos - own_pos
    dist_3d = float(np.linalg.norm(rel_w))

    tan_hh = math.tan(math.radians(CAM_PREWARP_HFOV_DEG * 0.5))
    tan_hv = tan_hh / CAM_SENSOR_ASPECT

    def proj_pt(w_pt: np.ndarray) -> Tuple[bool, float, float]:
        d = w_pt - cam_pos
        lx = float(np.dot(d, cam_fwd))
        ly = float(np.dot(d, cam_right))
        lz = float(np.dot(d, cam_up))
        if lx <= 0.1:
            return False, -1.0, -1.0
        wx = (ly / lx) / tan_hh
        wy = (-lz / lx) / tan_hv
        rw = math.hypot(wx, wy / CAM_SENSOR_ASPECT)
        r = _solve_inverse_radial(rw, CAM_DIST_SCALE, CAM_DIST_K1)
        fac = max(1e-4, CAM_DIST_SCALE + CAM_DIST_K1 * r * r)
        du = (wx / fac) * 0.5 + 0.5
        dv = (wy / fac) * 0.5 + 0.5
        return True, du, dv

    in_front, cu, cv = proj_pt(r_pos)
    in_fov = in_front and (0.0 <= cu <= 1.0) and (0.0 <= cv <= 1.0)
    in_av = in_front and (AV_U_MIN <= cu <= AV_U_MAX) and (AV_V_MIN <= cv <= AV_V_MAX)

    # Project 8 oriented airframe bounding corners (Talon 1400: 0.86m L x 1.31m span x 0.26m H)
    ry, rp, rr = math.radians(rival_state["yaw"]), math.radians(rival_state["pitch"]), math.radians(rival_state["roll"])
    rcy, rsy = math.cos(ry), math.sin(ry)
    rcp, rsp = math.cos(rp), math.sin(rp)
    rcr, rsr = math.cos(rr), math.sin(rr)
    rfwd = np.array([rcp * rcy, rcp * rsy, rsp])
    rright = np.array([-rcr * rsy + rsr * rsp * rcy, rcr * rcy + rsr * rsp * rsy, -rsr * rcp])
    rup = np.array([-rsr * rsy - rcr * rsp * rcy, rsr * rcy - rcr * rsp * rsy, rcr * rcp])

    us, vs = [], []
    for sx in (-0.43, 0.43):
        for sy_ in (-0.655, 0.655):
            for sz in (-0.12, 0.14):
                w_c = r_pos + rfwd * sx + rright * sy_ + rup * sz
                ok, u, v = proj_pt(w_c)
                if ok:
                    us.append(u)
                    vs.append(v)

    if us:
        u0, u1 = clamp(min(us), 0.0, 1.0), clamp(max(us), 0.0, 1.0)
        v0, v1 = clamp(min(vs), 0.0, 1.0), clamp(max(vs), 0.0, 1.0)
        part_fov = (max(us) >= 0.0 and min(us) <= 1.0 and max(vs) >= 0.0 and min(vs) <= 1.0)
        bw_pct = (u1 - u0) * 100.0 if part_fov else 0.0
        bh_pct = (v1 - v0) * 100.0 if part_fov else 0.0
    else:
        u0 = v0 = u1 = v1 = 0.0
        part_fov = False
        bw_pct = bh_pct = 0.0

    return {
        "id": rival_state["id"],
        "active": rival_state["active"],
        "n": rival_state["n"],
        "e": rival_state["e"],
        "alt": rival_state["alt"],
        "dist_3d": dist_3d,
        "in_front": in_front,
        "in_fov": in_fov,
        "partially_in_fov": part_fov,
        "in_av": in_av,
        "center_uv": [cu, cv],
        "hh_box_uv": [u0, v0, u1, v1],
        "bbox_w_pct": bw_pct,
        "bbox_h_pct": bh_pct,
        "bbox_max_pct": max(bw_pct, bh_pct),
    }


class TalonJsbsimAircraft:
    """Real 200 Hz 6-DoF Talon 1400 JSBSim flight dynamics instance."""

    def __init__(
        self,
        aircraft_id: str,
        init_n_m: float,
        init_e_m: float,
        init_alt_m: float,
        init_hdg_deg: float = 0.0,
        init_speed_mps: float = 16.67,
        wind_east_mps: float = 0.0,
    ):
        self.id = aircraft_id
        self.fdm = jsbsim.FGFDMExec(JSBSIM_ROOT)
        self.fdm.set_debug_level(0)
        if not self.fdm.load_model("talon1400"):
            raise RuntimeError("Failed to load JSBSim model talon1400")
        self.fdm.set_dt(DT)
        if not self.fdm.load_ic("reset_cruise", True):
            raise RuntimeError("Failed to load reset_cruise")
        self.fdm["ic/psi-true-deg"] = init_hdg_deg % 360.0
        self.fdm["ic/h-agl-ft"] = init_alt_m / FT_TO_M
        self.fdm["ic/vt-fps"] = init_speed_mps * MPS_TO_FPS
        if not self.fdm.run_ic():
            raise RuntimeError(f"run_ic failed for {aircraft_id}")
        self.fdm["propulsion/engine[0]/set-running"] = 1
        # Pre-trim silently in calm air (12 s) so altitude, speed, heading, and RPM settle identically
        self.fdm["atmosphere/wind-east-fps"] = 0.0

        self.alt_int = 0.0
        self.vt_int = 0.0
        self.active = True
        self.maneuver = "CRUISE"
        self.lat0 = self.fdm["position/lat-gc-deg"]
        self.lon0 = self.fdm["position/long-gc-deg"]
        self.offset_n = init_n_m
        self.offset_e = init_e_m

        for _ in range(int(12.0 / DT)):
            self.step_autopilot(init_alt_m, init_speed_mps, init_hdg_deg, max_bank_deg=20.0, alt_ki=0.18)

        # Now apply requested mission crosswind and anchor exact starting position
        self.fdm["atmosphere/wind-east-fps"] = wind_east_mps * MPS_TO_FPS
        self.lat0 = self.fdm["position/lat-gc-deg"]
        self.lon0 = self.fdm["position/long-gc-deg"]
        self.offset_n = init_n_m
        self.offset_e = init_e_m

    def get_local_pos(self) -> Tuple[float, float, float]:
        lat = self.fdm["position/lat-gc-deg"]
        lon = self.fdm["position/long-gc-deg"]
        n = self.offset_n + math.radians(lat - self.lat0) * EARTH_R_M
        e = self.offset_e + math.radians(lon - self.lon0) * EARTH_R_M * math.cos(math.radians(self.lat0))
        alt = self.fdm["position/h-agl-ft"] * FT_TO_M
        return n, e, alt

    def step_attitude_speed(self, phi_cmd: float, theta_cmd: float, vt_cmd: float, max_bank_deg: float = 38.0):
        """Low-level damped 6-DoF attitude + airspeed controller (ArduPlane FBWB/GUIDED equivalent)."""
        vt_mps = self.fdm["velocities/vt-fps"] * FPS_TO_MPS
        phi_deg = self.fdm["attitude/phi-deg"]
        theta_deg = self.fdm["attitude/theta-deg"]
        p_dps = self.fdm["velocities/p-rad_sec"] * RAD_TO_DEG
        q_dps = self.fdm["velocities/q-rad_sec"] * RAD_TO_DEG
        r_dps = self.fdm["velocities/r-rad_sec"] * RAD_TO_DEG
        beta_deg = self.fdm["aero/beta-deg"]

        phi_cmd = clamp(phi_cmd, -max_bank_deg, max_bank_deg)
        theta_cmd = clamp(theta_cmd, -14.0, 16.0)
        vt_cmd = clamp(vt_cmd, 13.0, 22.5)  # Safe envelope above 11.1 m/s stall

        self.fdm["fcs/aileron-cmd-norm"] = clamp(0.042 * (phi_cmd - phi_deg) - 0.015 * p_dps, -0.78, 0.78)
        self.fdm["fcs/elevator-cmd-norm"] = clamp(-0.050 * (theta_cmd - theta_deg) + 0.016 * q_dps, -0.82, 0.82)
        self.fdm["fcs/rudder-cmd-norm"] = clamp(+0.016 * r_dps + 0.025 * beta_deg, -0.35, 0.35)

        vt_err = vt_cmd - vt_mps
        self.vt_int = clamp(self.vt_int + vt_err * 0.12 * DT, -0.35, 0.35)
        # Allow true motor idle (0.0) so low-drag fixed-wing can decelerate smoothly behind rival
        self.fdm["fcs/throttle-cmd-norm"] = clamp(0.24 + 0.12 * vt_err + self.vt_int + 0.014 * max(0.0, theta_cmd), 0.0, 0.90)
        self.fdm.run()

    def step_autopilot(self, target_alt_m: float, target_vt_mps: float, target_hdg_deg: float, max_bank_deg: float = 28.0, alt_ki: float = 0.06):
        """High-level heading + altitude + airspeed 6-DoF autopilot."""
        _, _, alt_m = self.get_local_pos()
        psi_deg = self.fdm["attitude/psi-deg"]
        hdg_err = wrap_deg(target_hdg_deg - psi_deg)
        phi_cmd = clamp(0.95 * hdg_err, -max_bank_deg, max_bank_deg)

        alt_err = target_alt_m - alt_m
        self.alt_int = clamp(self.alt_int + alt_err * DT, -25.0, 25.0)
        # Mild bank lift-compensation pitch so altitude stays rock-steady in turns
        bank_comp = 2.0 + 2.2 * (1.0 - math.cos(math.radians(min(45.0, abs(phi_cmd)))))
        theta_cmd = clamp(bank_comp + 0.42 * alt_err + alt_ki * self.alt_int, -9.0, 13.0)

        self.step_attitude_speed(phi_cmd, theta_cmd, target_vt_mps, max_bank_deg=max_bank_deg)

    def to_ownship_udp_packet(self, t_s: float, phase: str) -> dict:
        n, e, alt = self.get_local_pos()
        lat_deg = self.lat0 + math.degrees(n / EARTH_R_M)
        lon_deg = self.lon0 + math.degrees(e / (EARTH_R_M * math.cos(math.radians(self.lat0))))
        vt_mps = self.fdm["velocities/vt-fps"] * FPS_TO_MPS
        vn = self.fdm["velocities/v-north-fps"] * FPS_TO_MPS
        ve = self.fdm["velocities/v-east-fps"] * FPS_TO_MPS
        vu = -self.fdm["velocities/v-down-fps"] * FPS_TO_MPS
        return {
            "t": round(t_s, 4),
            "n": round(n, 4),
            "e": round(e, 4),
            "alt": round(alt, 4),
            "alt_msl": round(alt, 4),
            "lat": round(lat_deg, 7),
            "lon": round(lon_deg, 7),
            "origin_lat": round(self.lat0, 7),
            "origin_lon": round(self.lon0, 7),
            "vn": round(vn, 3),
            "ve": round(ve, 3),
            "vu": round(vu, 3),
            "u_mps": round(self.fdm["velocities/u-fps"] * FPS_TO_MPS, 3),
            "v_mps": round(self.fdm["velocities/v-fps"] * FPS_TO_MPS, 3),
            "w_mps": round(self.fdm["velocities/w-fps"] * FPS_TO_MPS, 3),
            "roll": round(self.fdm["attitude/phi-deg"], 3),
            "pitch": round(self.fdm["attitude/theta-deg"], 3),
            "yaw": round(self.fdm["attitude/psi-deg"], 3),
            "p_dps": round(self.fdm["velocities/p-rad_sec"] * RAD_TO_DEG, 3),
            "q_dps": round(self.fdm["velocities/q-rad_sec"] * RAD_TO_DEG, 3),
            "r_dps": round(self.fdm["velocities/r-rad_sec"] * RAD_TO_DEG, 3),
            "ias_kmh": round(vt_mps * MPS_TO_KMH, 2),
            "vt_mps": round(vt_mps, 2),
            "nx": round(self.fdm["accelerations/n-pilot-x-norm"], 4),
            "ny": round(self.fdm["accelerations/n-pilot-y-norm"], 4),
            "nz": round(-self.fdm["accelerations/n-pilot-z-norm"], 4),
            "alpha": round(self.fdm["aero/alpha-deg"], 2),
            "beta": round(self.fdm["aero/beta-deg"], 2),
            "baro_pa": round(self.fdm["atmosphere/P-psf"] * PSF_TO_PA, 2),
            "qbar_pa": round(self.fdm["aero/qbar-psf"] * PSF_TO_PA, 2),
            "rpm": round(self.fdm["propulsion/engine[0]/propeller-rpm"], 1),
            "thrust_n": round(self.fdm["propulsion/engine[0]/thrust-lbs"] * LBF_TO_N, 3),
            "power_w": round(self.fdm["propulsion/engine[0]/power-hp"] * HP_TO_W, 2),
            "thr": round(self.fdm["fcs/throttle-pos-norm"], 3),
            "ail": round(self.fdm["fcs/aileron-cmd-norm"], 3),
            "elev": round(self.fdm["fcs/elevator-cmd-norm"], 3),
            "rud": round(self.fdm["fcs/rudder-cmd-norm"], 3),
            "ail_l_deg": round(self.fdm["fcs/left-aileron-pos-rad"] * RAD_TO_DEG, 2),
            "ail_r_deg": round(self.fdm["fcs/right-aileron-pos-rad"] * RAD_TO_DEG, 2),
            "vtail_l_deg": round(self.fdm["fcs/vtail-left-norm"] * 15.0, 2),
            "vtail_r_deg": round(self.fdm["fcs/vtail-right-norm"] * 15.0, 2),
            "phase": phase,
        }

    def to_rival_dict(self) -> dict:
        n, e, alt = self.get_local_pos()
        vt_mps = self.fdm["velocities/vt-fps"] * FPS_TO_MPS
        return {
            "id": self.id,
            "active": self.active,
            "maneuver": self.maneuver,
            "n": round(n, 3),
            "e": round(e, 3),
            "alt": round(alt, 3),
            "vn": round(self.fdm["velocities/v-north-fps"] * FPS_TO_MPS, 3),
            "ve": round(self.fdm["velocities/v-east-fps"] * FPS_TO_MPS, 3),
            "vu": round(-self.fdm["velocities/v-down-fps"] * FPS_TO_MPS, 3),
            "roll": round(self.fdm["attitude/phi-deg"], 2),
            "pitch": round(self.fdm["attitude/theta-deg"], 2),
            "yaw": round(self.fdm["attitude/psi-deg"], 2),
            "speed_mps": round(vt_mps, 2),
            "ail": round(self.fdm["fcs/aileron-cmd-norm"], 3),
            "elev": round(self.fdm["fcs/elevator-cmd-norm"], 3),
            "rud": round(self.fdm["fcs/rudder-cmd-norm"], 3),
            "rpm": round(self.fdm["propulsion/engine[0]/propeller-rpm"], 1),
        }


class RivalFlightController:
    """Realistic fixed-wing arena patrol & maneuver autopilot for rival JSBSim aircraft."""

    def __init__(self, rival_id: str, scenario: str, seed: int = 42):
        self.id = rival_id
        self.scenario = scenario
        self.rng = random.Random(seed + (101 if rival_id == "rival_2" else 0))

        # Large smooth competition racetrack oval well inside [-200..650] N x [-400..400] E
        if rival_id == "rival_1":
            self.waypoints = [
                (440.0,   0.0),
                (540.0, 150.0),
                (440.0, 290.0),
                (-40.0, 290.0),
                (-130.0, 150.0),
                (-40.0,   0.0),
            ]
            self.base_alt = 98.5
            self.base_spd = 15.6
        else:
            # Rival 2 flies a parallel/overlapping competition oval for clean multi-target lock switching
            self.waypoints = [
                (480.0,  60.0),
                (570.0, 195.0),
                (470.0, 325.0),
                (-10.0, 325.0),
                (-110.0, 195.0),
                (-10.0,  60.0),
            ]
            self.base_alt = 100.5
            self.base_spd = 15.5
        self.wp_idx = 0

    def step(self, ac: TalonJsbsimAircraft, t_s: float):
        if not ac.active:
            return
        n, e, _ = ac.get_local_pos()
        wx, wy = self.waypoints[self.wp_idx]
        if math.hypot(wx - n, wy - e) < 85.0:
            self.wp_idx = (self.wp_idx + 1) % len(self.waypoints)
            wx, wy = self.waypoints[self.wp_idx]

        desired_hdg = math.degrees(math.atan2(wy - e, wx - n)) % 360.0
        target_alt = self.base_alt
        target_spd = self.base_spd
        max_bank = 22.0
        maneuver = f"PATROL WP{self.wp_idx + 1}"

        if self.scenario == "tail_chase":
            # Gentle predictable cruise + slight weave along oval for reliable visual lock benchmark
            desired_hdg = (desired_hdg + 6.0 * math.sin(t_s * 0.35)) % 360.0
            target_alt = self.base_alt + 2.0 * math.sin(t_s * 0.25)
            max_bank = 20.0
            maneuver = "CRUISE WEAVE"
        elif self.scenario == "evasive_weave":
            desired_hdg = (desired_hdg + 24.0 * math.sin(t_s * 0.55)) % 360.0
            target_alt = self.base_alt + 6.0 * math.sin(t_s * 0.32)
            target_spd = self.base_spd + 1.2 * math.cos(t_s * 0.40)
            max_bank = 28.0
            maneuver = "EVASIVE S-TURN"
        elif self.scenario == "altitude_change":
            target_alt = 100.0 + 16.0 * math.sin(t_s * 0.22)
            maneuver = "CLIMB/DESCEND"
        elif self.scenario == "dual_rival_swap":
            desired_hdg = (desired_hdg + 7.0 * math.sin(t_s * 0.30)) % 360.0
            max_bank = 22.0
            maneuver = "DUAL PATROL"

        ac.maneuver = maneuver
        ac.step_autopilot(target_alt, target_spd, desired_hdg, max_bank_deg=max_bank)


class VisualServoPidGuidance:
    """
    KTR Section 4.1 Closed-Loop Visual Servoing PID Guidance + 1 Hz Server Telemetry Intercept.
    - In SEARCH: uses 1 Hz competition server rival telemetry (Sartname 6.1.3) to position
      behind the selected rival's tail (6 o'clock rear-quarter, ~12 m behind, +1.3 m above
      for the fixed -10 deg IMX477 nose camera).
    - In DETECT / TRACK / LOCK_CANDIDATE: steers directly from image-plane errors (ex, ey)
      and apparent size (bbox_max_pct) using PID controllers with velocity prediction p_tahmin!
    """

    def __init__(self, target_size_pct: float = 7.8):
        self.target_size_pct = target_size_pct
        self.int_ex = 0.0
        self.int_ey = 0.0
        self.prev_ex = 0.0
        self.prev_ey = 0.0
        self.prev_size_pct = 0.0
        self.filt_dex = 0.0
        self.filt_dey = 0.0
        self.filt_dsize = 0.0
        self._last_det_id = None
        self.last_cmd = {"bank_deg": 0.0, "pitch_deg": 1.5, "vt_mps": 16.67, "mode": "SEARCH"}

    def reset_integrators(self):
        self.int_ex = 0.0
        self.int_ey = 0.0
        self.prev_ex = 0.0
        self.prev_ey = 0.0
        self.prev_size_pct = 0.0
        self.filt_dex = 0.0
        self.filt_dey = 0.0
        self.filt_dsize = 0.0
        self._last_det_id = None

    def update_vision_derivative(self, dt_vis: float, det: Optional[DetectionResult]):
        """Update filtered image-plane error & closing-rate derivatives at the vision rate (25 Hz)."""
        if det is None or not det.detected:
            self.filt_dex = 0.0
            self.filt_dey = 0.0
            self.filt_dsize = 0.0
            self._last_det_id = None
            return
        ex = (det.predicted_uv[0] - 0.5) * 2.0 if det.predicted_uv is not None else det.err_ex
        ey = (det.predicted_uv[1] - 0.5) * 2.0 if det.predicted_uv is not None else det.err_ey
        sz = det.bbox_max_pct
        if self._last_det_id == det.target_id and dt_vis > 1e-3:
            raw_dex = clamp((ex - self.prev_ex) / dt_vis, -4.0, 4.0)
            raw_dey = clamp((ey - self.prev_ey) / dt_vis, -4.0, 4.0)
            raw_dsz = clamp((sz - self.prev_size_pct) / dt_vis, -15.0, 15.0)
            self.filt_dex = 0.65 * self.filt_dex + 0.35 * raw_dex
            self.filt_dey = 0.65 * self.filt_dey + 0.35 * raw_dey
            self.filt_dsize = 0.65 * self.filt_dsize + 0.35 * raw_dsz
        else:
            self.filt_dex = 0.0
            self.filt_dey = 0.0
            self.filt_dsize = 0.0
        self.prev_ex = ex
        self.prev_ey = ey
        self.prev_size_pct = sz
        self._last_det_id = det.target_id

    def compute_commands(
        self,
        dt: float,
        own: TalonJsbsimAircraft,
        det: Optional[DetectionResult],
        fsm_state: str,
        server_rival_1hz: Optional[dict],
        control_mode: str = "AUTONOMOUS",
        desired_target_id: str = "rival_1",
    ) -> Tuple[float, float, float]:
        """Returns (bank_cmd_deg, pitch_cmd_deg, vt_cmd_mps) for JSBSim inner loop."""
        n, e, alt = own.get_local_pos()
        psi_deg = own.fdm["attitude/psi-deg"]

        if control_mode.upper() == "MANUAL":
            self.last_cmd = {"bank_deg": 0.0, "pitch_deg": 1.5, "vt_mps": 16.2, "mode": "MANUAL"}
            return 0.0, 1.5, 16.2

        # VISUAL SERVOING MODE when desired target is visually detected (KTR 4.1 PID!)
        if (
            det is not None
            and det.detected
            and det.target_id == desired_target_id
            and fsm_state in ("DETECT", "TRACK", "LOCK_CANDIDATE", "LOCK_CONFIRMED")
        ):
            eff_ex = (det.predicted_uv[0] - 0.5) * 2.0 if det.predicted_uv is not None else det.err_ex
            eff_ey = (det.predicted_uv[1] - 0.5) * 2.0 if det.predicted_uv is not None else det.err_ey

            self.int_ex = clamp(self.int_ex + eff_ex * dt, -0.35, 0.35)
            self.int_ey = clamp(self.int_ey + eff_ey * dt, -0.35, 0.35)

            # Horizontal error ex > 0 (target right of center) -> bank right (+phi)
            bank_cmd = clamp(56.0 * eff_ex + 12.0 * self.int_ex + 24.0 * self.filt_dex, -34.0, 34.0)

            # Apparent size + closing-rate (d_size/dt) damped speed regulation -> zero overshoot!
            ref_spd = float(server_rival_1hz.get("speed_mps", 15.6)) if server_rival_1hz else 15.6
            size_err = self.target_size_pct - det.bbox_max_pct
            vt_cmd = clamp(ref_spd + 0.38 * size_err - 1.15 * self.filt_dsize, 12.8, 19.2)

            # Vertical error ey > 0 (target below center) -> nose down (-pitch);
            # TECS airspeed-energy protection: when flying faster than vt_cmd while close,
            # raise pitch gently to bleed excess airspeed instead of diving & overshooting rival!
            cur_vt = own.fdm["velocities/vt-fps"] * FPS_TO_MPS
            overspeed_pitch_bleed = max(0.0, cur_vt - vt_cmd) * 1.45 if det.bbox_max_pct >= 4.5 else 0.0
            bank_lift_comp = 1.9 + 2.5 * (1.0 - math.cos(math.radians(abs(bank_cmd))))
            min_pitch = -2.2 if det.bbox_max_pct >= 5.0 else -6.5
            pitch_cmd = clamp(
                bank_lift_comp - 10.5 * eff_ey - 2.6 * self.int_ey - 3.2 * self.filt_dey + overspeed_pitch_bleed,
                min_pitch, 11.5,
            )

            # Altitude floor/ceiling safety guard
            if alt < ARENA_ALT_MIN + 10.0:
                pitch_cmd = max(pitch_cmd, 4.0)
            elif alt > ARENA_ALT_MAX - 10.0:
                pitch_cmd = min(pitch_cmd, -3.0)

            if det.bbox_max_pct > 11.5:
                vt_cmd = 12.6
                pitch_cmd = max(pitch_cmd, 4.2)

            self.last_cmd = {"bank_deg": bank_cmd, "pitch_deg": pitch_cmd, "vt_mps": vt_cmd, "mode": "VISUAL_PID"}
            return bank_cmd, pitch_cmd, vt_cmd

        # SEARCH / INTERCEPT MODE using 1 Hz competition server telemetry (Sartname 6.1.3)
        self.reset_integrators()
        if server_rival_1hz is not None:
            rn = float(server_rival_1hz["n"])
            re = float(server_rival_1hz["e"])
            ralt = float(server_rival_1hz["alt"])
            rvn = float(server_rival_1hz["vn"])
            rve = float(server_rival_1hz["ve"])
            rspd = max(12.0, math.hypot(rvn, rve))
            ux, uy = rvn / rspd, rve / rspd

            dist_direct = math.hypot(rn - n, re - e)
            # Pure pursuit with rear-slot offset when close, lead-intercept when far
            lead = 16.0 if dist_direct > 40.0 else -6.5
            aim_n = rn + ux * lead
            aim_e = re + uy * lead
            desired_hdg = math.degrees(math.atan2(aim_e - e, aim_n - n)) % 360.0
            hdg_err = wrap_deg(desired_hdg - psi_deg)
            bank_cmd = clamp(1.05 * hdg_err, -34.0, 34.0)

            target_alt = clamp(ralt + 1.25, ARENA_ALT_MIN + 10.0, ARENA_ALT_MAX - 10.0)
            alt_err = target_alt - alt
            bank_comp = 1.6 + 2.4 * (1.0 - math.cos(math.radians(abs(bank_cmd))))
            pitch_cmd = clamp(bank_comp + 0.38 * alt_err, -9.0, 12.0)

            along = (rn - n) * ux + (re - e) * uy
            if dist_direct > 35.0:
                vt_cmd = 21.5  # Close in briskly during search/switch
            else:
                vt_cmd = clamp(rspd + 0.18 * (along - 8.0), 13.5, 21.5)
            self.last_cmd = {"bank_deg": bank_cmd, "pitch_deg": pitch_cmd, "vt_mps": vt_cmd, "mode": "SERVER_1HZ_INTERCEPT"}
            return bank_cmd, pitch_cmd, vt_cmd

        center_hdg = math.degrees(math.atan2(0.0 - e, 220.0 - n)) % 360.0
        bank_cmd = clamp(0.8 * wrap_deg(center_hdg - psi_deg), -25.0, 25.0)
        pitch_cmd = clamp(1.6 + 0.3 * (100.0 - alt), -8.0, 10.0)
        self.last_cmd = {"bank_deg": bank_cmd, "pitch_deg": pitch_cmd, "vt_mps": 16.5, "mode": "LOITER"}
        return bank_cmd, pitch_cmd, 16.5


def recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray(n)
    view = memoryview(buf)
    got = 0
    while got < n:
        chunk = sock.recv_into(view[got:], n - got)
        if chunk == 0:
            raise ConnectionError("TCP camera stream closed")
        got += chunk
    return bytes(buf)


class CameraVisionWorker(threading.Thread):
    """Background thread reading live Unreal TCP 5510 JPEG frames and running KtrClassicCvDetector."""

    def __init__(self, host: str, port: int, detector: KtrClassicCvDetector, shared: dict, stop_evt: threading.Event):
        super().__init__(daemon=True)
        self.host = host
        self.port = port
        self.detector = detector
        self.shared = shared
        self.stop_evt = stop_evt

    def run(self):
        while not self.stop_evt.is_set():
            sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            sock.settimeout(2.0)
            try:
                sock.connect((self.host, self.port))
                sock.settimeout(2.0)
                self.shared["cam_connected"] = True
                while not self.stop_evt.is_set():
                    hdr = recv_exact(sock, TJPG_HEADER_SIZE)
                    magic, seq, ts, w, h, jsz, flags = struct.unpack(TJPG_HEADER_FMT, hdr)
                    if magic != b"TJPG" or jsz == 0 or jsz > 10 * 1024 * 1024:
                        raise ValueError("Invalid TJPG header")
                    jpeg = recv_exact(sock, jsz)
                    desired = self.shared.get("desired_target", "rival_1")
                    res = self.detector.detect_jpeg(jpeg, desired_target=desired, telemetry_hint_uv=None)
                    self.shared["latest_vision"] = res
                    self.shared["latest_jpeg"] = jpeg
                    self.shared["latest_frame_seq"] = seq
                    self.shared["latest_vision_wall"] = time.perf_counter()
                    self.shared["vision_frames"] = self.shared.get("vision_frames", 0) + 1
            except Exception:
                self.shared["cam_connected"] = False
                # Never keep steering or accumulating a lock from the last frame
                # after the camera stream has stopped.
                self.shared["latest_vision"] = None
                self.shared["latest_jpeg"] = None
                self.shared["latest_vision_wall"] = 0.0
                time.sleep(0.5)
            finally:
                sock.close()


def parse_external_detection_packet(ext: dict, desired_tid: str) -> DetectionResult:
    """
    Parse an external AI UDP 5512 JSON packet into a normalized DetectionResult.
    Tolerates both 'ah_box_uv' and 'bbox_uv', clamps UV bounds into [0..1], and
    preserves FULL / TILE_3X3 / ROI_ZOOM scan metadata for live HUD display.
    """
    ext_grid = ext.get("scan_grid", [1, 1])
    if isinstance(ext_grid, (list, tuple)) and len(ext_grid) >= 2:
        sg = (max(1, int(ext_grid[0])), max(1, int(ext_grid[1])))
    else:
        sg = (1, 1)

    ext_tuv = ext.get("scan_tile_uv", [0.0, 0.0, 1.0, 1.0])
    if isinstance(ext_tuv, (list, tuple)) and len(ext_tuv) >= 4:
        tu0, tv0, tu1, tv1 = [max(0.0, min(1.0, float(x))) for x in ext_tuv[:4]]
        tuv = (min(tu0, tu1), min(tv0, tv1), max(tu0, tu1), max(tv0, tv1))
    else:
        tuv = (0.0, 0.0, 1.0, 1.0)

    default_mode = f"TILE_{sg[0]}X{sg[1]}" if (sg[0] > 1 or sg[1] > 1) else "FULL"
    smode = str(ext.get("scan_mode", default_mode) or default_mode).strip().upper()
    stidx = int(ext.get("scan_tile_idx", 0 if smode == "ROI_ZOOM" else -1))
    stcnt = max(1, int(ext.get("scan_tile_count", sg[0] * sg[1])))
    src = str(ext.get("detector_source", "external_ai") or "external_ai")
    lat_ms = float(ext.get("latency_ms", 0.0))

    raw_box = ext.get("ah_box_uv")
    if not (isinstance(raw_box, (list, tuple)) and len(raw_box) >= 4):
        raw_box = ext.get("bbox_uv")

    if ext.get("detected") and isinstance(raw_box, (list, tuple)) and len(raw_box) >= 4:
        bu0, bv0, bu1, bv1 = [max(0.0, min(1.0, float(x))) for x in raw_box[:4]]
        u0, u1 = (bu0, bu1) if bu0 <= bu1 else (bu1, bu0)
        v0, v1 = (bv0, bv1) if bv0 <= bv1 else (bv1, bv0)
        cx, cy = 0.5 * (u0 + u1), 0.5 * (v0 + v1)
        bw, bh = (u1 - u0) * 100.0, (v1 - v0) * 100.0
        return DetectionResult(
            detected=True,
            detector_source=src,
            target_id=str(ext.get("target_id", desired_tid) or desired_tid),
            confidence=max(0.0, min(1.0, float(ext.get("confidence", 0.9)))),
            latency_ms=lat_ms,
            ah_box_uv=(u0, v0, u1, v1),
            center_uv=(cx, cy),
            predicted_uv=None,
            vel_uv_per_frame=(0.0, 0.0),
            err_ex=(cx - 0.5) * 2.0,
            err_ey=(cy - 0.5) * 2.0,
            bbox_w_pct=bw,
            bbox_h_pct=bh,
            bbox_max_pct=max(bw, bh),
            candidate_count=1,
            scan_mode=smode,
            scan_grid=sg,
            scan_tile_idx=stidx,
            scan_tile_count=stcnt,
            scan_tile_uv=tuv,
        )

    return DetectionResult(
        detected=False,
        detector_source=src,
        target_id=desired_tid,
        confidence=0.0,
        latency_ms=lat_ms,
        ah_box_uv=(0.0, 0.0, 0.0, 0.0),
        center_uv=(-1.0, -1.0),
        predicted_uv=None,
        vel_uv_per_frame=(0.0, 0.0),
        err_ex=0.0,
        err_ey=0.0,
        bbox_w_pct=0.0,
        bbox_h_pct=0.0,
        bbox_max_pct=0.0,
        candidate_count=0,
        scan_mode=smode,
        scan_grid=sg,
        scan_tile_idx=stidx,
        scan_tile_count=stcnt,
        scan_tile_uv=tuv,
    )


class UdpJsonListener(threading.Thread):
    """Generic non-blocking latest-packet UDP JSON receiver thread (GT 5507 / External AI 5512)."""

    def __init__(self, port: int, shared: dict, key: str, stop_evt: threading.Event):
        super().__init__(daemon=True)
        self.port = port
        self.shared = shared
        self.key = key
        self.stop_evt = stop_evt

    def run(self):
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind(("0.0.0.0", self.port))
        sock.settimeout(0.2)
        try:
            while not self.stop_evt.is_set():
                try:
                    raw, _ = sock.recvfrom(16384)
                    self.shared[self.key] = json.loads(raw.decode("utf-8"))
                    self.shared[self.key + "_wall"] = time.perf_counter()
                except socket.timeout:
                    continue
                except Exception:
                    continue
        finally:
            sock.close()


def annotate_competition_frame(
    jpeg_bytes: bytes,
    server_clock: str,
    det: Optional[DetectionResult],
    fsm_state: str,
    lock_sec: float,
) -> Image.Image:
    """
    Render competition-format frame (Sartname 6.1.1):
      - Raw camera image (no zoom/crop/black bars)
      - Top-right millisecond server clock
      - Red #FF0000 (2px <= 3px) AH lock rectangle during lock-on
    """
    img = Image.open(io.BytesIO(jpeg_bytes)).convert("RGB")
    draw = ImageDraw.Draw(img)
    w, h = img.size

    # Subtle AV outline (2px <= 3px)
    draw.rectangle([int(AV_U_MIN * w), int(AV_V_MIN * h), int(AV_U_MAX * w), int(AV_V_MAX * h)],
                   outline=(255, 210, 40), width=2)

    # Top-right millisecond server clock
    draw.rectangle([w - 155, 8, w - 8, 30], fill=(10, 12, 18))
    draw.text((w - 148, 13), server_clock, fill=(255, 255, 255))

    if det is not None and det.detected:
        u0, v0, u1, v1 = det.ah_box_uv
        x0, y0, x1, y1 = int(u0 * w), int(v0 * h), int(u1 * w), int(v1 * h)
        is_locking = "LOCK" in fsm_state or "PACKET" in fsm_state
        col = (255, 0, 0) if is_locking else (82, 196, 255)  # Exact #FF0000 during lock!
        draw.rectangle([x0, y0, x1, y1], outline=col, width=2)
        draw.text((x0, max(4, y0 - 14)), f"{det.target_id} {fsm_state} {lock_sec:.1f}s", fill=col)

    return img


def run_mission(args) -> str:
    ts_slug = datetime.now().strftime("%Y%m%d_%H%M%S")
    sess_id = f"lockon_{args.scenario}_{args.detector}_seed{args.seed}_{ts_slug}"
    sess_dir = os.path.join(ROOT, "Saved", "LockOnMissionLogs", sess_id)
    os.makedirs(sess_dir, exist_ok=True)
    frames_dir = os.path.join(sess_dir, "video_frames")
    if args.record_video and not args.headless:
        os.makedirs(frames_dir, exist_ok=True)

    # 1. Initialize Multi-JSBSim 6-DoF Fleet (all real Talon 1400 aerodynamics!)
    own = TalonJsbsimAircraft("ownship", init_n_m=0.0, init_e_m=0.0, init_alt_m=100.0,
                              init_hdg_deg=0.0, init_speed_mps=16.67, wind_east_mps=args.wind_mps)

    if args.scenario == "tail_chase":
        r1_init = (16.0, 1.5, 98.5, 0.0)
    elif args.scenario == "manual_mode_rule":
        r1_init = (12.0, 0.5, 98.5, 0.0)
    elif args.scenario == "racetrack_patrol":
        r1_init = (32.0, 8.0, 98.5, 5.0)
    elif args.scenario == "evasive_weave":
        r1_init = (22.0, -4.0, 98.5, 0.0)
    elif args.scenario == "altitude_change":
        r1_init = (20.0, 2.0, 99.0, 0.0)
    else:  # dual_rival_swap
        r1_init = (18.0, 1.0, 98.5, 0.0)

    rival1 = TalonJsbsimAircraft("rival_1", init_n_m=r1_init[0], init_e_m=r1_init[1], init_alt_m=r1_init[2],
                                 init_hdg_deg=r1_init[3], init_speed_mps=15.6, wind_east_mps=args.wind_mps)
    rival2 = TalonJsbsimAircraft("rival_2", init_n_m=95.0, init_e_m=55.0, init_alt_m=100.5,
                                 init_hdg_deg=0.0, init_speed_mps=15.5, wind_east_mps=args.wind_mps)
    rival2.active = (args.rivals >= 2) or (args.scenario == "dual_rival_swap")

    ctrl_r1 = RivalFlightController("rival_1", args.scenario, seed=args.seed)
    ctrl_r2 = RivalFlightController("rival_2", args.scenario, seed=args.seed)
    guidance = VisualServoPidGuidance(target_size_pct=8.8)

    tile_grid = parse_tile_grid(getattr(args, "tile_grid", "3x3"))
    tile_overlap = float(getattr(args, "tile_overlap", 0.20))
    tiles_per_frame = int(getattr(args, "tiles_per_frame", 2))
    detector_cv = KtrClassicCvDetector(
        tile_grid=tile_grid,
        tile_overlap=tile_overlap,
        tiles_per_frame=tiles_per_frame,
    )
    fsm = LockOnStateMachine(
        required_lock_sec=4.0,
        submit_min_size_pct=args.min_size_pct,
        require_different_target_if_multi=rival2.active,
    )
    judge = CompetitionJudgeEvaluator(required_lock_sec=4.0, rule_min_size_pct=5.0)

    # 2. Networking (skipped cleanly in --headless mode)
    tx_sock = None
    stop_evt = threading.Event()
    shared: Dict[str, object] = {
        "desired_target": "rival_1",
        "cam_connected": False,
        "latest_vision": None,
        "latest_vision_wall": 0.0,
        "latest_jpeg": None,
        "latest_frame_seq": 0,
        "vision_frames": 0,
        "unreal_gt": None,
        "external_det": None,
    }
    threads: List[threading.Thread] = []

    if not args.headless:
        tx_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        gt_thread = UdpJsonListener(args.gt_port, shared, "unreal_gt", stop_evt)
        gt_thread.start()
        threads.append(gt_thread)

        if args.detector == "vision":
            cam_thread = CameraVisionWorker(args.host, args.cam_port, detector_cv, shared, stop_evt)
            cam_thread.start()
            threads.append(cam_thread)
        elif args.detector == "external":
            ext_thread = UdpJsonListener(args.external_det_port, shared, "external_det", stop_evt)
            ext_thread.start()
            threads.append(ext_thread)

    # 3. Main 200 Hz Lockstep Physics + 25 Hz Mission/Vision Loop
    steps = int(args.duration / DT)
    send_stride = max(1, int(round((1.0 / DT) / args.hz)))       # 60-100 Hz UDP pose to Unreal
    mission_stride = max(1, int(round((1.0 / DT) / 25.0)))       # 25 Hz FSM / Detector / Judge / Log
    server_1hz_stride = int(round(1.0 / DT))                     # Exact 1 Hz server telemetry (Sartname 6.1.3)

    epoch_utc = datetime.now(timezone.utc)
    server_1hz_rivals: Dict[str, dict] = {
        "rival_1": rival1.to_rival_dict(),
        "rival_2": rival2.to_rival_dict(),
    }

    csv_path = os.path.join(sess_dir, "mission_log.csv")
    csv_f = open(csv_path, "w", newline="", encoding="utf-8")
    csv_fields = [
        "t_s", "server_clock", "scenario", "detector_source", "control_mode", "fsm_state", "target_id",
        "own_n", "own_e", "own_alt", "own_ias_kmh", "own_roll", "own_pitch", "own_yaw", "own_nz",
        "cmd_bank", "cmd_pitch", "cmd_vt", "guidance_mode",
        "r1_n", "r1_e", "r1_alt", "r1_dist_m", "r1_hh_size_pct", "r1_in_av",
        "r2_active", "r2_dist_m", "r2_hh_size_pct", "r2_in_av",
        "det_ok", "det_conf", "det_lat_ms", "det_ex", "det_ey", "det_size_pct",
        "ah_u0", "ah_v0", "ah_u1", "ah_v1",
        "lock_sec", "locks_confirmed",
        "judge_valid", "judge_cov_pct", "judge_iou", "judge_valid_sec", "judge_verdict",
    ]
    csv_w = csv.DictWriter(csv_f, fieldnames=csv_fields)
    csv_w.writeheader()

    latest_det: Optional[DetectionResult] = None
    latest_audit: Optional[JudgeFrameAudit] = None
    video_frame_idx = 0
    t_wall0 = time.perf_counter()

    # Stats tracking for KTR 8.3 summary
    ex_samples: List[float] = []
    ey_samples: List[float] = []
    cov_samples: List[float] = []
    iou_samples: List[float] = []
    lat_samples: List[float] = []
    nz_samples: List[float] = []
    detect_frames = 0
    total_mission_ticks = 0

    print(
        f"=== SAS Aerospace Lock-On Mission ({args.scenario}) ===\n"
        f"  Mode      : {'HEADLESS' if args.headless else f'LIVE UNREAL ({args.host})'} | Detector: {args.detector}\n"
        f"  Rivals    : {'Rival 1 (Red) + Rival 2 (Blue)' if rival2.active else 'Rival 1 (Red)'} | Wind: {args.wind_mps:.1f} m/s | Seed: {args.seed}\n"
        f"  Session   : {sess_dir}"
    )

    try:
        for step in range(steps):
            t_s = step * DT
            server_clock = format_server_clock(t_s, epoch_utc)

            # Determine active control mode (AUTONOMOUS vs MANUAL scenario test)
            if args.detector == "manual":
                control_mode = "MANUAL"
            elif args.scenario == "manual_mode_rule":
                # Enters AV while MANUAL during first 6 s, then switches to AUTONOMOUS -> Judge must score MANUAL!
                control_mode = "MANUAL" if t_s < 6.0 else "AUTONOMOUS"
            else:
                control_mode = "AUTONOMOUS"

            # 1 Hz competition server rival telemetry broadcast (Sartname 6.1.3)
            if step % server_1hz_stride == 0:
                server_1hz_rivals["rival_1"] = rival1.to_rival_dict()
                server_1hz_rivals["rival_2"] = rival2.to_rival_dict()

            # Step Rival 1 & Rival 2 real 6-DoF JSBSim flight dynamics
            ctrl_r1.step(rival1, t_s)
            if rival2.active:
                ctrl_r2.step(rival2, t_s)

            # Pick current target rival (switches automatically after lock if Rival 2 is active!)
            desired_tid = fsm.active_target_id
            if desired_tid == "rival_2" and not rival2.active:
                desired_tid = "rival_1"
            shared["desired_target"] = desired_tid
            available_rivals = ["rival_1", "rival_2"] if rival2.active else ["rival_1"]

            # Step Ownship guidance & 6-DoF JSBSim
            bank_cmd, pitch_cmd, vt_cmd = guidance.compute_commands(
                DT, own, latest_det, fsm.state, server_1hz_rivals.get(desired_tid),
                control_mode=control_mode, desired_target_id=desired_tid,
            )
            own.step_attitude_speed(bank_cmd, pitch_cmd, vt_cmd, max_bank_deg=35.0)

            # 25 Hz Mission Perception / FSM / Judge / Logging tick
            if step % mission_stride == 0:
                total_mission_ticks += 1
                dt_m = mission_stride * DT

                own_pkt = own.to_ownship_udp_packet(t_s, f"{fsm.state}")
                r1_dict = rival1.to_rival_dict()
                r2_dict = rival2.to_rival_dict()

                # Compute exact local analytical GT HH projection (or prefer Unreal's GT UDP 5507 if fresh)
                gt_r1 = project_rival_to_imx477(own_pkt, r1_dict)
                gt_r2 = project_rival_to_imx477(own_pkt, r2_dict)
                ugt = shared.get("unreal_gt")
                if (not args.headless) and isinstance(ugt, dict) and (time.perf_counter() - float(shared.get("unreal_gt_wall", -100.0))) < 0.35:
                    for item in ugt.get("rivals", []):
                        if item.get("id") == "rival_1":
                            gt_r1 = item
                        elif item.get("id") == "rival_2":
                            gt_r2 = item

                gt_target = gt_r2 if desired_tid == "rival_2" else gt_r1
                # Keep exact projected Ground Truth out of the visual detector.
                # Server telemetry remains available to the SEARCH/intercept controller;
                # camera detection and AH generation must come from pixels only.
                # Obtain active detection according to selected detector mode (NEVER fake vision!)
                if args.detector == "vision" and not args.headless:
                    vis = shared.get("latest_vision")
                    frame_age = time.perf_counter() - float(shared.get("latest_vision_wall", 0.0))
                    latest_det = vis if (
                        isinstance(vis, DetectionResult)
                        and shared.get("cam_connected", False)
                        and frame_age <= 0.12
                    ) else None
                elif args.detector == "external" and not args.headless:
                    ext = shared.get("external_det")
                    ext_fresh = isinstance(ext, dict) and (time.perf_counter() - float(shared.get("external_det_wall", -100.0))) < 0.5
                    latest_det = parse_external_detection_packet(ext, desired_tid) if ext_fresh else None
                else:
                    # Explicitly labeled ORACLE_BASELINE (for headless 6-DoF control tests & KTR baseline)
                    if gt_target.get("in_fov") and gt_target.get("bbox_max_pct", 0.0) >= 0.8:
                        u0, v0, u1, v1 = [float(x) for x in gt_target["hh_box_uv"]]
                        cx, cy = float(gt_target["center_uv"][0]), float(gt_target["center_uv"][1])
                        latest_det = DetectionResult(
                            detected=True,
                            detector_source="oracle_baseline",
                            target_id=desired_tid,
                            confidence=1.0,
                            latency_ms=0.1,
                            ah_box_uv=(u0, v0, u1, v1),
                            center_uv=(cx, cy),
                            predicted_uv=(cx, cy),
                            vel_uv_per_frame=(0.0, 0.0),
                            err_ex=(cx - 0.5) * 2.0,
                            err_ey=(cy - 0.5) * 2.0,
                            bbox_w_pct=float(gt_target["bbox_w_pct"]),
                            bbox_h_pct=float(gt_target["bbox_h_pct"]),
                            bbox_max_pct=float(gt_target["bbox_max_pct"]),
                            candidate_count=1,
                        )
                    else:
                        latest_det = None

                # Update filtered image-plane derivative at the 25 Hz perception rate
                guidance.update_vision_derivative(dt_m, latest_det)

                det_ok = bool(latest_det and latest_det.detected)
                det_tid = latest_det.target_id if det_ok else desired_tid
                det_ah = latest_det.ah_box_uv if det_ok else (0.0, 0.0, 0.0, 0.0)
                det_sz = latest_det.bbox_max_pct if det_ok else 0.0
                det_src = latest_det.detector_source if latest_det else args.detector

                # Independent Judge evaluates THIS frame's Detector AH vs Ground-Truth HH
                gt_for_det = gt_r2 if det_tid == "rival_2" else gt_r1
                latest_audit = judge.evaluate_frame(
                    dt=dt_m,
                    detected=det_ok,
                    target_id=det_tid,
                    ah_box_uv=det_ah,
                    control_mode=control_mode,
                    gt_rival=gt_for_det,
                    multi_rivals_active=rival2.active,
                )

                # Onboard Mission FSM step (KTR 4.1)
                submitted_pkt = fsm.step(
                    sim_time_sec=t_s,
                    dt=dt_m,
                    detected=det_ok,
                    target_id=det_tid,
                    ah_box_uv=det_ah,
                    bbox_max_pct=det_sz,
                    detector_source=det_src,
                    control_mode=control_mode,
                    available_rivals=available_rivals,
                    server_clock=server_clock,
                )
                if submitted_pkt is not None:
                    judge.audit_submitted_packet(submitted_pkt, multi_rivals_active=rival2.active)
                    print(
                        f"\n[PACKET SENT #{submitted_pkt.packet_id}] t={t_s:.2f}s | target={submitted_pkt.target_id} | "
                        f"src={submitted_pkt.detector_source} | mode={submitted_pkt.control_mode} | "
                        f"judge={submitted_pkt.judge_verdict} ({submitted_pkt.judge_points:+d} pts)"
                    )

                # Push live Detector AH + FSM + Tiled Search state to Unreal UDP 5508
                if tx_sock is not None:
                    det_udp = {
                        "t": round(t_s, 3),
                        "frame_seq": int(shared.get("latest_frame_seq", 0)),
                        "detector_source": det_src,
                        "control_mode": control_mode,
                        "fsm_state": fsm.state,
                        "target_id": det_tid,
                        "last_locked_id": fsm.last_locked_target_id,
                        "server_clock": server_clock,
                        "detected": det_ok,
                        "confidence": round(latest_det.confidence, 3) if det_ok else 0.0,
                        "latency_ms": round(latest_det.latency_ms, 2) if latest_det else 0.0,
                        "ah_box_uv": [round(x, 5) for x in det_ah],
                        "predicted_uv": [round(x, 5) for x in latest_det.predicted_uv] if (det_ok and latest_det.predicted_uv) else None,
                        "err_ex": round(latest_det.err_ex, 4) if det_ok else 0.0,
                        "err_ey": round(latest_det.err_ey, 4) if det_ok else 0.0,
                        "lock_sec": round(fsm.lock_timer_sec, 3),
                        "required_lock_sec": fsm.required_lock_sec,
                        "locks_confirmed": fsm.locks_confirmed,
                        "packet_sent_count": len(fsm.packets_sent),
                        "scan_mode": latest_det.scan_mode if latest_det else "FULL",
                        "scan_grid": list(latest_det.scan_grid) if latest_det else [1, 1],
                        "scan_tile_idx": latest_det.scan_tile_idx if latest_det else -1,
                        "scan_tile_count": latest_det.scan_tile_count if latest_det else 1,
                        "scan_tile_uv": [round(x, 4) for x in latest_det.scan_tile_uv] if latest_det else [0.0, 0.0, 1.0, 1.0],
                    }
                    if det_udp["predicted_uv"] is None:
                        del det_udp["predicted_uv"]
                    tx_sock.sendto(json.dumps(det_udp, separators=(",", ":")).encode("utf-8"), (args.host, args.det_port))

                # Accumulate statistics
                nz_samples.append(own_pkt["nz"])
                if det_ok:
                    detect_frames += 1
                    ex_samples.append(abs(latest_det.err_ex))
                    ey_samples.append(abs(latest_det.err_ey))
                    lat_samples.append(latest_det.latency_ms)
                    cov_samples.append(latest_audit.coverage_pct)
                    iou_samples.append(latest_audit.iou)

                # Write CSV row
                csv_w.writerow({
                    "t_s": f"{t_s:.3f}",
                    "server_clock": server_clock,
                    "scenario": args.scenario,
                    "detector_source": det_src,
                    "control_mode": control_mode,
                    "fsm_state": fsm.state,
                    "target_id": det_tid,
                    "own_n": f"{own_pkt['n']:.3f}",
                    "own_e": f"{own_pkt['e']:.3f}",
                    "own_alt": f"{own_pkt['alt']:.3f}",
                    "own_ias_kmh": f"{own_pkt['ias_kmh']:.2f}",
                    "own_roll": f"{own_pkt['roll']:.2f}",
                    "own_pitch": f"{own_pkt['pitch']:.2f}",
                    "own_yaw": f"{own_pkt['yaw']:.2f}",
                    "own_nz": f"{own_pkt['nz']:.3f}",
                    "cmd_bank": f"{bank_cmd:.2f}",
                    "cmd_pitch": f"{pitch_cmd:.2f}",
                    "cmd_vt": f"{vt_cmd:.2f}",
                    "guidance_mode": guidance.last_cmd["mode"],
                    "r1_n": f"{r1_dict['n']:.3f}",
                    "r1_e": f"{r1_dict['e']:.3f}",
                    "r1_alt": f"{r1_dict['alt']:.3f}",
                    "r1_dist_m": f"{gt_r1['dist_3d']:.2f}",
                    "r1_hh_size_pct": f"{gt_r1['bbox_max_pct']:.2f}",
                    "r1_in_av": int(bool(gt_r1["in_av"])),
                    "r2_active": int(rival2.active),
                    "r2_dist_m": f"{gt_r2['dist_3d']:.2f}",
                    "r2_hh_size_pct": f"{gt_r2['bbox_max_pct']:.2f}",
                    "r2_in_av": int(bool(gt_r2["in_av"])),
                    "det_ok": int(det_ok),
                    "det_conf": f"{latest_det.confidence:.3f}" if det_ok else "0.000",
                    "det_lat_ms": f"{latest_det.latency_ms:.2f}" if det_ok else "0.00",
                    "det_ex": f"{latest_det.err_ex:.4f}" if det_ok else "0.0000",
                    "det_ey": f"{latest_det.err_ey:.4f}" if det_ok else "0.0000",
                    "det_size_pct": f"{det_sz:.2f}",
                    "ah_u0": f"{det_ah[0]:.5f}",
                    "ah_v0": f"{det_ah[1]:.5f}",
                    "ah_u1": f"{det_ah[2]:.5f}",
                    "ah_v1": f"{det_ah[3]:.5f}",
                    "lock_sec": f"{fsm.lock_timer_sec:.3f}",
                    "locks_confirmed": fsm.locks_confirmed,
                    "judge_valid": int(latest_audit.valid_frame),
                    "judge_cov_pct": f"{latest_audit.coverage_pct:.2f}",
                    "judge_iou": f"{latest_audit.iou:.3f}",
                    "judge_valid_sec": f"{latest_audit.continuous_valid_sec:.3f}",
                    "judge_verdict": latest_audit.verdict,
                })

                # Optional competition video frame capture (15-25 FPS with server clock + #FF0000 AH box)
                fresh_camera_frame = (
                    args.detector == "vision"
                    and shared.get("cam_connected", False)
                    and time.perf_counter() - float(shared.get("latest_vision_wall", 0.0)) <= 0.12
                )
                if args.record_video and not args.headless and fresh_camera_frame and isinstance(shared.get("latest_jpeg"), bytes):
                    ann_img = annotate_competition_frame(
                        shared["latest_jpeg"], server_clock, latest_det, fsm.state, fsm.lock_timer_sec
                    )
                    ann_img.save(os.path.join(frames_dir, f"frame_{video_frame_idx:06d}.jpg"), quality=88)
                    video_frame_idx += 1

            # Stream Ownship (UDP 5505) & Rivals (UDP 5509) poses to Unreal at 60-100 Hz
            if tx_sock is not None and (step % send_stride == 0):
                own_pkt = own.to_ownship_udp_packet(t_s, f"{fsm.state}")
                tx_sock.sendto(json.dumps(own_pkt, separators=(",", ":")).encode("utf-8"), (args.host, args.own_port))

                rivals_pkt = {
                    "t": round(t_s, 4),
                    "scenario": args.scenario,
                    "seed": args.seed,
                    "rivals": [rival1.to_rival_dict(), rival2.to_rival_dict()],
                }
                tx_sock.sendto(json.dumps(rivals_pkt, separators=(",", ":")).encode("utf-8"), (args.host, args.rival_port))

                if step % (send_stride * 15) == 0:
                    d_str = f"{latest_det.bbox_max_pct:4.1f}%" if (latest_det and latest_det.detected) else "  -- "
                    j_str = latest_audit.verdict if latest_audit else "INIT"
                    print(
                        f"\r[LOCKON] t={t_s:5.1f}s | {fsm.state:14s} | tgt={desired_tid} | "
                        f"IAS={own_pkt['ias_kmh']:4.1f} km/h | ALT={own_pkt['alt']:5.1f}m | Nz={own_pkt['nz']:4.2f}G | "
                        f"det={d_str} | lock={fsm.lock_timer_sec:3.1f}s ({fsm.locks_confirmed}) | judge={j_str:18s}",
                        end="", flush=True,
                    )

                # Real-time pacing when connected to Unreal
                target_wall = t_wall0 + t_s
                now_w = time.perf_counter()
                if target_wall > now_w:
                    time.sleep(target_wall - now_w)
    except KeyboardInterrupt:
        print("\nStopped by user.")
    finally:
        stop_evt.set()
        csv_f.close()
        if tx_sock is not None:
            tx_sock.close()

    # Optional MP4 assembly via ffmpeg if --record-video was enabled
    video_mp4 = ""
    if args.record_video and video_frame_idx > 15 and shutil.which("ffmpeg"):
        mp4_name = f"1_SAS_Aerospace_{datetime.now().strftime('%d_%m_%Y')}.mp4"
        video_mp4 = os.path.join(sess_dir, mp4_name)
        subprocess.run(
            [
                "ffmpeg", "-y", "-framerate", "25",
                "-i", os.path.join(frames_dir, "frame_%06d.jpg"),
                "-c:v", "libx264", "-pix_fmt", "yuv420p", "-r", "25", video_mp4,
            ],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False,
        )

    summary = {
        "schema_version": 1,
        "session_id": sess_id,
        "map_name": "L_LockOnTest",
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "scenario": args.scenario,
        "detector_mode": args.detector,
        "detector_source": detector_cv.source_name if args.detector == "vision" else args.detector,
        "headless": bool(args.headless),
        "rivals_active": 2 if rival2.active else 1,
        "wind_mps": args.wind_mps,
        "seed": args.seed,
        "duration_sec": args.duration,
        "submit_min_size_pct": args.min_size_pct,
        "fidelity_note": (
            "Ownship and rivals run 200 Hz JSBSim 6-DoF (talon1400.xml, provisional aero/inertia assumptions). "
            "Live visual detector receives image pixels only; 1 Hz server telemetry is used only for SEARCH/intercept. "
            "Judge verification compares Detector AH against Ground-Truth HH under 2026 Sartname 6.1.1. "
            "Lock packets are formed locally by the simulation; packet_delay_ms is local scheduling overrun, "
            "not an external judge/server round-trip measurement."
        ),
        "metrics": {
            "total_mission_ticks": total_mission_ticks,
            "detection_rate_pct": round(100.0 * detect_frames / max(1, total_mission_ticks), 2),
            "mean_abs_ex": round(float(np.mean(ex_samples)), 4) if ex_samples else 0.0,
            "mean_abs_ey": round(float(np.mean(ey_samples)), 4) if ey_samples else 0.0,
            "mean_coverage_pct": round(float(np.mean(cov_samples)), 2) if cov_samples else 0.0,
            "mean_iou": round(float(np.mean(iou_samples)), 3) if iou_samples else 0.0,
            "mean_detector_latency_ms": round(float(np.mean(lat_samples)), 2) if lat_samples else 0.0,
            "max_nz_g": round(max(nz_samples), 3) if nz_samples else 1.0,
            "min_nz_g": round(min(nz_samples), 3) if nz_samples else 1.0,
            "locks_submitted": len(fsm.packets_sent),
            "judge_valid_autonomous_locks": judge.valid_autonomous_locks,
            "judge_valid_manual_locks": judge.valid_manual_locks,
            "judge_false_lock_penalties": judge.false_lock_penalties,
            "judge_max_continuous_valid_sec": round(judge.max_continuous_valid_sec, 3),
            "competition_score_pts": (
                judge.valid_autonomous_locks * 500
                + judge.valid_manual_locks * 50
                - judge.false_lock_penalties * 30
            ),
        },
        "packets": [asdict(p) for p in fsm.packets_sent],
        "video_mp4": video_mp4,
    }
    summary_path = os.path.join(sess_dir, "mission_summary.json")
    with open(summary_path, "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2)

    m = summary["metrics"]
    print(
        f"\n\n=== Mission Complete: {sess_id} ===\n"
        f"  Detection Rate  : {m['detection_rate_pct']:.1f}% | Mean Latency: {m['mean_detector_latency_ms']:.1f} ms\n"
        f"  Centering Error : |ex|={m['mean_abs_ex']:.3f}, |ey|={m['mean_abs_ey']:.3f} | Mean Cov={m['mean_coverage_pct']:.1f}% | Mean IoU={m['mean_iou']:.2f}\n"
        f"  Load Factor Nz  : [{m['min_nz_g']:.2f} G .. {m['max_nz_g']:.2f} G]\n"
        f"  Submitted Locks : {m['locks_submitted']} | Judge Valid Auto: {m['judge_valid_autonomous_locks']} | "
        f"Manual: {m['judge_valid_manual_locks']} | Penalties: {m['judge_false_lock_penalties']}\n"
        f"  Score (Sartname): {m['competition_score_pts']} pts\n"
        f"  Saved Logs      : {sess_dir}"
    )
    return sess_dir


def main():
    p = argparse.ArgumentParser(description="SAS Aerospace Airborne Lock-On Mission Runner (Multi-JSBSim + KTR CV + Judge)")
    p.add_argument(
        "--scenario",
        choices=("tail_chase", "racetrack_patrol", "evasive_weave", "altitude_change", "dual_rival_swap", "manual_mode_rule"),
        default="tail_chase",
    )
    p.add_argument(
        "--detector",
        choices=("vision", "external", "oracle_baseline", "manual"),
        default="vision",
        help="'vision' (live TCP 5510 KTR CV), 'external' (AI team UDP 5512), 'oracle_baseline' (GT baseline), or 'manual'",
    )
    p.add_argument("--rivals", type=int, choices=(1, 2), default=1, help="Number of flying rival UAVs (1=Red, 2=Red+Blue)")
    p.add_argument("--host", default="127.0.0.1", help="Unreal Engine host IP")
    p.add_argument("--own-port", type=int, default=5505, help="Unreal ownship UDP port (default 5505)")
    p.add_argument("--rival-port", type=int, default=5509, help="Unreal multi-rival UDP port (default 5509)")
    p.add_argument("--det-port", type=int, default=5508, help="Unreal detector overlay UDP port (default 5508)")
    p.add_argument("--gt-port", type=int, default=5507, help="Unreal ground-truth broadcast UDP port (default 5507)")
    p.add_argument("--cam-port", type=int, default=5510, help="Unreal IMX477 TCP JPEG camera port (default 5510)")
    p.add_argument("--external-det-port", type=int, default=5512, help="Local UDP port to receive external AI team detections")
    p.add_argument("--wind-mps", type=float, default=0.0, help="Crosswind speed in m/s")
    p.add_argument("--duration", type=float, default=65.0, help="Mission duration in seconds")
    p.add_argument("--hz", type=float, default=80.0, help="Unreal UDP pose stream rate in Hz")
    p.add_argument("--min-size-pct", type=float, default=6.0, help="Onboard lock submission threshold (%% frame; 6.0 recommended)")
    p.add_argument(
        "--tile-grid",
        choices=("off", "2x2", "3x3", "4x3"),
        default="3x3",
        help="Adaptive SAHI tiled search grid when target is lost/distant (off, 2x2=4, 3x3=9, 4x3=12)",
    )
    p.add_argument(
        "--tile-overlap",
        type=float,
        default=0.20,
        help="Fractional overlap between adjacent search tiles (default 0.20 = 20%%)",
    )
    p.add_argument(
        "--tiles-per-frame",
        type=int,
        default=2,
        help="Number of high-res tiles scanned per missed frame (0 = sweep all tiles in one frame)",
    )
    p.add_argument("--seed", type=int, default=42, help="Deterministic random seed")
    p.add_argument("--record-video", action="store_true", help="Record competition-format annotated video frames (+ MP4 via ffmpeg)")
    p.add_argument("--headless", action="store_true", help="Run fast headless 6-DoF verification without Unreal Engine")
    args = p.parse_args()

    if args.headless and args.detector == "vision":
        print("[Note] --headless has no Unreal camera stream; switching detector mode to 'oracle_baseline'.")
        args.detector = "oracle_baseline"

    run_mission(args)


if __name__ == "__main__":
    main()
