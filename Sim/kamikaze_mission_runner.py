#!/usr/bin/env python3
"""
SAS Aerospace — Dedicated Kamikaze (QR Ground-Target Dive) 6-DoF Mission Runner (L_KamikazeTest)

Runs real 200 Hz JSBSim 6-DoF Talon 1400 flight dynamics against:
  - TEKNOFEST 2026 Savasan IHA Sartnamesi §6.2 (2 m x 2 m QR, 45° 3 m shield walls, >= 100 m dive start,
    zero-tolerance AV full-containment in 2 s window, <= 2 s /api/kamikaze_bilgisi packet)
  - SAS Aerospace KTR 2026 §4.2 (Approach -> Dive Align -> 30-45° Dive at 25-30 m/s -> Image-Plane PID
    -> Multi-Frame QR Decode & Checksum -> Gradual G-Limited Pull-Up n ~ 1.93 g, < 2.8 g -> Climb-Out)
  - Optional KTR §5 HSS local avoidance during approach / climb-out (`kamikaze_hss_approach`)

Network Ports (zero conflict with Lock-On or Failsafe):
  - Ownship 6-DoF -> Unreal UDP 5505 (ATalonFlightBridgeActor)
  - Kamikaze HUD & State -> Unreal UDP 5513 (ATalonKamikazeMissionManager)
  - Raw IMX477 Camera Stream <- Unreal TCP 5510 (ATalonCameraStreamActor)
  - External AI/QR Detector <- UDP 5514 (--detector external)
  - Ground-Truth QR Projections <- Unreal UDP 5515 (independent judge audit only; NEVER fed to detector)

Examples:
  ./Sim/run_kamikaze_mission.sh
  ./Sim/run_kamikaze_mission.sh --scenario kamikaze_open_runway
  ./Sim/run_kamikaze_mission.sh --scenario kamikaze_crosswind --wind-mps 4.0
  ./Sim/run_kamikaze_mission.sh --scenario kamikaze_hss_approach
  ./Sim/run_kamikaze_mission.sh --detector external --external-det-port 5514
  Sim/.venv/bin/python Sim/kamikaze_mission_runner.py --headless --scenario kamikaze_standard_dive
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import os
import random
import socket
import struct
import sys
import threading
import time
import urllib.error
import urllib.request
from dataclasses import asdict
from datetime import datetime, timezone
from typing import Dict, List, Optional, Tuple

import numpy as np

SIM_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(SIM_DIR)
sys.path.insert(0, SIM_DIR)

from lockon_mission_runner import (
    CAM_DIST_K1,
    CAM_DIST_SCALE,
    CAM_MOUNT_FWD_M,
    CAM_MOUNT_PITCH_DEG,
    CAM_PREWARP_HFOV_DEG,
    CAM_SENSOR_ASPECT,
    DT,
    EARTH_R_M,
    FPS_TO_MPS,
    RAD_TO_DEG,
    TJPG_HEADER_FMT,
    TJPG_HEADER_SIZE,
    TalonJsbsimAircraft,
    _solve_inverse_radial,
    clamp,
    wrap_deg,
)
from hss_engine import HssZoneSpec, KtrHssAvoidanceController
from qr_codec import (
    KamikazeQrDetector,
    QrDetectionResult,
    compute_homography,
    render_qr_image,
)
from kamikaze_judge import (
    AV_U_MAX,
    AV_U_MIN,
    AV_V_MAX,
    AV_V_MIN,
    DEFAULT_FLOOR_ALT_M,
    DEFAULT_PULLUP_ALT_M,
    KTR_MAX_STRUCTURAL_G,
    MIN_DIVE_START_ALT_M,
    QR_HALF_M,
    QR_SIZE_M,
    KamikazeFrameAudit,
    KamikazeJudgeEvaluator,
    KamikazePacket,
    KamikazeStateMachine,
    check_bbox_fully_in_av,
    check_corners_fully_in_av,
    check_qr_45deg_wall_visibility,
    format_server_clock_str,
)

# Default QR ground target position in L_KamikazeTest (natural grass field)
DEFAULT_QR_NORTH_M = 280.0
DEFAULT_QR_EAST_M = 0.0
DEFAULT_QR_TEXT = "milliTeknoloji"
DEFAULT_QR_QUIET_MODULES = 2
# IMX477 2048x1536 1:1 central sensor ROI crop / 6mm Kamikaze lens mode (76 deg rectilinear HFOV,
# preserving the 12.3 MP 4056x3040 IMX477 native angular pixel density without wide-angle barrel blur).
KAMIKAZE_CAM_HFOV_DEG = 76.0


# ============================================================================
# Exact IMX477 Ground QR 4-Corner Projection (Independent GT & Synthetic Render)
# ============================================================================
def project_qr_to_imx477(
    own_state: dict,
    qr_n_m: float,
    qr_e_m: float,
    walls_enabled: bool = True,
) -> dict:
    """
    Analytical IMX477 projection of the 2.0 m x 2.0 m horizontal ground QR plate
    at (qr_n_m, qr_e_m, z=0.06 m), matching L_KamikazeTest's -10 deg nose camera (76 deg HFOV rectilinear).
    """
    roll = math.radians(own_state["roll"])
    pitch = math.radians(own_state["pitch"])
    yaw = math.radians(own_state["yaw"])

    cy, sy = math.cos(yaw), math.sin(yaw)
    cp, sp = math.cos(pitch), math.sin(pitch)
    cr, sr = math.cos(roll), math.sin(roll)

    fwd = np.array([cp * cy, cp * sy, sp], dtype=np.float64)
    right = np.array([-cr * sy + sr * sp * cy, cr * cy + sr * sp * sy, -sr * cp], dtype=np.float64)
    up = np.array([-sr * sy - cr * sp * cy, sr * cy - cr * sp * sy, cr * cp], dtype=np.float64)

    cp_c = math.cos(math.radians(CAM_MOUNT_PITCH_DEG))
    sp_c = math.sin(math.radians(CAM_MOUNT_PITCH_DEG))
    cam_fwd = cp_c * fwd + sp_c * up
    cam_right = right
    cam_up = -sp_c * fwd + cp_c * up

    own_pos = np.array([own_state["n"], own_state["e"], own_state["alt"]], dtype=np.float64)
    cam_pos = own_pos + fwd * CAM_MOUNT_FWD_M

    tan_hh = math.tan(math.radians(KAMIKAZE_CAM_HFOV_DEG * 0.5))
    tan_hv = tan_hh / CAM_SENSOR_ASPECT

    def proj_pt(w_pt: np.ndarray) -> Tuple[bool, float, float]:
        d = w_pt - cam_pos
        lx = float(np.dot(d, cam_fwd))
        ly = float(np.dot(d, cam_right))
        lz = float(np.dot(d, cam_up))
        if lx <= 0.25:
            return False, -1.0, -1.0
        wx = (ly / lx) / tan_hh
        wy = (-lz / lx) / tan_hv
        du = wx * 0.5 + 0.5
        dv = wy * 0.5 + 0.5
        return True, du, dv

    # 4 corners of the 2 m x 2 m QR plate in world (N, E, Up) [NW, NE, SE, SW]
    qr_z = 0.05
    corners_w = [
        np.array([qr_n_m + QR_HALF_M, qr_e_m - QR_HALF_M, qr_z], dtype=np.float64),
        np.array([qr_n_m + QR_HALF_M, qr_e_m + QR_HALF_M, qr_z], dtype=np.float64),
        np.array([qr_n_m - QR_HALF_M, qr_e_m + QR_HALF_M, qr_z], dtype=np.float64),
        np.array([qr_n_m - QR_HALF_M, qr_e_m - QR_HALF_M, qr_z], dtype=np.float64),
    ]
    center_w = np.array([qr_n_m, qr_e_m, qr_z], dtype=np.float64)
    slant_range_m = float(np.linalg.norm(center_w - cam_pos))

    all_clear, vis_frac, elev_deg = check_qr_45deg_wall_visibility(
        float(cam_pos[0]), float(cam_pos[1]), float(cam_pos[2]),
        qr_n_m, qr_e_m, walls_enabled=walls_enabled,
    )

    c_ok, cu, cv = proj_pt(center_w)
    corners_uv: List[Tuple[float, float]] = []
    all_front = True
    for pt in corners_w:
        ok, u, v = proj_pt(pt)
        if not ok:
            all_front = False
        corners_uv.append((u, v))

    in_frame = False
    fully_in_av = False
    bbox_uv = (0.0, 0.0, 0.0, 0.0)
    w_pct = h_pct = 0.0
    if all_front:
        us = [p[0] for p in corners_uv]
        vs = [p[1] for p in corners_uv]
        u0, u1 = min(us), max(us)
        v0, v1 = min(vs), max(vs)
        in_frame = (u1 >= 0.0 and u0 <= 1.0 and v1 >= 0.0 and v0 <= 1.0)
        bbox_uv = (clamp(u0, 0.0, 1.0), clamp(v0, 0.0, 1.0), clamp(u1, 0.0, 1.0), clamp(v1, 0.0, 1.0))
        w_pct = max(0.0, bbox_uv[2] - bbox_uv[0]) * 100.0
        h_pct = max(0.0, bbox_uv[3] - bbox_uv[1]) * 100.0
        fully_in_av = check_corners_fully_in_av(corners_uv)

    return {
        "source": "ground_truth_oracle",
        "slant_range_m": slant_range_m,
        "elevation_deg": elev_deg,
        "all_corners_clear": all_clear,
        "visible_fraction": vis_frac,
        "in_frame": in_frame,
        "fully_in_av": fully_in_av,
        "center_uv": (cu, cv) if c_ok else (0.5, 0.5),
        "corners_uv": corners_uv if all_front else [],
        "bbox_uv": bbox_uv,
        "w_pct": w_pct,
        "h_pct": h_pct,
    }


def render_synthetic_imx477_qr_frame(
    gt_proj: dict,
    qr_rgb_tex: np.ndarray,
    width: int = 2560,
    height: int = 1920,
    occlude_qr: bool = False,
    rng: Optional[np.random.Generator] = None,
    base_bg: Optional[np.ndarray] = None,
) -> np.ndarray:
    """
    Render a realistic synthetic IMX477 camera frame (runway + perspective-warped 2m x 2m QR)
    for headless verification so even headless tests execute the REAL pixel QR decoder
    (zero oracle cheating!). Respects 45-degree shield wall occlusion honestly.
    """
    if base_bg is not None:
        img = base_bg.copy()
    else:
        img = np.full((height, width, 3), (146, 138, 120), dtype=np.uint8)
        rw0, rw1 = int(width * 0.28), int(width * 0.72)
        img[:, rw0:rw1] = (170, 166, 156)
        img[: int(height * 0.08), :] = (195, 212, 232)

    if occlude_qr or not gt_proj["in_frame"] or len(gt_proj["corners_uv"]) < 4:
        return img

    # If 45° shield walls physically occlude the QR (< 95% visible), do NOT render an unobstructed QR!
    if not gt_proj["all_corners_clear"]:
        return img

    dst_quad = np.array(
        [[u * width, v * height] for (u, v) in gt_proj["corners_uv"]],
        dtype=np.float64,
    )
    x0 = max(0, int(math.floor(dst_quad[:, 0].min())) - 2)
    x1 = min(width - 1, int(math.ceil(dst_quad[:, 0].max())) + 2)
    y0 = max(0, int(math.floor(dst_quad[:, 1].min())) - 2)
    y1 = min(height - 1, int(math.ceil(dst_quad[:, 1].max())) + 2)
    if (x1 - x0) < 4 or (y1 - y0) < 4:
        return img

    tex_h, tex_w = qr_rgb_tex.shape[:2]
    src_quad = np.array([[0, 0], [tex_w - 1, 0], [tex_w - 1, tex_h - 1], [0, tex_h - 1]], dtype=np.float64)
    H_inv = compute_homography(dst_quad, src_quad)
    if H_inv is None:
        return img

    yy, xx = np.mgrid[y0:y1 + 1, x0:x1 + 1]
    w_h = H_inv[2, 0] * xx + H_inv[2, 1] * yy + H_inv[2, 2]
    valid_w = np.abs(w_h) > 1e-9
    sx = np.where(valid_w, (H_inv[0, 0] * xx + H_inv[0, 1] * yy + H_inv[0, 2]) / np.where(valid_w, w_h, 1.0), -1.0)
    sy = np.where(valid_w, (H_inv[1, 0] * xx + H_inv[1, 1] * yy + H_inv[1, 2]) / np.where(valid_w, w_h, 1.0), -1.0)
    mask = (sx >= 0.0) & (sx <= tex_w - 1.001) & (sy >= 0.0) & (sy <= tex_h - 1.001)
    if np.any(mask):
        ix = sx[mask].astype(np.int32)
        iy = sy[mask].astype(np.int32)
        img[yy[mask], xx[mask]] = qr_rgb_tex[iy, ix]

    if rng is not None:
        # Realistic subtle sensor photon noise on ROI only (fast)
        roi = img[y0:y1 + 1, x0:x1 + 1].astype(np.int16)
        roi += rng.integers(-5, 6, size=roi.shape)
        img[y0:y1 + 1, x0:x1 + 1] = np.clip(roi, 0, 255).astype(np.uint8)
    return img


# ============================================================================
# Live TCP 5510 Camera Stream Receiver + External UDP 5514 / GT UDP 5515 Listeners
# ============================================================================
class LiveCameraStreamClient:
    """
    Non-blocking background TCP 5510 JPEG receiver + asynchronous QR detector worker.
    Decouples vision latency completely from the 200 Hz JSBSim 6-DoF flight loop so
    real-time flight streaming to Unreal Engine 5.7 NEVER stalls!
    """

    def __init__(self, host: str = "127.0.0.1", port: int = 5510, qr_detector: Optional[KamikazeQrDetector] = None, debug_dir: Optional[str] = None) -> None:
        self.host = host
        self.port = port
        self._qr_detector = qr_detector
        self._debug_dir = debug_dir
        self._debug_saved = 0
        self._lock = threading.Lock()
        self._latest_jpeg: Optional[bytes] = None
        self._latest_seq: int = 0
        self._latest_det: Optional[QrDetectionResult] = None
        self._latest_det_seq: int = 0
        self._connected: bool = False
        self._stop = threading.Event()
        self._rx_thread = threading.Thread(target=self._run_rx, daemon=True)
        self._det_thread = threading.Thread(target=self._run_detect, daemon=True)

    def start(self) -> None:
        self._rx_thread.start()
        if self._qr_detector is not None:
            self._det_thread.start()

    def stop(self) -> None:
        self._stop.set()

    def get_latest_detection(self) -> Tuple[bool, int, Optional[QrDetectionResult]]:
        with self._lock:
            return self._connected, self._latest_det_seq, self._latest_det

    @staticmethod
    def _recv_exact(sock: socket.socket, n: int) -> Optional[bytes]:
        buf = bytearray()
        while len(buf) < n:
            chunk = sock.recv(n - len(buf))
            if not chunk:
                return None
            buf.extend(chunk)
        return bytes(buf)

    def _run_rx(self) -> None:
        while not self._stop.is_set():
            sock: Optional[socket.socket] = None
            try:
                sock = socket.create_connection((self.host, self.port), timeout=1.5)
                sock.settimeout(2.0)
                with self._lock:
                    self._connected = True
                while not self._stop.is_set():
                    hdr = self._recv_exact(sock, TJPG_HEADER_SIZE)
                    if hdr is None:
                        break
                    magic, seq, _ts, _w, _h, jpeg_size, _flags = struct.unpack(TJPG_HEADER_FMT, hdr)
                    if magic != b"TJPG" or jpeg_size <= 0 or jpeg_size > 16_000_000:
                        break
                    payload = self._recv_exact(sock, jpeg_size)
                    if payload is None:
                        break
                    with self._lock:
                        self._latest_jpeg = payload
                        self._latest_seq = seq
            except Exception:
                time.sleep(0.35)
            finally:
                with self._lock:
                    self._connected = False
                if sock is not None:
                    try:
                        sock.close()
                    except Exception:
                        pass

    def _run_detect(self) -> None:
        last_proc_seq = -1
        while not self._stop.is_set():
            with self._lock:
                seq = self._latest_seq
                jpeg = self._latest_jpeg
            if jpeg is None or seq == last_proc_seq:
                time.sleep(0.01)
                continue
            last_proc_seq = seq
            try:
                res = self._qr_detector.detect_jpeg(jpeg)  # type: ignore[union-attr]
                if self._debug_dir and res.detected and self._debug_saved < 4:
                    self._debug_saved += 1
                    tag = "dec" if res.decoded else "trk"
                    out_p = os.path.join(self._debug_dir, f"live_qr_{self._debug_saved:02d}_{tag}.jpg")
                    with open(out_p, "wb") as df:
                        df.write(jpeg)
                with self._lock:
                    self._latest_det = res
                    self._latest_det_seq = seq
            except Exception:
                pass


class ExternalQrDetectorReceiver:
    """UDP 5514 receiver allowing the AI team to inject external OpenCV/YOLO QR detections."""

    def __init__(self, port: int = 5514) -> None:
        self.port = port
        self._sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self._sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._sock.bind(("0.0.0.0", port))
        self._sock.setblocking(False)
        self._last_rx_time = -100.0
        self._rx_seq = 0
        self._latest: Optional[QrDetectionResult] = None

    def poll(self, now_wall: float) -> Tuple[int, Optional[QrDetectionResult]]:
        while True:
            try:
                data, _ = self._sock.recvfrom(8192)
            except BlockingIOError:
                break
            except Exception:
                break
            try:
                msg = json.loads(data.decode("utf-8"))
                det = bool(msg.get("detected", False))
                dec = bool(msg.get("decoded", False))
                txt = str(msg.get("qr_text", ""))
                box = msg.get("bbox_uv", [0.0, 0.0, 0.0, 0.0])
                u0, v0, u1, v1 = float(box[0]), float(box[1]), float(box[2]), float(box[3])
                raw_c = msg.get("corners_uv", [])
                if len(raw_c) >= 4:
                    corners = [(float(p[0]), float(p[1])) for p in raw_c[:4]]
                else:
                    corners = [(u0, v0), (u1, v0), (u1, v1), (u0, v1)]
                cx = 0.5 * (u0 + u1)
                cy = 0.5 * (v0 + v1)
                wp = max(0.0, u1 - u0) * 100.0
                hp = max(0.0, v1 - v0) * 100.0
                self._latest = QrDetectionResult(
                    detected=det,
                    decoded=dec,
                    qr_text=txt,
                    detector_source=str(msg.get("detector_source", "external_qr")),
                    confidence=float(msg.get("confidence", 0.9 if det else 0.0)),
                    latency_ms=float(msg.get("latency_ms", 0.0)),
                    bbox_uv=(u0, v0, u1, v1),
                    corners_uv=corners,
                    center_uv=(cx, cy),
                    err_ex=(cx - 0.5) * 2.0,
                    err_ey=(cy - 0.5) * 2.0,
                    bbox_w_pct=wp,
                    bbox_h_pct=hp,
                    area_pct=wp * hp / 100.0,
                    candidate_count=1 if det else 0,
                )
                self._last_rx_time = now_wall
                msg_fid = msg.get("frame_id")
                if isinstance(msg_fid, int) and msg_fid >= 0:
                    self._rx_seq = msg_fid
                else:
                    self._rx_seq += 1
            except Exception:
                continue

        if self._latest is not None and (now_wall - self._last_rx_time) <= 0.6:
            return self._rx_seq, self._latest
        return self._rx_seq, None

    def close(self) -> None:
        try:
            self._sock.close()
        except Exception:
            pass


# ============================================================================
# Dedicated 6-DoF Kamikaze Dive & Gradual G-Limited Pull-Up Controller (KTR 4.2)
# ============================================================================
class KamikazeFlightController:
    """
    Controls TalonJsbsimAircraft through:
      - Approach & wind-aligned dive corridor setup (115 m AGL)
      - Controlled 30-42 deg dive with operational speed cap 25-30 m/s (KTR 4.2.2)
      - Image-plane PID visual servoing (ex, ey) keeping QR centered in AV (KTR 4.2.3)
      - Gradual G-limited pull-up targeting n ~ 1.93 g, strictly < 2.8 g (KTR 4.2.4 & 8.3.4)
      - Safe climb-out back to >= 105 m AGL cruise & loiter
    """

    def __init__(self, pullup_max_g: float = 2.25) -> None:
        self.pullup_max_g = float(pullup_max_g)
        self.ex_int = 0.0
        self.ey_int = 0.0
        self.prev_ex = 0.0
        self.prev_ey = 0.0
        self.theta_cmd_filtered = 1.5
        self.theta_int = 0.0

    def step_attitude_dive(
        self,
        own: TalonJsbsimAircraft,
        phi_cmd: float,
        theta_cmd: float,
        vt_cmd: float,
        *,
        max_bank_deg: float = 32.0,
        max_pitch_rate_dps: float = 28.0,
        throttle_override: Optional[float] = None,
    ) -> None:
        """
        6-DoF damped attitude + G-load-guarded airspeed controller for steep Kamikaze dives
        and smooth pull-up maneuvers on Talon 1400 JSBSim.
        """
        vt_mps = own.fdm["velocities/vt-fps"] * FPS_TO_MPS
        phi_deg = own.fdm["attitude/phi-deg"]
        theta_deg = own.fdm["attitude/theta-deg"]
        p_dps = own.fdm["velocities/p-rad_sec"] * RAD_TO_DEG
        q_dps = own.fdm["velocities/q-rad_sec"] * RAD_TO_DEG
        r_dps = own.fdm["velocities/r-rad_sec"] * RAD_TO_DEG
        beta_deg = own.fdm["aero/beta-deg"]
        nz_g = -own.fdm["accelerations/n-pilot-z-norm"]

        phi_cmd = clamp(phi_cmd, -max_bank_deg, max_bank_deg)
        theta_cmd = clamp(theta_cmd, -44.0, 22.0)

        # Rate-limit pitch command smoothly so pull-up load factor stays near KTR 4.2.4 (~1.93 g)
        max_dtheta = max_pitch_rate_dps * DT
        self.theta_cmd_filtered += clamp(theta_cmd - self.theta_cmd_filtered, -max_dtheta, max_dtheta)

        # Active G-load limiter (KTR 4.2.4 & 8.3.4: prevent structural > 2.8 g spike during high-speed pull-up)
        eff_theta_cmd = self.theta_cmd_filtered
        g_limiting = False
        if nz_g > self.pullup_max_g and eff_theta_cmd > theta_deg:
            g_limiting = True
            g_excess = nz_g - self.pullup_max_g
            eff_theta_cmd = max(theta_deg - 2.0, eff_theta_cmd - 12.0 * g_excess)

        # Pitch trim integrator eliminates steady-state pitch sag at 26-30 m/s dive speeds
        # so the aircraft actually tracks -36..-41 deg dives instead of sagging at -32 deg!
        pitch_err = eff_theta_cmd - theta_deg
        if not g_limiting:
            self.theta_int = clamp(self.theta_int + pitch_err * 0.018 * DT, -0.45, 0.45)
        else:
            self.theta_int *= 0.96

        # Dynamic-pressure-scaled elevator gain (prevents excessive G spike at 26-30 m/s dive speed!)
        q_scale = clamp((17.0 / max(14.0, vt_mps)) ** 1.35, 0.38, 1.15)
        ail_cmd = clamp((0.042 * (phi_cmd - phi_deg) - 0.016 * p_dps) * q_scale, -0.78, 0.78)
        elev_cmd = clamp((-0.052 * pitch_err - self.theta_int + 0.022 * q_dps) * q_scale, -0.82, 0.82)
        rud_cmd = clamp(+0.018 * r_dps + 0.028 * beta_deg, -0.35, 0.35)

        own.fdm["fcs/aileron-cmd-norm"] = ail_cmd
        own.fdm["fcs/elevator-cmd-norm"] = elev_cmd
        own.fdm["fcs/rudder-cmd-norm"] = rud_cmd

        if throttle_override is not None:
            thr_cmd = clamp(throttle_override, 0.0, 0.95)
        else:
            vt_err = vt_cmd - vt_mps
            own.vt_int = clamp(own.vt_int + vt_err * 0.12 * DT, -0.35, 0.35)
            # Cut motor to idle during steep dive so airspeed stays safely in 25-29 m/s band
            if theta_deg < -12.0 and vt_mps > 22.0:
                thr_cmd = 0.0
            else:
                thr_cmd = clamp(0.24 + 0.12 * vt_err + own.vt_int + 0.016 * max(0.0, eff_theta_cmd), 0.0, 0.92)
        own.fdm["fcs/throttle-cmd-norm"] = thr_cmd
        own.fdm.run()

    def compute_visual_pid(self, ex: float, ey: float, dt_vis: float) -> Tuple[float, float]:
        """KTR §4.2.3 image-plane PID controller returning (delta_hdg_deg, delta_pitch_deg)."""
        dt_s = max(0.01, dt_vis)
        self.ex_int = clamp(self.ex_int + ex * dt_s, -0.5, 0.5)
        self.ey_int = clamp(self.ey_int + ey * dt_s, -0.5, 0.5)
        dex = clamp((ex - self.prev_ex) / dt_s, -3.0, 3.0)
        dey = clamp((ey - self.prev_ey) / dt_s, -3.0, 3.0)
        self.prev_ex = ex
        self.prev_ey = ey

        # Positive ex (target right) -> steer right; positive ey (target lower in frame) -> pitch nose down slightly
        d_hdg = clamp(16.0 * ex + 2.5 * self.ex_int + 1.8 * dex, -14.0, 14.0)
        d_pitch = clamp(-14.0 * ey - 2.0 * self.ey_int - 1.5 * dey, -10.0, 10.0)
        return d_hdg, d_pitch


# ============================================================================
# Scenario Configurations
# ============================================================================
def build_kamikaze_scenario_config(scenario: str) -> dict:
    """Return deterministic scenario parameters (initial pose, QR target, 45° walls, optional HSS)."""
    cfg = {
        "scenario": scenario,
        "qr_n_m": DEFAULT_QR_NORTH_M,
        "qr_e_m": DEFAULT_QR_EAST_M,
        "qr_text": DEFAULT_QR_TEXT,
        "walls_enabled": True,
        "init_n_m": -80.0,
        "init_e_m": 0.0,
        "init_alt_m": 118.0,
        "init_hdg_deg": 0.0,
        "dive_entry_dist_m": 178.0,
        "dive_pitch_deg": -37.0,
        "pullup_alt_m": 45.0,
        "allow_below_100m_start": False,
        "occlude_qr_in_headless": False,
        "hss_zones": [],
    }
    if scenario == "kamikaze_open_runway":
        cfg["walls_enabled"] = False
        cfg["dive_entry_dist_m"] = 182.0
        cfg["dive_pitch_deg"] = -35.0
        cfg["pullup_alt_m"] = 45.0
    elif scenario == "kamikaze_crosswind":
        cfg["walls_enabled"] = True
        cfg["init_e_m"] = -18.0  # Slight lateral offset + 4 m/s crosswind to test visual+lateral alignment
        cfg["dive_entry_dist_m"] = 178.0
        cfg["pullup_alt_m"] = 45.0
    elif scenario == "kamikaze_hss_approach":
        cfg["walls_enabled"] = True
        cfg["init_n_m"] = -160.0
        cfg["init_e_m"] = -25.0
        cfg["init_alt_m"] = 122.0
        cfg["dive_entry_dist_m"] = 178.0
        cfg["pullup_alt_m"] = 45.0
        # Active HSS zone positioned slightly west of approach path -> aircraft avoids via KTR §5, then lines up & dives!
        cfg["hss_zones"] = [
            HssZoneSpec(
                zone_id="hss_k1",
                center_n_m=-35.0,
                center_e_m=-58.0,
                radius_m=46.0,
                pre_warning_sec=0.0,
                activate_sec=1.0,
                deactivate_sec=120.0,
                zone_type="HSS",
            ),
            HssZoneSpec(
                zone_id="hss_k2",
                center_n_m=430.0,
                center_e_m=85.0,
                radius_m=52.0,
                pre_warning_sec=0.0,
                activate_sec=2.0,
                deactivate_sec=120.0,
                zone_type="HSS",
            ),
        ]
    elif scenario == "kamikaze_low_alt_abort":
        # Deliberate safety test: QR is unreadable/covered -> aircraft MUST trigger automatic pull-up
        # without terrain impact and without sending a false Kamikaze packet!
        cfg["walls_enabled"] = True
        cfg["occlude_qr_in_headless"] = True
        cfg["pullup_alt_m"] = 45.0
    return cfg


def post_kamikaze_packet_http(server_url: str, pkt: KamikazePacket, timeout_sec: float = 1.5) -> Tuple[float, Optional[int], str]:
    """
    Send the exact TEKNOFEST 2026 §6.2 JSON payload to /api/kamikaze_bilgisi over HTTP POST
    and measure actual wall-clock round-trip latency (ms).
    """
    body = json.dumps({
        "kamikazeBaslangicZamani": pkt.kamikazeBaslangicZamani,
        "kamikazeBitisZamani": pkt.kamikazeBitisZamani,
        "qrMetni": pkt.qrMetni,
    }).encode("utf-8")
    req = urllib.request.Request(
        server_url,
        data=body,
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    t0 = time.perf_counter()
    try:
        with urllib.request.urlopen(req, timeout=timeout_sec) as resp:
            status = int(resp.status)
            resp_txt = resp.read(512).decode("utf-8", errors="replace")
            dt_ms = (time.perf_counter() - t0) * 1000.0
            return dt_ms, status, resp_txt
    except urllib.error.HTTPError as exc:
        dt_ms = (time.perf_counter() - t0) * 1000.0
        return dt_ms, int(exc.code), str(exc.reason)
    except Exception as exc:
        dt_ms = (time.perf_counter() - t0) * 1000.0
        return dt_ms, None, str(exc)


# ============================================================================
# Main Runner
# ============================================================================
def run_kamikaze_mission(
    scenario: str = "kamikaze_standard_dive",
    duration_sec: float = 42.0,
    wind_mps: float = 1.5,
    seed: int = 42,
    detector_mode: str = "vision",
    qr_text: str = DEFAULT_QR_TEXT,
    headless: bool = False,
    ue_host: str = "127.0.0.1",
    ownship_port: int = 5505,
    kamikaze_port: int = 5513,
    cam_port: int = 5510,
    external_det_port: int = 5514,
    server_url: Optional[str] = None,
    floor_alt_m: float = DEFAULT_FLOOR_ALT_M,
    pullup_alt_override_m: Optional[float] = None,
    log_root: Optional[str] = None,
) -> Tuple[dict, str]:
    rng = np.random.default_rng(seed)
    cfg = build_kamikaze_scenario_config(scenario)
    if qr_text:
        cfg["qr_text"] = qr_text
    if pullup_alt_override_m is not None:
        cfg["pullup_alt_m"] = float(pullup_alt_override_m)
    if scenario == "kamikaze_crosswind" and wind_mps < 3.5:
        wind_mps = 4.0

    ts_str = datetime.now().strftime("%Y%m%d_%H%M%S")
    log_root = log_root or os.path.join(ROOT, "Saved", "KamikazeMissionLogs")
    session_name = f"kamikaze_{scenario}_{detector_mode}_seed{seed}_{ts_str}"
    session_dir = os.path.join(log_root, session_name)
    os.makedirs(session_dir, exist_ok=True)

    qr_n_m = float(cfg["qr_n_m"])
    qr_e_m = float(cfg["qr_e_m"])
    walls_enabled = bool(cfg["walls_enabled"])
    expected_qr_text = str(cfg["qr_text"])
    hss_zones: List[HssZoneSpec] = list(cfg["hss_zones"])

    # Pre-render the real ISO 18004 QR image texture & reusable background for headless optical synthesis
    qr_pil, _ = render_qr_image(expected_qr_text, size_px=512, quiet_modules=DEFAULT_QR_QUIET_MODULES, ec_level="M")
    qr_rgb_tex = np.asarray(qr_pil, dtype=np.uint8)
    headless_bg = None
    if headless:
        headless_bg = np.full((1536, 2048, 3), (118, 134, 96), dtype=np.uint8)
        headless_bg[:int(1536 * 0.08), :] = (195, 212, 232)

    own = TalonJsbsimAircraft(
        aircraft_id="ownship",
        init_n_m=float(cfg["init_n_m"]),
        init_e_m=float(cfg["init_e_m"]),
        init_alt_m=float(cfg["init_alt_m"]),
        init_hdg_deg=float(cfg["init_hdg_deg"]),
        init_speed_mps=17.2,
        wind_east_mps=wind_mps,
    )

    fctl = KamikazeFlightController(pullup_max_g=2.22)
    hss_avoider = KtrHssAvoidanceController(safety_margin_m=58.0, pre_warn_lookahead_sec=8.0, geofence_margin_m=45.0)
    fsm = KamikazeStateMachine(
        expected_qr_text=expected_qr_text,
        consecutive_reads_required=2,
        pullup_alt_m=float(cfg["pullup_alt_m"]),
        min_dive_start_alt_m=MIN_DIVE_START_ALT_M,
        climb_target_alt_m=105.0,
    )
    judge = KamikazeJudgeEvaluator(
        expected_qr_text=expected_qr_text,
        floor_alt_m=float(floor_alt_m),
        max_structural_g=KTR_MAX_STRUCTURAL_G,
    )
    qr_detector = KamikazeQrDetector(quiet_modules=DEFAULT_QR_QUIET_MODULES)

    # Mock /api/qr_koordinati message (per KTR §4.2.5)
    qr_lat = own.lat0 + math.degrees(qr_n_m / EARTH_R_M)
    qr_lon = own.lon0 + math.degrees(qr_e_m / (EARTH_R_M * math.cos(math.radians(own.lat0))))
    mock_qr_api_coord = {
        "source": "mock_competition_server",
        "endpoint": "/api/qr_koordinati",
        "qrEnlem": round(qr_lat, 7),
        "qrBoylam": round(qr_lon, 7),
        "qrNorthM": qr_n_m,
        "qrEastM": qr_e_m,
    }

    udp_sock: Optional[socket.socket] = None
    cam_client: Optional[LiveCameraStreamClient] = None
    ext_rx: Optional[ExternalQrDetectorReceiver] = None

    if not headless:
        udp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        if detector_mode == "vision":
            cam_client = LiveCameraStreamClient(host=ue_host, port=cam_port, qr_detector=qr_detector, debug_dir=session_dir)
            cam_client.start()
        elif detector_mode == "external":
            ext_rx = ExternalQrDetectorReceiver(port=external_det_port)

    csv_path = os.path.join(session_dir, "telemetry.csv")
    events_path = os.path.join(session_dir, "events.jsonl")
    summary_path = os.path.join(session_dir, "summary.json")

    csv_fields = [
        "t", "server_clock", "fsm_state", "control_mode",
        "n", "e", "alt", "vt_mps", "roll", "pitch", "yaw", "nz",
        "ail", "elev", "rud", "thr",
        "horiz_dist_m", "slant_range_m", "elev_deg",
        "walls_enabled", "gt_in_frame", "gt_clear", "gt_vis_frac", "gt_full_av",
        "det_source", "det_detected", "det_decoded", "det_qr_text", "det_full_av",
        "det_ex", "det_ey", "det_w_pct", "det_h_pct", "det_latency_ms",
        "valid_reads", "hss_violation_sec", "score",
    ]
    csv_f = open(csv_path, "w", newline="", encoding="utf-8")
    csv_writer = csv.DictWriter(csv_f, fieldnames=csv_fields)
    csv_writer.writeheader()
    events_f = open(events_path, "w", encoding="utf-8")

    def log_event(t_s: float, ev_type: str, details: dict) -> None:
        events_f.write(json.dumps({
            "t": round(t_s, 3),
            "server_clock": format_server_clock_str(t_s),
            "event": ev_type,
            **details,
        }) + "\n")

    log_event(0.0, "QR_COORDINATE_RECEIVED", mock_qr_api_coord)

    # Vision cadence: 25 Hz (every 8 JSBSim 200 Hz steps)
    vis_stride = 8
    dt_vis = vis_stride * DT  # 0.04 s
    n_steps = int(round(duration_sec / DT))
    last_cam_seq = -1
    last_det = QrDetectionResult(
        detected=False, decoded=False, qr_text="", detector_source="none",
        confidence=0.0, latency_ms=0.0, bbox_uv=(0.0, 0.0, 0.0, 0.0),
        corners_uv=[], center_uv=(0.5, 0.5), err_ex=0.0, err_ey=0.0,
        bbox_w_pct=0.0, bbox_h_pct=0.0, area_pct=0.0, candidate_count=0,
    )
    prev_fsm_state = fsm.state
    vis_hdg_bias_deg = 0.0
    vis_pitch_bias_deg = 0.0
    last_consumed_cam_seq = -1
    last_consumed_ext_seq = -1
    synth_frame_seq = 0
    wall_t0 = time.perf_counter()

    try:
        for step in range(n_steps):
            t_s = step * DT
            n, e, alt = own.get_local_pos()
            vt_mps = own.fdm["velocities/vt-fps"] * FPS_TO_MPS
            vn_mps = own.fdm["velocities/v-north-fps"] * FPS_TO_MPS
            ve_mps = own.fdm["velocities/v-east-fps"] * FPS_TO_MPS
            psi_deg = own.fdm["attitude/psi-deg"]
            track_deg = wrap_deg(math.degrees(math.atan2(ve_mps, vn_mps))) if math.hypot(vn_mps, ve_mps) > 2.0 else psi_deg
            theta_deg = own.fdm["attitude/theta-deg"]
            phi_deg = own.fdm["attitude/phi-deg"]
            nz_g = -own.fdm["accelerations/n-pilot-z-norm"]

            dn_qr = qr_n_m - n
            de_qr = qr_e_m - e
            horiz_dist_m = math.hypot(dn_qr, de_qr)
            bearing_to_qr_deg = wrap_deg(math.degrees(math.atan2(de_qr, dn_qr)))
            hdg_err_to_qr = wrap_deg(bearing_to_qr_deg - track_deg)

            own_state = {
                "n": n, "e": e, "alt": alt,
                "roll": phi_deg, "pitch": theta_deg, "yaw": psi_deg,
            }

            # Evaluate perception, FSM, judge & streaming at 25 Hz
            if step % vis_stride == 0:
                gt_proj = project_qr_to_imx477(own_state, qr_n_m, qr_e_m, walls_enabled=walls_enabled)

                # Run REAL pixel QR detection & decoding (never oracle!)
                # Strictly distinguish genuinely NEW camera frames from cached detections so
                # 8-10 FPS camera streams polled at 25 Hz NEVER double-count a single frame!
                det_is_new_frame = False
                det_frame_id = -1
                if detector_mode == "external" and ext_rx is not None:
                    ext_seq, ext_res = ext_rx.poll(time.perf_counter())
                    if ext_res is not None:
                        last_det = ext_res
                        det_frame_id = ext_seq
                        if ext_seq != last_consumed_ext_seq:
                            det_is_new_frame = True
                            last_consumed_ext_seq = ext_seq
                elif not headless and cam_client is not None:
                    cam_ok, seq, det_res = cam_client.get_latest_detection()
                    if cam_ok and det_res is not None:
                        last_cam_seq = seq
                        last_det = det_res
                        det_frame_id = seq
                        if seq != last_consumed_cam_seq:
                            det_is_new_frame = True
                            last_consumed_cam_seq = seq
                    elif not cam_ok:
                        # Live UE5 TCP stream not connected yet -> stay honest (no fake decodes!)
                        last_det = QrDetectionResult(
                            detected=False, decoded=False, qr_text="", detector_source="waiting_tcp_5510",
                            confidence=0.0, latency_ms=0.0, bbox_uv=(0.0, 0.0, 0.0, 0.0),
                            corners_uv=[], center_uv=(0.5, 0.5), err_ex=0.0, err_ey=0.0,
                            bbox_w_pct=0.0, bbox_h_pct=0.0, area_pct=0.0, candidate_count=0,
                        )
                else:
                    # Headless mode: synthesize real perspective IMX477 camera frame & run REAL pixel QR decoder!
                    synth_frame_seq += 1
                    det_frame_id = synth_frame_seq
                    det_is_new_frame = True
                    if gt_proj["in_frame"] and gt_proj["slant_range_m"] < 145.0 and gt_proj["all_corners_clear"]:
                        synth_rgb = render_synthetic_imx477_qr_frame(
                            gt_proj,
                            qr_rgb_tex,
                            width=2048,
                            height=1536,
                            occlude_qr=bool(cfg["occlude_qr_in_headless"]),
                            rng=rng,
                            base_bg=headless_bg,
                        )
                        last_det = qr_detector.detect_rgb(synth_rgb)
                    else:
                        last_det = QrDetectionResult(
                            detected=False, decoded=False, qr_text="", detector_source="vision_qr_occluded_or_far",
                            confidence=0.0, latency_ms=0.0, bbox_uv=(0.0, 0.0, 0.0, 0.0),
                            corners_uv=[], center_uv=(0.5, 0.5), err_ex=0.0, err_ey=0.0,
                            bbox_w_pct=0.0, bbox_h_pct=0.0, area_pct=0.0, candidate_count=0,
                        )

                det_full_av = check_corners_fully_in_av(last_det.corners_uv) if last_det.detected else False

                # Update KTR 4.2.3 visual PID bias when visually locked on QR during DIVING
                if fsm.state == "DIVING" and last_det.detected:
                    vis_hdg_bias_deg, vis_pitch_bias_deg = fctl.compute_visual_pid(last_det.err_ex, last_det.err_ey, dt_vis)
                else:
                    vis_hdg_bias_deg *= 0.85
                    vis_pitch_bias_deg *= 0.85

                emitted_pkt = fsm.update(
                    sim_time_sec=t_s,
                    dt=dt_vis,
                    alt_agl_m=alt,
                    horiz_dist_m=horiz_dist_m,
                    heading_err_deg=hdg_err_to_qr,
                    det_detected=last_det.detected,
                    det_decoded=last_det.decoded,
                    det_qr_text=last_det.qr_text,
                    det_fully_in_av=det_full_av,
                    det_area_pct=last_det.area_pct,
                    detector_source=last_det.detector_source,
                    det_is_new_frame=det_is_new_frame,
                    det_frame_id=det_frame_id,
                    dive_entry_dist_m=float(cfg["dive_entry_dist_m"]),
                    allow_below_100m_start=bool(cfg["allow_below_100m_start"]),
                )

                if fsm.state != prev_fsm_state:
                    log_event(t_s, "FSM_TRANSITION", {
                        "from": prev_fsm_state,
                        "to": fsm.state,
                        "alt_agl_m": round(alt, 2),
                        "vt_mps": round(vt_mps, 2),
                        "horiz_dist_m": round(horiz_dist_m, 2),
                        "abort_reason": fsm.abort_reason,
                    })
                    prev_fsm_state = fsm.state

                if emitted_pkt is not None:
                    http_resp_note = "local_in_memory_only"
                    if server_url:
                        delay_ms, http_status, http_resp_note = post_kamikaze_packet_http(server_url, emitted_pkt)
                        emitted_pkt.packet_delay_ms = round(delay_ms, 2)
                        emitted_pkt.http_status = http_status
                        emitted_pkt.delivery_mode = "http_post_verified" if (http_status and 200 <= http_status < 300) else "http_post_failed"
                    else:
                        emitted_pkt.delivery_mode = "local_in_memory_no_http"
                        emitted_pkt.http_status = None
                    judge.submit_packet(emitted_pkt)
                    log_event(t_s, "KAMIKAZE_PACKET_SENT", {
                        "endpoint": server_url or "/api/kamikaze_bilgisi (local_in_memory_no_http)",
                        "delivery_mode": emitted_pkt.delivery_mode,
                        "http_status": emitted_pkt.http_status,
                        "packet_delay_ms": emitted_pkt.packet_delay_ms,
                        "http_response": http_resp_note,
                        "kamikazeBaslangicZamani": emitted_pkt.kamikazeBaslangicZamani,
                        "kamikazeBitisZamani": emitted_pkt.kamikazeBitisZamani,
                        "qrMetni": emitted_pkt.qrMetni,
                        "qr_checksum": emitted_pkt.qr_checksum,
                        "dive_start_alt_m": round(emitted_pkt.dive_start_alt_m, 2),
                        "dive_end_alt_m": round(emitted_pkt.dive_end_alt_m, 2),
                        "detector_source": emitted_pkt.detector_source,
                    })

                # Check optional HSS zones
                in_active_hss = False
                for z in hss_zones:
                    if z.status_at(t_s) == "ACTIVE" and math.hypot(n - z.center_n_m, e - z.center_e_m) < z.radius_m:
                        in_active_hss = True
                        break

                audit = KamikazeFrameAudit(
                    sim_time_sec=t_s,
                    fsm_state=fsm.state,
                    control_mode="AUTONOMOUS",
                    alt_agl_m=alt,
                    airspeed_mps=vt_mps,
                    pitch_deg=theta_deg,
                    nz_g=nz_g,
                    slant_range_m=gt_proj["slant_range_m"],
                    elevation_deg=gt_proj["elevation_deg"],
                    walls_enabled=walls_enabled,
                    gt_qr_in_frame=gt_proj["in_frame"],
                    gt_qr_all_corners_clear=gt_proj["all_corners_clear"],
                    gt_qr_visible_fraction=gt_proj["visible_fraction"],
                    gt_qr_fully_in_av=gt_proj["fully_in_av"],
                    gt_qr_bbox_uv=gt_proj["bbox_uv"],
                    det_detected=last_det.detected,
                    det_decoded=last_det.decoded,
                    det_qr_text=last_det.qr_text,
                    det_source=last_det.detector_source,
                    det_fully_in_av=det_full_av,
                    det_bbox_uv=last_det.bbox_uv,
                    det_err_ex=last_det.err_ex,
                    det_err_ey=last_det.err_ey,
                    valid_read_count=fsm.total_successful_reads,
                    det_is_new_frame=det_is_new_frame,
                    det_frame_id=det_frame_id,
                )
                judge.record_frame(audit, dt=dt_vis, in_active_hss=in_active_hss)

                csv_writer.writerow({
                    "t": round(t_s, 3),
                    "server_clock": format_server_clock_str(t_s),
                    "fsm_state": fsm.state,
                    "control_mode": "AUTONOMOUS",
                    "n": round(n, 3),
                    "e": round(e, 3),
                    "alt": round(alt, 3),
                    "vt_mps": round(vt_mps, 2),
                    "roll": round(phi_deg, 2),
                    "pitch": round(theta_deg, 2),
                    "yaw": round(psi_deg, 2),
                    "nz": round(nz_g, 3),
                    "ail": round(own.fdm["fcs/aileron-cmd-norm"], 3),
                    "elev": round(own.fdm["fcs/elevator-cmd-norm"], 3),
                    "rud": round(own.fdm["fcs/rudder-cmd-norm"], 3),
                    "thr": round(own.fdm["fcs/throttle-pos-norm"], 3),
                    "horiz_dist_m": round(horiz_dist_m, 2),
                    "slant_range_m": round(gt_proj["slant_range_m"], 2),
                    "elev_deg": round(gt_proj["elevation_deg"], 2),
                    "walls_enabled": int(walls_enabled),
                    "gt_in_frame": int(gt_proj["in_frame"]),
                    "gt_clear": int(gt_proj["all_corners_clear"]),
                    "gt_vis_frac": round(gt_proj["visible_fraction"], 2),
                    "gt_full_av": int(gt_proj["fully_in_av"]),
                    "det_source": last_det.detector_source,
                    "det_detected": int(last_det.detected),
                    "det_decoded": int(last_det.decoded),
                    "det_qr_text": last_det.qr_text,
                    "det_full_av": int(det_full_av),
                    "det_ex": round(last_det.err_ex, 4),
                    "det_ey": round(last_det.err_ey, 4),
                    "det_w_pct": round(last_det.bbox_w_pct, 2),
                    "det_h_pct": round(last_det.bbox_h_pct, 2),
                    "det_latency_ms": round(last_det.latency_ms, 2),
                    "valid_reads": fsm.total_successful_reads,
                    "hss_violation_sec": round(judge.hss_violation_sec, 3),
                    "score": round(judge.total_score, 1),
                })
                if step % (vis_stride * 25) == 0:
                    csv_f.flush()
                    events_f.flush()

                # Stream live state to Unreal Engine 5.7 (UDP 5505 ownship + UDP 5513 Kamikaze HUD)
                if udp_sock is not None:
                    own_pkt = own.to_ownship_udp_packet(t_s, fsm.state)
                    udp_sock.sendto(json.dumps(own_pkt).encode("utf-8"), (ue_host, ownship_port))

                    kmk_pkt = {
                        "t": round(t_s, 3),
                        "server_clock": format_server_clock_str(t_s),
                        "scenario": scenario,
                        "fsm_state": fsm.state,
                        "control_mode": "AUTONOMOUS",
                        "walls_enabled": walls_enabled,
                        "qr_n_m": qr_n_m,
                        "qr_e_m": qr_e_m,
                        "expected_qr_text": expected_qr_text,
                        "dive_start_alt_m": round(fsm.dive_start_alt_m, 2),
                        "dive_end_alt_m": round(fsm.dive_end_alt_m, 2),
                        "horiz_dist_m": round(horiz_dist_m, 2),
                        "slant_range_m": round(gt_proj["slant_range_m"], 2),
                        "elev_deg": round(gt_proj["elevation_deg"], 2),
                        "nz_g": round(nz_g, 3),
                        "max_nz_g": round(judge.max_nz_g, 3),
                        "min_alt_m": round(judge.min_alt_agl_m, 2),
                        "det_source": last_det.detector_source,
                        "det_detected": last_det.detected,
                        "det_decoded": last_det.decoded,
                        "det_qr_text": last_det.qr_text,
                        "confirmed_qr_text": fsm.confirmed_qr_text,
                        "valid_reads": fsm.total_successful_reads,
                        "det_full_av": det_full_av,
                        "det_bbox_uv": [round(x, 4) for x in last_det.bbox_uv],
                        "det_corners_uv": [[round(u, 4), round(v, 4)] for (u, v) in last_det.corners_uv],
                        "det_ex": round(last_det.err_ex, 4),
                        "det_ey": round(last_det.err_ey, 4),
                        "gt_in_frame": gt_proj["in_frame"],
                        "gt_clear": gt_proj["all_corners_clear"],
                        "gt_full_av": gt_proj["fully_in_av"],
                        "gt_bbox_uv": [round(x, 4) for x in gt_proj["bbox_uv"]],
                        "gt_corners_uv": [[round(u, 4), round(v, 4)] for (u, v) in gt_proj["corners_uv"]],
                        "packet_sent": fsm.packet_sent,
                        "abort_reason": fsm.abort_reason,
                        "hss_violation_sec": round(judge.hss_violation_sec, 3),
                        "zones": [z.to_dict(t_s) for z in hss_zones],
                    }
                    udp_sock.sendto(json.dumps(kmk_pkt).encode("utf-8"), (ue_host, kamikaze_port))

            # ================================================================
            # High-rate 200 Hz Guidance & Control Law (KTR §4.2 + §5)
            # ================================================================
            if fsm.state in ("APPROACH", "DIVE_ALIGN"):
                # Approach target bearing (ground-track compensated for crosswind!) at cruise altitude >= 115 m AGL
                nom_hdg = bearing_to_qr_deg
                target_alt = float(cfg["init_alt_m"])
                if hss_zones:
                    nom_hdg = hss_avoider.compute(t_s, n, e, vn_mps, ve_mps, nom_hdg, hss_zones).desired_heading_deg
                hdg_err = wrap_deg(nom_hdg - track_deg)
                phi_cmd = clamp(1.10 * hdg_err, -28.0, 28.0)
                alt_err = target_alt - alt
                theta_cmd = clamp(2.0 + 0.45 * alt_err, -8.0, 12.0)
                fctl.step_attitude_dive(own, phi_cmd, theta_cmd, 17.5, max_bank_deg=28.0, max_pitch_rate_dps=24.0)

            elif fsm.state == "DIVING":
                # Geometric LOS dive angle aimed directly through the QR target corridor (NOT 34 m overhead!)
                # Accounting for -10 deg nose camera mount and ~2 deg dive AoA, aiming along a 36-42 deg
                # glide path keeps the QR dead-center inside AV all the way down to 22-27 m slant range!
                los_down_deg = math.degrees(math.atan2(max(1.0, alt - 2.0), max(8.0, horiz_dist_m - 6.0)))
                base_dive_pitch = clamp(-(los_down_deg - 2.0), -37.5, -28.0)
                # Blend KTR 4.2.3 visual servoing when QR is visually detected
                if last_det.detected:
                    theta_cmd = clamp(base_dive_pitch + 0.55 * vis_pitch_bias_deg, -38.5, -26.0)
                    cmd_track = wrap_deg(bearing_to_qr_deg + 0.45 * vis_hdg_bias_deg)
                else:
                    theta_cmd = base_dive_pitch
                    cmd_track = bearing_to_qr_deg
                hdg_err = wrap_deg(cmd_track - track_deg)
                phi_cmd = clamp(1.20 * hdg_err, -26.0, 26.0)
                fctl.step_attitude_dive(
                    own,
                    phi_cmd,
                    theta_cmd,
                    26.5,  # KTR §4.2.2 operational dive speed 25-30 m/s
                    max_bank_deg=26.0,
                    max_pitch_rate_dps=34.0,
                )

            elif fsm.state == "QR_CONFIRMED":
                # Hold steady briefly while transitioning smoothly into pull-up
                phi_cmd = 0.0
                theta_cmd = -4.0
                fctl.step_attitude_dive(own, phi_cmd, theta_cmd, 24.0, max_bank_deg=15.0, max_pitch_rate_dps=26.0)

            elif fsm.state in ("PULL_UP", "ABORT_PULL_UP"):
                # KTR §4.2.4 & §8.3.4 gradual wings-level pull-up (limits Nz ~ 1.9-2.2 g, strictly < 2.8 g!)
                phi_cmd = 0.0
                theta_cmd = 16.0
                fctl.step_attitude_dive(
                    own,
                    phi_cmd,
                    theta_cmd,
                    20.0,
                    max_bank_deg=12.0,
                    max_pitch_rate_dps=24.0,
                    throttle_override=0.72 if theta_deg > -5.0 else 0.25,
                )

            elif fsm.state in ("CLIMB_OUT", "COMPLETE"):
                # Climb safely back to 105 m AGL (avoiding any exit HSS) then loiter gracefully
                nom_hdg = 0.0 if fsm.state == "CLIMB_OUT" else wrap_deg(math.degrees(math.atan2(0.0 - e, 160.0 - n)))
                if hss_zones:
                    nom_hdg = hss_avoider.compute(t_s, n, e, vn_mps, ve_mps, nom_hdg, hss_zones).desired_heading_deg
                hdg_err = wrap_deg(nom_hdg - psi_deg)
                phi_cmd = clamp(0.95 * hdg_err, -26.0, 26.0)
                alt_err = 108.0 - alt
                theta_cmd = clamp(2.2 + 0.40 * alt_err, -6.0, 14.0)
                fctl.step_attitude_dive(own, phi_cmd, theta_cmd, 17.5, max_bank_deg=26.0, max_pitch_rate_dps=22.0)

            # Real-time pacing when streaming live to Unreal Editor
            if not headless and (step % 4 == 0):
                target_wall = wall_t0 + t_s
                rem = target_wall - time.perf_counter()
                if rem > 0.001:
                    time.sleep(rem)

        verdict = judge.finalize_verdicts()

        # Send final verdict summary packet once to UE5 HUD
        if udp_sock is not None:
            final_pkt = {
                "t": round(duration_sec, 3),
                "server_clock": format_server_clock_str(duration_sec),
                "scenario": scenario,
                "fsm_state": fsm.state,
                "control_mode": "AUTONOMOUS",
                "walls_enabled": walls_enabled,
                "qr_n_m": qr_n_m,
                "qr_e_m": qr_e_m,
                "expected_qr_text": expected_qr_text,
                "dive_start_alt_m": round(fsm.dive_start_alt_m, 2),
                "dive_end_alt_m": round(fsm.dive_end_alt_m, 2),
                "nz_g": 1.0,
                "max_nz_g": verdict["max_nz_g"],
                "min_alt_m": verdict["min_alt_agl_m"],
                "confirmed_qr_text": fsm.confirmed_qr_text,
                "valid_reads": fsm.total_successful_reads,
                "packet_sent": fsm.packet_sent,
                "judge_valid": verdict["valid_kamikaze"],
                "judge_score": verdict["total_score"],
                "hss_violation_sec": verdict["hss_violation_sec"],
                "zones": [z.to_dict(duration_sec) for z in hss_zones],
            }
            udp_sock.sendto(json.dumps(final_pkt).encode("utf-8"), (ue_host, kamikaze_port))

        summary = {
            "session": session_name,
            "timestamp_utc": datetime.now(timezone.utc).isoformat(),
            "scenario": scenario,
            "headless": headless,
            "detector_mode": detector_mode,
            "wind_east_mps": wind_mps,
            "seed": seed,
            "duration_sec": duration_sec,
            "qr_target": {
                "size_m": QR_SIZE_M,
                "walls_45deg_3m_enabled": walls_enabled,
                "north_m": qr_n_m,
                "east_m": qr_e_m,
                "expected_qr_text": expected_qr_text,
                "mock_api_coord": mock_qr_api_coord,
            },
            "fsm_final_state": fsm.state,
            "confirmed_qr_text": fsm.confirmed_qr_text,
            "total_successful_reads": fsm.total_successful_reads,
            "dive_start_alt_m": round(fsm.dive_start_alt_m, 2),
            "dive_end_alt_m": round(fsm.dive_end_alt_m, 2),
            "abort_reason": fsm.abort_reason,
            "judge": verdict,
            "packets": [asdict(p) for p in judge.packets],
            "fidelity_boundaries": [
                "Flight physics uses JSBSim talon1400.xml (aero/inertia tagged [ASSUMPTION] until flight-test ID).",
                "L_KamikazeTest uses IMX477 2048x1536 1:1 central ROI crop / 76 deg rectilinear HFOV matching native 4056x3040 pixel pitch; simulated decode range does NOT prove physical camera MTF/motion-blur performance.",
                "Configured safety altitude floor (default 20 m AGL) is an [ASSUMPTION]; official TEKNOFEST 2026 field min/max altitude limits are announced on competition day.",
                "Independent frame-ID gating ensures cached camera frames (e.g. 8-10 FPS polled at 25 Hz) are never double-counted as consecutive QR reads.",
                "Ground-truth QR projections & 45-degree wall visibility are reserved for independent judge audit and never fed to the QR detector.",
            ],
        }
        with open(summary_path, "w", encoding="utf-8") as f:
            json.dump(summary, f, indent=2, ensure_ascii=False)
        return summary, session_dir

    finally:
        csv_f.close()
        events_f.close()
        if cam_client is not None:
            cam_client.stop()
        if ext_rx is not None:
            ext_rx.close()
        if udp_sock is not None:
            udp_sock.close()


def main() -> None:
    parser = argparse.ArgumentParser(description="SAS Aerospace Kamikaze (QR Dive) 6-DoF Mission Runner")
    parser.add_argument(
        "--scenario",
        default="kamikaze_standard_dive",
        choices=[
            "kamikaze_standard_dive",
            "kamikaze_open_runway",
            "kamikaze_crosswind",
            "kamikaze_hss_approach",
            "kamikaze_low_alt_abort",
        ],
    )
    parser.add_argument("--duration", type=float, default=42.0)
    parser.add_argument("--wind-mps", type=float, default=1.5)
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--detector", default="vision", choices=["vision", "external"])
    parser.add_argument("--qr-text", default=DEFAULT_QR_TEXT)
    parser.add_argument("--headless", action="store_true")
    parser.add_argument("--ue-host", default="127.0.0.1")
    parser.add_argument("--ownship-port", type=int, default=5505)
    parser.add_argument("--kamikaze-port", type=int, default=5513)
    parser.add_argument("--cam-port", type=int, default=5510)
    parser.add_argument("--external-det-port", type=int, default=5514)
    parser.add_argument("--server-url", default=None, help="Optional HTTP POST endpoint for /api/kamikaze_bilgisi")
    parser.add_argument("--floor-alt", type=float, default=DEFAULT_FLOOR_ALT_M, help="Configurable safety altitude floor (m AGL)")
    parser.add_argument("--pullup-alt", type=float, default=None, help="Optional pull-up trigger altitude override (m AGL)")
    args = parser.parse_args()

    summary, session_dir = run_kamikaze_mission(
        scenario=args.scenario,
        duration_sec=args.duration,
        wind_mps=args.wind_mps,
        seed=args.seed,
        detector_mode=args.detector,
        qr_text=args.qr_text,
        headless=args.headless,
        ue_host=args.ue_host,
        ownship_port=args.ownship_port,
        kamikaze_port=args.kamikaze_port,
        cam_port=args.cam_port,
        external_det_port=args.external_det_port,
        server_url=args.server_url,
        floor_alt_m=args.floor_alt,
        pullup_alt_override_m=args.pullup_alt,
    )
    j = summary["judge"]
    print(
        f"[KAMIKAZE] scenario={args.scenario} final_fsm={summary['fsm_final_state']} "
        f"dive_start_alt={summary['dive_start_alt_m']}m min_alt={j['min_alt_agl_m']}m "
        f"max_nz={j['max_nz_g']}g max_v={j['max_dive_speed_mps']}m/s "
        f"reads={summary['total_successful_reads']} qr={summary['confirmed_qr_text']!r} "
        f"valid={j['valid_kamikaze']} score={j['total_score']} hss_viol={j['hss_violation_sec']}s"
    )
    print(f"[KAMIKAZE] logs -> {session_dir}")


if __name__ == "__main__":
    main()
