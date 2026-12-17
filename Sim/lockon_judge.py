"""
SAS Aerospace — TEKNOFEST 2026 Sartname Section 6.1.1 Lock-On State Machine & Judge Evaluator

Strictly separates:
  1. LockOnStateMachine (Onboard Mission Logic — KTR Section 4.1):
       SEARCH -> DETECT -> TRACK -> LOCK_CANDIDATE -> LOCK_CONFIRMED -> PACKET_SENT
     Operates ONLY on detector outputs (AH box, target_id, control_mode), using the
     recommended >= 6.0% threshold for lock submission margin.
  2. CompetitionJudgeEvaluator (Post-hoc / Real-time Independent Judge Audit):
     Compares the detector's AH box against Unreal's Ground-Truth HH projection under
     the exact 2026 Sartname 6.1.1 rules:
       - AV Hit Zone: u in [0.25, 0.75], v in [0.10, 0.90]
       - Target center (HH) AND AH center inside AV
       - Target center (HH) inside AH rectangle
       - AH covers >= 90% of true HH airframe box
       - |cx_AH - cx_HH| <= w_HH / 2  and  |cy_AH - cy_HH| <= h_HH / 2
       - True HH occupies >= 5% of frame width or height
       - Continuous >= 4.0 s lock (5% / 200 ms mid-interval frame-drop review tolerance;
         explicitly NOT applied at lock start or lock end)
       - Autonomous mode active BEFORE target entered AV (>= 5% size) and throughout
       - Cannot lock onto the same rival aircraft twice in a row (requires switching target)
       - Lock packet submitted within <= 2.0 s of lock end
"""
from __future__ import annotations

from dataclasses import dataclass, field
from datetime import datetime, timezone
from typing import Dict, List, Optional, Tuple


AV_U_MIN, AV_U_MAX = 0.25, 0.75
AV_V_MIN, AV_V_MAX = 0.10, 0.90


def format_server_clock(sim_time_sec: float, epoch_utc: Optional[datetime] = None) -> str:
    """Format competition server clock HH:MM:SS.mmm (millisecond precision)."""
    if epoch_utc is None:
        now = datetime.now(timezone.utc)
        return f"{now.hour:02d}:{now.minute:02d}:{now.second:02d}.{now.microsecond // 1000:03d}"
    ms_total = int(round(sim_time_sec * 1000.0))
    ts = epoch_utc.timestamp() + ms_total / 1000.0
    dt = datetime.fromtimestamp(ts, tz=timezone.utc)
    return f"{dt.hour:02d}:{dt.minute:02d}:{dt.second:02d}.{dt.microsecond // 1000:03d}"


def in_av(u: float, v: float) -> bool:
    return (AV_U_MIN <= u <= AV_U_MAX) and (AV_V_MIN <= v <= AV_V_MAX)


@dataclass
class LockPacket:
    packet_id: int
    target_id: str
    detector_source: str
    control_mode: str
    lock_start_sim_s: float
    lock_end_sim_s: float
    lock_duration_s: float
    server_start_clock: str
    server_end_clock: str
    packet_delay_ms: float
    ah_box_uv: Tuple[float, float, float, float]
    packet_delay_source: str = "local_simulation_scheduling_estimate"
    judge_verdict: str = "PENDING"
    judge_points: int = 0


@dataclass
class JudgeFrameAudit:
    valid_frame: bool
    hh_in_av: bool
    ah_center_in_av: bool
    hh_center_in_ah: bool
    center_aligned: bool
    coverage_pct: float
    iou: float
    hh_size_pct: float
    meets_5pct: bool
    meets_6pct: bool
    autonomous_valid: bool
    not_repeat_target: bool
    continuous_valid_sec: float
    verdict: str


class LockOnStateMachine:
    """KTR 4.1 onboard mission FSM: SEARCH -> DETECT -> TRACK -> LOCK_CANDIDATE -> LOCK_CONFIRMED -> PACKET_SENT."""

    def __init__(
        self,
        required_lock_sec: float = 4.0,
        submit_min_size_pct: float = 6.0,
        detect_confirm_frames: int = 2,
        track_loss_grace_sec: float = 0.6,
        require_different_target_if_multi: bool = True,
    ):
        self.required_lock_sec = required_lock_sec
        self.submit_min_size_pct = submit_min_size_pct
        self.detect_confirm_frames = detect_confirm_frames
        self.track_loss_grace_sec = track_loss_grace_sec
        self.require_different_target_if_multi = require_different_target_if_multi

        self.state: str = "SEARCH"
        self.active_target_id: str = "rival_1"
        self.last_locked_target_id: str = ""
        self.detect_streak: int = 0
        self.time_since_detect_sec: float = 99.0

        self.lock_timer_sec: float = 0.0
        self.lock_start_sim_s: float = -1.0
        self.lock_start_clock: str = ""
        self.locks_confirmed: int = 0
        self.packets_sent: List[LockPacket] = []

        # Autonomous-before-AV rule tracking
        self._was_in_av_with_size: bool = False
        self._autonomous_before_entry: bool = True
        self._packet_flash_timer: float = 0.0

    def step(
        self,
        sim_time_sec: float,
        dt: float,
        detected: bool,
        target_id: str,
        ah_box_uv: Tuple[float, float, float, float],
        bbox_max_pct: float,
        detector_source: str,
        control_mode: str,
        available_rivals: List[str],
        server_clock: str,
    ) -> Optional[LockPacket]:
        """Advance onboard FSM by dt. Returns a LockPacket when PACKET_SENT triggers."""
        dt = max(0.0, min(0.25, dt))
        ctrl = control_mode.upper()

        if self._packet_flash_timer > 0.0:
            self._packet_flash_timer = max(0.0, self._packet_flash_timer - dt)

        u0, v0, u1, v1 = ah_box_uv
        cx, cy = 0.5 * (u0 + u1), 0.5 * (v0 + v1)
        ah_in_av = detected and in_av(cx, cy)
        meets_size = detected and (bbox_max_pct >= self.submit_min_size_pct)
        in_av_with_size = ah_in_av and meets_size

        # Enforce Sartname 6.1.1: autonomous mode must be active BEFORE entering AV with >=5% size
        if in_av_with_size and not self._was_in_av_with_size:
            self._autonomous_before_entry = (ctrl == "AUTONOMOUS")
        elif not in_av_with_size:
            self._autonomous_before_entry = True
        self._was_in_av_with_size = in_av_with_size

        # Enforce no consecutive lock on the exact same aircraft when multiple rivals are active
        multi_rivals = len(available_rivals) > 1
        target_blocked = (
            self.require_different_target_if_multi
            and multi_rivals
            and bool(self.last_locked_target_id)
            and target_id == self.last_locked_target_id
        )

        if not detected:
            self.detect_streak = 0
            self.time_since_detect_sec += dt
            self.lock_timer_sec = 0.0
            self.lock_start_sim_s = -1.0
            if self._packet_flash_timer > 0.0:
                self.state = "PACKET_SENT"
            elif self.time_since_detect_sec > self.track_loss_grace_sec:
                self.state = "SEARCH"
            return None

        self.time_since_detect_sec = 0.0
        self.detect_streak += 1
        self.active_target_id = target_id

        if self.detect_streak < self.detect_confirm_frames:
            self.state = "DETECT"
            self.lock_timer_sec = 0.0
            return None

        if in_av_with_size and not target_blocked:
            if self.lock_timer_sec <= 0.0:
                self.lock_start_sim_s = sim_time_sec
                self.lock_start_clock = server_clock
            self.lock_timer_sec += dt

            if self.lock_timer_sec >= self.required_lock_sec:
                self.state = "LOCK_CONFIRMED"
                self.locks_confirmed += 1
                self.last_locked_target_id = target_id
                eff_mode = "AUTONOMOUS" if (ctrl == "AUTONOMOUS" and self._autonomous_before_entry) else "MANUAL"
                pkt = LockPacket(
                    packet_id=self.locks_confirmed,
                    target_id=target_id,
                    detector_source=detector_source,
                    control_mode=eff_mode,
                    lock_start_sim_s=self.lock_start_sim_s,
                    lock_end_sim_s=sim_time_sec,
                    lock_duration_s=self.lock_timer_sec,
                    server_start_clock=self.lock_start_clock,
                    server_end_clock=server_clock,
                    # This runner forms the packet synchronously; no external judge
                    # transport exists here. Keep local scheduling overrun explicit
                    # instead of inventing a fixed network latency.
                    packet_delay_ms=max(
                        0.0,
                        (sim_time_sec - self.lock_start_sim_s - self.required_lock_sec) * 1000.0,
                    ),
                    ah_box_uv=ah_box_uv,
                )
                self.packets_sent.append(pkt)
                self.state = "PACKET_SENT"
                self._packet_flash_timer = 1.5
                self.lock_timer_sec = 0.0
                self.lock_start_sim_s = -1.0

                # Automatically switch desired target when multiple rivals exist
                if multi_rivals:
                    others = [r for r in available_rivals if r != target_id]
                    if others:
                        self.active_target_id = others[0]
                return pkt

            self.state = "LOCK_CANDIDATE"
            return None

        # Detected & confirmed, but not yet inside AV with required size (or blocked repeat target)
        self.lock_timer_sec = 0.0
        self.lock_start_sim_s = -1.0
        self.state = "PACKET_SENT" if self._packet_flash_timer > 0.0 else "TRACK"
        return None


class CompetitionJudgeEvaluator:
    """
    Independent TEKNOFEST 2026 Sartname 6.1.1 Judge Audit.
    Never used to steer the aircraft; strictly audits Detector AH vs Ground-Truth HH.
    """

    def __init__(self, required_lock_sec: float = 4.0, rule_min_size_pct: float = 5.0):
        self.required_lock_sec = required_lock_sec
        self.rule_min_size_pct = rule_min_size_pct
        self.continuous_valid_sec: float = 0.0
        self.max_continuous_valid_sec: float = 0.0
        self.valid_autonomous_locks: int = 0
        self.valid_manual_locks: int = 0
        self.false_lock_penalties: int = 0
        self.last_valid_locked_target: str = ""
        self._was_hh_in_av: bool = False
        self._auto_before_entry: bool = True
        self._mid_drop_accum_sec: float = 0.0

    def evaluate_frame(
        self,
        dt: float,
        detected: bool,
        target_id: str,
        ah_box_uv: Tuple[float, float, float, float],
        control_mode: str,
        gt_rival: Optional[dict],
        multi_rivals_active: bool = False,
    ) -> JudgeFrameAudit:
        dt = max(0.0, min(0.25, dt))
        ctrl = control_mode.upper()

        if not gt_rival or not gt_rival.get("active", False):
            self.continuous_valid_sec = 0.0
            self._mid_drop_accum_sec = 0.0
            return JudgeFrameAudit(
                False, False, False, False, False, 0.0, 0.0, 0.0, False, False,
                ctrl == "AUTONOMOUS", True, 0.0, "NO_GT_TARGET"
            )

        hh_box = gt_rival.get("hh_box_uv", [0.0, 0.0, 0.0, 0.0])
        hh_c = gt_rival.get("center_uv", [-1.0, -1.0])
        hh_u0, hh_v0, hh_u1, hh_v1 = [float(x) for x in hh_box]
        hh_cx, hh_cy = float(hh_c[0]), float(hh_c[1])
        hh_w = max(0.0, hh_u1 - hh_u0)
        hh_h = max(0.0, hh_v1 - hh_v0)
        hh_size_pct = float(gt_rival.get("bbox_max_pct", max(hh_w, hh_h) * 100.0))
        hh_in_av = bool(gt_rival.get("in_av", in_av(hh_cx, hh_cy)))
        meets_5 = hh_size_pct >= self.rule_min_size_pct
        meets_6 = hh_size_pct >= 6.0

        # Track autonomous entry rule against true HH
        hh_av_sized = hh_in_av and meets_5
        if hh_av_sized and not self._was_hh_in_av:
            self._auto_before_entry = (ctrl == "AUTONOMOUS")
        elif not hh_av_sized:
            self._auto_before_entry = True
        self._was_hh_in_av = hh_av_sized

        not_repeat = (
            not multi_rivals_active
            or not self.last_valid_locked_target
            or (target_id != self.last_valid_locked_target)
        )

        if not detected or hh_w <= 1e-6 or hh_h <= 1e-6:
            # 5% (200 ms) mid-lock frame drop tolerance (never at start!)
            if self.continuous_valid_sec > 0.2 and (self._mid_drop_accum_sec + dt) <= 0.20:
                self._mid_drop_accum_sec += dt
            else:
                self.continuous_valid_sec = 0.0
                self._mid_drop_accum_sec = 0.0
            return JudgeFrameAudit(
                False, hh_in_av, False, False, False, 0.0, 0.0, hh_size_pct,
                meets_5, meets_6, ctrl == "AUTONOMOUS" and self._auto_before_entry,
                not_repeat, self.continuous_valid_sec, "NO_DETECTION"
            )

        ah_u0, ah_v0, ah_u1, ah_v1 = ah_box_uv
        ah_w = max(0.0, ah_u1 - ah_u0)
        ah_h = max(0.0, ah_v1 - ah_v0)
        ah_cx, ah_cy = 0.5 * (ah_u0 + ah_u1), 0.5 * (ah_v0 + ah_v1)

        inter_w = max(0.0, min(ah_u1, hh_u1) - max(ah_u0, hh_u0))
        inter_h = max(0.0, min(ah_v1, hh_v1) - max(ah_v0, hh_v0))
        inter_area = inter_w * inter_h
        hh_area = max(1e-9, hh_w * hh_h)
        ah_area = ah_w * ah_h
        union_area = max(1e-9, ah_area + hh_area - inter_area)

        cov_pct = (inter_area / hh_area) * 100.0
        iou = inter_area / union_area

        ah_in_av = in_av(ah_cx, ah_cy)
        hh_in_ah = (ah_u0 <= hh_cx <= ah_u1) and (ah_v0 <= hh_cy <= ah_v1)
        center_aligned = (abs(ah_cx - hh_cx) <= hh_w * 0.5) and (abs(ah_cy - hh_cy) <= hh_h * 0.5)
        auto_valid = (ctrl == "AUTONOMOUS") and self._auto_before_entry

        valid = hh_in_av and ah_in_av and hh_in_ah and center_aligned and (cov_pct >= 90.0) and meets_5 and not_repeat

        if valid:
            self.continuous_valid_sec += dt
            self.max_continuous_valid_sec = max(self.max_continuous_valid_sec, self.continuous_valid_sec)
            verdict = "AUTO_LOCKING" if auto_valid else "MANUAL_LOCKING"
            if self.continuous_valid_sec >= self.required_lock_sec:
                verdict = "AUTO_LOCK_VALID" if auto_valid else "MANUAL_LOCK_VALID"
        else:
            if self.continuous_valid_sec > 0.2 and (self._mid_drop_accum_sec + dt) <= 0.20:
                self._mid_drop_accum_sec += dt
            else:
                self.continuous_valid_sec = 0.0
                self._mid_drop_accum_sec = 0.0

            if not hh_in_av:
                verdict = "OUTSIDE_AV"
            elif not meets_5:
                verdict = "TOO_SMALL_<5%"
            elif cov_pct < 90.0:
                verdict = "LOW_COVERAGE_<90%"
            elif not hh_in_ah or not center_aligned:
                verdict = "CENTER_OFFSET"
            elif not not_repeat:
                verdict = "REPEAT_TARGET_BLOCKED"
            else:
                verdict = "INVALID_BOX"

        return JudgeFrameAudit(
            valid_frame=valid,
            hh_in_av=hh_in_av,
            ah_center_in_av=ah_in_av,
            hh_center_in_ah=hh_in_ah,
            center_aligned=center_aligned,
            coverage_pct=cov_pct,
            iou=iou,
            hh_size_pct=hh_size_pct,
            meets_5pct=meets_5,
            meets_6pct=meets_6,
            autonomous_valid=auto_valid,
            not_repeat_target=not_repeat,
            continuous_valid_sec=self.continuous_valid_sec,
            verdict=verdict,
        )

    def audit_submitted_packet(self, pkt: LockPacket, multi_rivals_active: bool) -> LockPacket:
        """Score a submitted lock packet against Sartname 6.1.1 / Table 4."""
        if pkt.packet_delay_ms > 2000.0:
            pkt.judge_verdict = "PENALTY_LATE_PACKET"
            pkt.judge_points = -30
            self.false_lock_penalties += 1
        elif multi_rivals_active and self.last_valid_locked_target == pkt.target_id:
            pkt.judge_verdict = "PENALTY_SAME_TARGET"
            pkt.judge_points = -30
            self.false_lock_penalties += 1
        elif self.continuous_valid_sec < self.required_lock_sec:
            pkt.judge_verdict = f"PENALTY_INSUFFICIENT_VALID_LOCK ({self.continuous_valid_sec:.2f}s)"
            pkt.judge_points = -30
            self.false_lock_penalties += 1
        elif pkt.control_mode == "AUTONOMOUS" and self._auto_before_entry:
            pkt.judge_verdict = "VALID_AUTONOMOUS_LOCK"
            pkt.judge_points = 500
            self.valid_autonomous_locks += 1
            self.last_valid_locked_target = pkt.target_id
        else:
            pkt.judge_verdict = "VALID_MANUAL_LOCK"
            pkt.judge_points = 50
            self.valid_manual_locks += 1
            self.last_valid_locked_target = pkt.target_id

        # Reset judge continuous timer after packet audit
        self.continuous_valid_sec = 0.0
        self._mid_drop_accum_sec = 0.0
        return pkt
