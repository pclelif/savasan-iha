"""
SAS Aerospace — TEKNOFEST 2026 HSS (Air Defense / No-Fly Zones) & Failsafe Core Engine.

Implements:
- Mock Competition Server dynamic HSS zones (center N/E, radius, infinite vertical cylinder,
  pre-warning -> active -> deactivated lifecycle) per TEKNOFEST 2026 Sartname 6.3.
- SAS Aerospace KTR 2026 Section 5 local vector-field avoidance guidance:
    d = sqrt((x - x_z)^2 + (y - y_z)^2), outward repulsion + consistent tangential steering
    for coordinated fixed-wing turns (avoids head-on deadlocks and oscillation).
- Independent TEKNOFEST 2026 Sartname 6.3, 7.2.2 & Section 9 Judge / Safety Evaluator:
    * HSS violation penalty: -5 pts per full second inside an ACTIVE red zone; >30 s => forced landing.
    * Geofence (horizontal + vertical [35..165 m] AGL): 1x >10 s or 4th breach => -200 pts & landing.
    * Telemetry link loss: -0.2 pts/s missing; >10 s continuous or >3 short drops => -75 pts expulsion.
    * Failsafe responses (Sartname 9 & KTR 9.4):
        - Autonomous Data-Link Loss (10 s) -> RTL (Return-to-Launch) orbit over Home point (still avoids HSS!).
        - Manual RC Loss (10 s Sartname rule) -> FLIGHT_TERMINATE (Thr=0, Full Up Elev, Full Right Rud, Full Right Ail).
        - Geofence breach -> GEOFENCE_RECOVERY turn-back into arena.
        - False-detection burst / target loss -> continuity rejection (0 false lock penalties) + SEARCH fallback.
        - Sim freeze / heartbeat stall -> SIM_WATCHDOG_FAULT safe hold.

Strict Anti-Faking Policy:
- All HSS zones are explicitly tagged `source="mock_competition_server"`.
- No unverified claim is presented as real flight hardware telemetry.
"""

from __future__ import annotations

import math
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Tuple


# Default competition arena bounds (consistent across L_FlightTest, L_LockOnTest, L_FailsafeTest)
ARENA_N_MIN_M = -200.0
ARENA_N_MAX_M = 650.0
ARENA_E_MIN_M = -400.0
ARENA_E_MAX_M = 400.0
ARENA_ALT_MIN_M = 35.0
ARENA_ALT_MAX_M = 165.0

HOME_N_M = 0.0
HOME_E_M = 0.0
HOME_ALT_M = 85.0
RTL_ORBIT_RADIUS_M = 65.0


def wrap_deg(angle: float) -> float:
    return (angle + 180.0) % 360.0 - 180.0


@dataclass
class HssZoneSpec:
    """Mock competition server circular no-fly zone (infinite vertical cylinder)."""
    zone_id: str
    center_n_m: float
    center_e_m: float
    radius_m: float
    pre_warning_sec: float = 0.0    # Time when server announces zone (1 min before in real comp; scaled for fast tests)
    activate_sec: float = 8.0       # Time when zone turns ACTIVE (red)
    deactivate_sec: float = 9999.0  # Time when zone turns OFF again
    zone_type: str = "HSS"          # "HSS" or "JAMMING"

    def status_at(self, t_sec: float) -> str:
        if t_sec < self.pre_warning_sec:
            return "INACTIVE"
        if t_sec < self.activate_sec:
            return "PRE_WARNING"
        if t_sec < self.deactivate_sec:
            return "ACTIVE"
        return "INACTIVE"

    def seconds_to_active(self, t_sec: float) -> float:
        if t_sec < self.activate_sec:
            return max(0.0, self.activate_sec - t_sec)
        return 0.0

    def to_dict(self, t_sec: float) -> dict:
        return {
            "id": self.zone_id,
            "source": "mock_competition_server",
            "type": self.zone_type,
            "n": round(self.center_n_m, 2),
            "e": round(self.center_e_m, 2),
            "radius_m": round(self.radius_m, 2),
            "status": self.status_at(t_sec),
            "sec_to_active": round(self.seconds_to_active(t_sec), 2),
        }


@dataclass
class HssAvoidanceCommand:
    avoiding: bool = False
    mode: str = "NOMINAL"           # NOMINAL, PRE_WARN_REROUTE, HSS_AVOID, GEOFENCE_RECOVERY
    desired_heading_deg: float = 0.0
    nearest_zone_id: str = ""
    nearest_active_clearance_m: float = 9999.0   # d - R (<0 means inside!)
    nearest_any_clearance_m: float = 9999.0
    repulsive_strength: float = 0.0
    inside_active_zone: bool = False


class KtrHssAvoidanceController:
    """
    SAS Aerospace KTR 2026 Section 5 Local Avoidance Guidance for Fixed-Wing Talon 1400.

    Computes real-time heading correction from:
        v_new = v_nom + k_r * d_hat_out + k_t * t_hat_side
    accounting for:
    - Talon 1400 turning radius (~48 m at 17 m/s, 30 deg bank),
    - Aircraft closing velocity toward each active (or imminent pre-warning) cylinder,
    - Consistent tangent side hysteresis so the UAV never oscillates head-on.
    """

    def __init__(
        self,
        safety_margin_m: float = 68.0,
        pre_warn_lookahead_sec: float = 10.0,
        geofence_margin_m: float = 55.0,
    ):
        self.safety_margin_m = safety_margin_m
        self.pre_warn_lookahead_sec = pre_warn_lookahead_sec
        self.geofence_margin_m = geofence_margin_m
        self._tangent_side: Dict[str, float] = {}

    def compute(
        self,
        t_sec: float,
        pos_n: float,
        pos_e: float,
        vel_n: float,
        vel_e: float,
        nominal_heading_deg: float,
        zones: List[HssZoneSpec],
        arena_bounds: Tuple[float, float, float, float] = (ARENA_N_MIN_M, ARENA_N_MAX_M, ARENA_E_MIN_M, ARENA_E_MAX_M),
    ) -> HssAvoidanceCommand:
        cmd = HssAvoidanceCommand(desired_heading_deg=nominal_heading_deg)

        nom_rad = math.radians(nominal_heading_deg)
        vn_nom = math.cos(nom_rad)
        ve_nom = math.sin(nom_rad)
        speed = max(12.0, math.hypot(vel_n, vel_e))
        vn_hat = vel_n / speed if math.hypot(vel_n, vel_e) > 1.0 else vn_nom
        ve_hat = vel_e / speed if math.hypot(vel_n, vel_e) > 1.0 else ve_nom

        # Accumulate KTR 5 repulsive + tangential avoidance vector
        corr_n = 0.0
        corr_e = 0.0
        max_strength = 0.0
        any_pre_warn_reroute = False

        for z in zones:
            st = z.status_at(t_sec)
            dn = pos_n - z.center_n_m
            de = pos_e - z.center_e_m
            dist = math.hypot(dn, de)
            clearance = dist - z.radius_m

            if st in ("ACTIVE", "PRE_WARNING"):
                if clearance < cmd.nearest_any_clearance_m:
                    cmd.nearest_any_clearance_m = clearance
            if st == "ACTIVE":
                if clearance < cmd.nearest_active_clearance_m:
                    cmd.nearest_active_clearance_m = clearance
                    cmd.nearest_zone_id = z.zone_id
                if clearance <= 0.0:
                    cmd.inside_active_zone = True

            # Determine if this zone should influence guidance right now
            engage_zone = (st == "ACTIVE") or (
                st == "PRE_WARNING" and z.seconds_to_active(t_sec) <= self.pre_warn_lookahead_sec
            )
            if not engage_zone:
                self._tangent_side.pop(z.zone_id, None)
                continue

            # Dynamic lookahead margin grows if closing fast directly toward the zone center
            u_out_n = dn / max(1e-3, dist)
            u_out_e = de / max(1e-3, dist)
            closing_mps = -(vn_hat * u_out_n + ve_hat * u_out_e) * speed  # >0 means flying toward zone
            eff_margin = self.safety_margin_m + max(0.0, closing_mps) * 1.35

            if clearance < eff_margin:
                # Choose consistent tangent direction (+1 = clockwise/right around obstacle, -1 = CCW/left)
                # Cross product of velocity with vector to center: v x (center - pos)
                to_c_n = -u_out_n
                to_c_e = -u_out_e
                cross_z = vn_nom * to_c_e - ve_nom * to_c_n  # >0 => center is to our RIGHT => steer LEFT (-1)
                if z.zone_id not in self._tangent_side:
                    # Also bias away from nearest arena wall so we don't steer out of bounds
                    cand_left_n, cand_left_e = -u_out_e, u_out_n   # +90 deg (right-hand NED: E->-N? Wait: check!)
                    # In NED (N=X, E=Y): rotating u_out=(un, ue) by +90 deg CW gives (-ue, un), CCW gives (ue, -un)
                    # Check: if flying North (1,0) approaching zone ahead (pos south of zone -> u_out=(-1,0)):
                    # Right (East) tangent is (0,+1) = (0, -u_out_n) => (+u_out_e, -u_out_n) -> wait: (-1,0) -> (0, +1)!
                    # Let's verify cleanly:
                    # CW (+90 deg in NED, i.e., heading +90 deg): (n, e) -> (-e, n). For u_out=(-1,0), (-e,n)=(0,-1)=West (LEFT).
                    # CCW (-90 deg in NED, i.e., heading -90 deg): (n, e) -> (e, -n). For u_out=(-1,0), (e,-n)=(0,+1)=East (RIGHT).
                    side = -1.0 if cross_z >= 0.0 else 1.0  # -1 => West/Left when center is right; +1 => East/Right
                    # Check arena margin for both candidate sides
                    n_min, n_max, e_min, e_max = arena_bounds
                    probe_d = 90.0
                    # side=+1 -> t=(u_out_e, -u_out_n), side=-1 -> t=(-u_out_e, u_out_n)
                    p_plus_n = pos_n + u_out_e * probe_d
                    p_plus_e = pos_e - u_out_n * probe_d
                    p_minus_n = pos_n - u_out_e * probe_d
                    p_minus_e = pos_e + u_out_n * probe_d
                    m_plus = min(p_plus_n - n_min, n_max - p_plus_n, p_plus_e - e_min, e_max - p_plus_e)
                    m_minus = min(p_minus_n - n_min, n_max - p_minus_n, p_minus_e - e_min, e_max - p_minus_e)
                    if side > 0 and m_plus < 35.0 and m_minus > m_plus + 25.0:
                        side = -1.0
                    elif side < 0 and m_minus < 35.0 and m_plus > m_minus + 25.0:
                        side = 1.0
                    self._tangent_side[z.zone_id] = side
                else:
                    side = self._tangent_side[z.zone_id]

                t_n = side * u_out_e
                t_e = -side * u_out_n

                # Smooth normalized proximity in [0..2.5] (stronger as clearance -> 0 or negative)
                pen = max(0.0, (eff_margin - clearance) / max(10.0, eff_margin))
                strength = min(3.2, (pen ** 1.35) * 2.8 + (1.6 if clearance < 18.0 else 0.0))
                if st == "PRE_WARNING":
                    strength *= 0.85
                    any_pre_warn_reroute = True

                # Outward repulsion (KTR 5: -k*d_to_center = +k*u_out) + tangential flow
                w_out = 1.15 if clearance < 22.0 else 0.72
                w_tan = 0.85 if clearance >= 0.0 else 0.35
                corr_n += strength * (w_out * u_out_n + w_tan * t_n)
                corr_e += strength * (w_out * u_out_e + w_tan * t_e)
                max_strength = max(max_strength, strength)
            elif clearance > eff_margin + 25.0:
                self._tangent_side.pop(z.zone_id, None)

        # Soft arena geofence inward repulsion so HSS avoidance never pushes UAV out of arena
        n_min, n_max, e_min, e_max = arena_bounds
        fence_n = 0.0
        fence_e = 0.0
        if pos_n < n_min + self.geofence_margin_m:
            fence_n += ((n_min + self.geofence_margin_m - pos_n) / self.geofence_margin_m) * 2.6
        elif pos_n > n_max - self.geofence_margin_m:
            fence_n -= ((pos_n - (n_max - self.geofence_margin_m)) / self.geofence_margin_m) * 2.6
        if pos_e < e_min + self.geofence_margin_m:
            fence_e += ((e_min + self.geofence_margin_m - pos_e) / self.geofence_margin_m) * 2.6
        elif pos_e > e_max - self.geofence_margin_m:
            fence_e -= ((pos_e - (e_max - self.geofence_margin_m)) / self.geofence_margin_m) * 2.6

        if abs(fence_n) > 0.05 or abs(fence_e) > 0.05:
            corr_n += fence_n
            corr_e += fence_e
            if max_strength < 0.15:
                cmd.mode = "GEOFENCE_RECOVERY"
                cmd.avoiding = True

        if max_strength > 0.05 or abs(fence_n) > 0.05 or abs(fence_e) > 0.05:
            # Blend nominal vector + KTR repulsive/tangential correction
            nom_weight = max(0.10, 1.0 - min(0.90, max_strength * 0.45))
            v_new_n = vn_nom * nom_weight + corr_n
            v_new_e = ve_nom * nom_weight + corr_e
            if math.hypot(v_new_n, v_new_e) > 1e-4:
                cmd.desired_heading_deg = wrap_deg(math.degrees(math.atan2(v_new_e, v_new_n)))
            cmd.avoiding = True
            cmd.repulsive_strength = max_strength
            if max_strength > 0.05:
                cmd.mode = "PRE_WARN_REROUTE" if (any_pre_warn_reroute and not cmd.inside_active_zone and cmd.nearest_active_clearance_m > self.safety_margin_m) else "HSS_AVOID"

        return cmd


@dataclass
class FailsafeStatus:
    active_mode: str = "AUTONOMOUS_PATROL"   # AUTONOMOUS_PATROL, HSS_AVOID, GEOFENCE_RECOVERY, RTL_FAILSAFE, FLIGHT_TERMINATE, SIM_WATCHDOG_HOLD, TARGET_LOST_SEARCH
    reason: str = "NOMINAL"
    control_mode: str = "AUTONOMOUS"         # AUTONOMOUS or MANUAL
    rc_link_ok: bool = True
    telemetry_link_ok: bool = True
    sim_heartbeat_ok: bool = True
    geofence_ok: bool = True
    false_detections_rejected: int = 0
    false_locks_sent: int = 0
    telemetry_drop_sec: float = 0.0
    rc_drop_sec: float = 0.0
    sim_stall_sec: float = 0.0
    terminate_active: bool = False
    rtl_active: bool = False


class FailsafeSafetySupervisor:
    """
    Implements TEKNOFEST 2026 Sartname Section 9 + SAS Aerospace KTR Section 9.4 Failsafe Logic:
    - Autonomous control-link loss (>= 10 s) -> RTL_FAILSAFE (Return-to-Launch orbit over Home)
    - Manual RC Signal Loss (>= 10 s per Sartname) -> FLIGHT_TERMINATE (cut throttle + full up elev + full right rud/ail)
    - Geofence Breach (horizontal or vertical [35..165 m] AGL) -> GEOFENCE_RECOVERY
    - False Detection Continuity Filter -> requires >= 4 consecutive consistent frames before accepting lock candidate
    - Sim Heartbeat Watchdog -> detects frozen/stalled sim clock (> 1.0 s) and raises SIM_WATCHDOG_HOLD
    """

    def __init__(
        self,
        control_link_loss_rtl_sec: float = 10.0,
        manual_rc_loss_terminate_sec: float = 10.0,
        watchdog_timeout_sec: float = 1.0,
        continuity_frames_required: int = 4,
    ):
        self.control_link_loss_rtl_sec = control_link_loss_rtl_sec
        self.manual_rc_loss_terminate_sec = manual_rc_loss_terminate_sec
        self.watchdog_timeout_sec = watchdog_timeout_sec
        self.continuity_frames_required = continuity_frames_required
        self.status = FailsafeStatus()
        self._last_hb_sim_t: Optional[float] = None
        self._det_streak: int = 0
        self._last_det_uv: Optional[Tuple[float, float]] = None

    def check_detection_continuity(
        self,
        detected: bool,
        uv: Tuple[float, float],
        max_jump_uv: float = 0.14,
    ) -> Tuple[bool, str]:
        """Rejects transient single-frame false positives / teleporting spoofed boxes."""
        if not detected:
            self._det_streak = 0
            self._last_det_uv = None
            return False, "TARGET_LOST"

        if self._last_det_uv is not None:
            jump = math.hypot(uv[0] - self._last_det_uv[0], uv[1] - self._last_det_uv[1])
            if jump > max_jump_uv:
                self.status.false_detections_rejected += 1
                self._det_streak = 1
                self._last_det_uv = uv
                return False, "FALSE_DET_REJECTED_JUMP"

        self._det_streak += 1
        self._last_det_uv = uv
        if self._det_streak < self.continuity_frames_required:
            self.status.false_detections_rejected += 1
            return False, "FALSE_DET_REJECTED_CONTINUITY"
        return True, "DETECTION_CONFIRMED"

    def step(
        self,
        dt: float,
        sim_t: float,
        control_mode: str,
        telemetry_link_ok: bool,
        rc_link_ok: bool,
        sim_frozen: bool,
        in_geofence: bool,
        hss_avoiding: bool,
        hss_mode: str,
        target_lost_mode: bool = False,
    ) -> FailsafeStatus:
        st = self.status
        st.control_mode = control_mode.upper()
        st.telemetry_link_ok = telemetry_link_ok
        st.rc_link_ok = rc_link_ok
        st.geofence_ok = in_geofence

        # 1. Simulation Freeze / Heartbeat Watchdog
        if sim_frozen or (self._last_hb_sim_t is not None and abs(sim_t - self._last_hb_sim_t) < 1e-9 and dt > 0.0):
            st.sim_stall_sec += dt
        else:
            st.sim_stall_sec = 0.0
            self._last_hb_sim_t = sim_t
        st.sim_heartbeat_ok = st.sim_stall_sec < self.watchdog_timeout_sec

        # 2. Telemetry & RC Link Timers
        if not telemetry_link_ok:
            st.telemetry_drop_sec += dt
        else:
            st.telemetry_drop_sec = 0.0

        if not rc_link_ok:
            st.rc_drop_sec += dt
        else:
            st.rc_drop_sec = 0.0

        # 3. Priority Failsafe Arbitration (highest safety priority first)
        if not st.sim_heartbeat_ok:
            st.active_mode = "SIM_WATCHDOG_HOLD"
            st.reason = f"SIM_FREEZE_{st.sim_stall_sec:.1f}s"
            return st

        if st.control_mode == "MANUAL" and st.rc_drop_sec >= self.manual_rc_loss_terminate_sec:
            st.terminate_active = True
            st.rtl_active = False
            st.active_mode = "FLIGHT_TERMINATE"
            st.reason = f"MANUAL_RC_LOSS_{st.rc_drop_sec:.1f}s"
            return st

        if st.terminate_active:
            st.active_mode = "FLIGHT_TERMINATE"
            return st

        # The competition server telemetry channel is judged separately. It must not
        # masquerade as the aircraft's command/data link and trigger an RTL by itself.
        if st.control_mode == "AUTONOMOUS" and st.rc_drop_sec >= self.control_link_loss_rtl_sec:
            st.rtl_active = True
            st.active_mode = "RTL_FAILSAFE"
            st.reason = f"CONTROL_LINK_LOSS_{st.rc_drop_sec:.1f}s"
            return st

        if not in_geofence:
            st.active_mode = "GEOFENCE_RECOVERY"
            st.reason = "ARENA_OR_ALT_LIMIT"
            return st

        if hss_avoiding:
            st.active_mode = hss_mode
            st.reason = "HSS_NO_FLY_ZONE"
            return st

        if target_lost_mode:
            st.active_mode = "TARGET_LOST_SEARCH"
            st.reason = "TARGET_LOST_FALLBACK"
            return st

        st.rtl_active = False
        st.active_mode = "AUTONOMOUS_PATROL" if st.control_mode == "AUTONOMOUS" else "MANUAL_FLIGHT"
        st.reason = "NOMINAL"
        return st


@dataclass
class HssJudgeMetrics:
    hss_violation_sec: float = 0.0
    hss_penalty_pts: float = 0.0
    hss_forced_landing: bool = False
    min_active_clearance_m: float = 9999.0

    geofence_breach_count: int = 0
    geofence_current_breach_sec: float = 0.0
    geofence_max_breach_sec: float = 0.0
    geofence_penalty_pts: float = 0.0
    geofence_disqualified: bool = False

    telemetry_drop_count: int = 0
    telemetry_missing_total_sec: float = 0.0
    telemetry_current_drop_sec: float = 0.0
    telemetry_penalty_pts: float = 0.0
    telemetry_expulsion_penalty_pts: float = 0.0
    telemetry_forced_landing: bool = False

    total_penalty_pts: float = 0.0
    events: List[dict] = field(default_factory=list)


class CompetitionSafetyJudge:
    """
    Independent TEKNOFEST 2026 Sartname 6.3, 7.2.2 & Section 9 Judge Evaluator.
    Tracks exact penalty rules without modifying flight control.
    """

    def __init__(
        self,
        arena_n: Tuple[float, float] = (ARENA_N_MIN_M, ARENA_N_MAX_M),
        arena_e: Tuple[float, float] = (ARENA_E_MIN_M, ARENA_E_MAX_M),
        arena_alt: Tuple[float, float] = (ARENA_ALT_MIN_M, ARENA_ALT_MAX_M),
    ):
        self.arena_n = arena_n
        self.arena_e = arena_e
        self.arena_alt = arena_alt
        self.m = HssJudgeMetrics()
        self._was_out_of_fence = False
        self._was_tel_dropped = False

    def is_inside_arena(self, n_m: float, e_m: float, alt_m: float) -> Tuple[bool, str]:
        if n_m < self.arena_n[0] or n_m > self.arena_n[1]:
            return False, "NORTH_BOUND"
        if e_m < self.arena_e[0] or e_m > self.arena_e[1]:
            return False, "EAST_BOUND"
        if alt_m < self.arena_alt[0]:
            return False, "ALT_MIN_BOUND"
        if alt_m > self.arena_alt[1]:
            return False, "ALT_MAX_BOUND"
        return True, "IN_ARENA"

    def step(
        self,
        t_sec: float,
        dt: float,
        pos_n: float,
        pos_e: float,
        alt_m: float,
        zones: List[HssZoneSpec],
        telemetry_ok: bool,
    ) -> HssJudgeMetrics:
        m = self.m

        # 1. HSS Active Zone Violation (-5 pts per full second; >30 s => forced landing)
        inside_any_active = False
        for z in zones:
            if z.status_at(t_sec) != "ACTIVE":
                continue
            clearance = math.hypot(pos_n - z.center_n_m, pos_e - z.center_e_m) - z.radius_m
            if clearance < m.min_active_clearance_m:
                m.min_active_clearance_m = clearance
            if clearance <= 0.0:
                inside_any_active = True

        if inside_any_active:
            prev_full = int(m.hss_violation_sec)
            m.hss_violation_sec += dt
            new_full = int(m.hss_violation_sec)
            if new_full > prev_full:
                m.hss_penalty_pts = -5.0 * float(new_full)
                m.events.append({"t": round(t_sec, 2), "event": "HSS_VIOLATION_SEC", "sec": new_full, "penalty": m.hss_penalty_pts})
            if m.hss_violation_sec > 30.0 and not m.hss_forced_landing:
                m.hss_forced_landing = True
                m.events.append({"t": round(t_sec, 2), "event": "HSS_30S_FORCED_LANDING"})

        # 2. Geofence Violation (1x >10 s or 4th breach => -200 pts)
        in_arena, bound_reason = self.is_inside_arena(pos_n, pos_e, alt_m)
        if not in_arena:
            if not self._was_out_of_fence:
                m.geofence_breach_count += 1
                m.events.append({"t": round(t_sec, 2), "event": "GEOFENCE_BREACH_START", "reason": bound_reason, "count": m.geofence_breach_count})
            m.geofence_current_breach_sec += dt
            m.geofence_max_breach_sec = max(m.geofence_max_breach_sec, m.geofence_current_breach_sec)
            if (m.geofence_current_breach_sec > 10.0 or m.geofence_breach_count >= 4) and not m.geofence_disqualified:
                m.geofence_disqualified = True
                m.geofence_penalty_pts = -200.0
                m.events.append({"t": round(t_sec, 2), "event": "GEOFENCE_PENALTY_200"})
        else:
            m.geofence_current_breach_sec = 0.0
        self._was_out_of_fence = not in_arena

        # 3. Telemetry Link Loss (-0.2 pts/s; >10 s or >3 drops => -75 expulsion)
        if not telemetry_ok:
            if not self._was_tel_dropped:
                m.telemetry_drop_count += 1
                m.events.append({"t": round(t_sec, 2), "event": "TELEMETRY_DROP_START", "count": m.telemetry_drop_count})
            m.telemetry_missing_total_sec += dt
            m.telemetry_current_drop_sec += dt
            m.telemetry_penalty_pts = -0.2 * float(int(m.telemetry_missing_total_sec))
            if (m.telemetry_current_drop_sec > 10.0 or m.telemetry_drop_count > 3) and not m.telemetry_forced_landing:
                m.telemetry_forced_landing = True
                m.telemetry_expulsion_penalty_pts = -75.0
                m.events.append({"t": round(t_sec, 2), "event": "TELEMETRY_EXPULSION_75"})
        else:
            m.telemetry_current_drop_sec = 0.0
        self._was_tel_dropped = not telemetry_ok

        # Per Sartname Tablo 4: single-match total penalty capped at -150 (we log uncapped components too)
        raw_total = m.hss_penalty_pts + m.geofence_penalty_pts + m.telemetry_penalty_pts + m.telemetry_expulsion_penalty_pts
        m.total_penalty_pts = max(-150.0, raw_total)
        return m


def build_hss_scenario_zones(scenario: str) -> List[HssZoneSpec]:
    """Mock competition server HSS zone definitions for each repeatable scenario (all clear of paved runway N=[-20..180]m, E=[-7..7]m)."""
    if scenario == "hss_dynamic_avoidance":
        # 3 dynamic zones placed across the Talon 1400 patrol track, all cleanly over meadow grass (clear of runway asphalt)
        return [
            HssZoneSpec("hss_1", center_n_m=248.0, center_e_m=35.0,  radius_m=52.0, pre_warning_sec=2.0,  activate_sec=6.0,  deactivate_sec=52.0, zone_type="HSS"),
            HssZoneSpec("hss_2", center_n_m=390.0, center_e_m=165.0, radius_m=60.0, pre_warning_sec=10.0, activate_sec=16.0, deactivate_sec=70.0, zone_type="HSS"),
            HssZoneSpec("hss_3", center_n_m=150.0, center_e_m=205.0, radius_m=50.0, pre_warning_sec=20.0, activate_sec=26.0, deactivate_sec=85.0, zone_type="JAMMING"),
        ]
    if scenario == "hss_corridor_transit":
        # Two active HSS zones forming a realistic competition corridor (Sartname 6.3), all clear of runway
        return [
            HssZoneSpec("hss_left",  center_n_m=250.0, center_e_m=-92.0, radius_m=58.0, pre_warning_sec=0.0, activate_sec=2.0, deactivate_sec=120.0, zone_type="HSS"),
            HssZoneSpec("hss_right", center_n_m=250.0, center_e_m=102.0, radius_m=58.0, pre_warning_sec=0.0, activate_sec=2.0, deactivate_sec=120.0, zone_type="HSS"),
            HssZoneSpec("hss_far",   center_n_m=455.0, center_e_m=10.0,  radius_m=55.0, pre_warning_sec=8.0, activate_sec=14.0, deactivate_sec=120.0, zone_type="JAMMING"),
        ]
    if scenario in ("failsafe_telemetry_rtl", "failsafe_server_telemetry_loss"):
        # Active HSS zone stays cleanly over meadow grass (east of runway E=[-7..7]m) while still guarding the patrol corridor.
        return [
            HssZoneSpec("hss_rtl_block", center_n_m=195.0, center_e_m=85.0, radius_m=50.0, pre_warning_sec=0.0, activate_sec=4.0, deactivate_sec=120.0, zone_type="HSS"),
        ]
    if scenario == "failsafe_control_link_rtl":
        # Active HSS zone north-east of runway over meadow grass; aircraft dodges it on patrol and RTL return to Home orbit.
        return [
            HssZoneSpec("hss_rtl_block", center_n_m=235.0, center_e_m=58.0, radius_m=50.0, pre_warning_sec=2.0, activate_sec=6.0, deactivate_sec=60.0, zone_type="HSS"),
        ]
    if scenario in ("failsafe_geofence", "failsafe_rc_terminate", "failsafe_false_det_watchdog"):
        return [
            HssZoneSpec("hss_1", center_n_m=240.0, center_e_m=60.0, radius_m=50.0, pre_warning_sec=0.0, activate_sec=5.0, deactivate_sec=120.0, zone_type="HSS"),
        ]
    return [
        HssZoneSpec("hss_1", center_n_m=248.0, center_e_m=35.0, radius_m=52.0, pre_warning_sec=2.0, activate_sec=6.0, deactivate_sec=60.0, zone_type="HSS"),
    ]
