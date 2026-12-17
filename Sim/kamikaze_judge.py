"""
SAS Aerospace — TEKNOFEST 2026 §6.2 Kamikaze Judge, 45° Shield-Wall Geometry & KTR §4.2 FSM

Implements the exact official competition rules from:
  - TEKNOFEST 2026 Savasan IHA Sartnamesi §6.2 (pp. 19-21) & §7.2.2 Tablo 4 (p. 28)
  - SAS Aerospace KTR 2026 §4.2 (pp. 13-16) & §8.3.4 (pp. 23-24)

Key Rules Enforced Strictly (Zero Faking):
  1. QR Target Geometry: 2.0 m x 2.0 m horizontal plate on ground surrounded on 4 sides by
     45-degree outward-angled shield plates of height 3.0 m (blocks level-cruise reading).
  2. Minimum Dive Start Altitude: >= 100.0 m AGL relative to takeoff runway.
  3. Hit Zone (AV, Sekil 4): u in [0.25, 0.75], v in [0.10, 0.90].
     ZERO-TOLERANCE FULL CONTAINMENT: All 4 corners of the QR code must lie inside AV in at
     least 1 frame within [t_dive_end - 1.0 s, t_dive_end + 1.0 s].
  4. Readable QR Decode: Genuine QR text matching expected payload must be decoded in at
     least 1 frame within that 2.0 s window (KTR 4.2.5 uses consecutive multi-frame confirmation
     + checksum before emitting /api/kamikaze_bilgisi).
  5. Packet Timing: /api/kamikaze_bilgisi packet containing kamikazeBaslangicZamani,
     kamikazeBitisZamani, and qrMetni must be sent within <= 2.0 s of dive end.
  6. Safety & Scoring (Tablo 4):
       - Valid autonomous Kamikaze: +300 pts (max 1 per sortie)
       - Invalid / false Kamikaze packet: -30 pts
       - Minimum flight altitude floor violation & structural G-load audit (KTR 4.2.4 / 8.3.4)
"""
from __future__ import annotations

import hashlib
import math
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Sequence, Tuple

# Exact TEKNOFEST 2026 Sekil 4 Hit Zone (AV)
AV_U_MIN = 0.25
AV_U_MAX = 0.75
AV_V_MIN = 0.10
AV_V_MAX = 0.90

# Exact TEKNOFEST 2026 §6.2 QR Ground Target Geometry
QR_SIZE_M = 2.0
QR_HALF_M = 1.0
SHIELD_WALL_HEIGHT_M = 3.0
SHIELD_WALL_ANGLE_DEG = 45.0
SHIELD_TOP_HALF_M = QR_HALF_M + SHIELD_WALL_HEIGHT_M / math.tan(math.radians(SHIELD_WALL_ANGLE_DEG))  # 4.0 m

# Official Competition Thresholds
MIN_DIVE_START_ALT_M = 100.0
EVAL_WINDOW_HALF_SEC = 1.0     # [t_end - 1.0 s, t_end + 1.0 s] = 2.0 s window
MAX_PACKET_DELAY_MS = 2000.0
DEFAULT_PULLUP_ALT_M = 30.0    # KTR §8.3.4 pull-up threshold
DEFAULT_FLOOR_ALT_M = 20.0     # Competition minimum safe altitude floor for Kamikaze dive
KTR_NOMINAL_G_LOAD = 1.93      # KTR §4.2.4 (v=27 m/s, r=80 m -> n=1.93 g)
KTR_MAX_STRUCTURAL_G = 2.80    # KTR §8.3.4 structural limit

# Tablo 4 Points
SCORE_VALID_KAMIKAZE = 300.0
PENALTY_INVALID_KAMIKAZE = -30.0
PENALTY_HSS_PER_SEC = -5.0


def format_server_clock_dict(t_sec: float, base_hour: int = 14, base_min: int = 30, base_sec: int = 0) -> Dict[str, int]:
    total_ms = int(round(max(0.0, t_sec) * 1000.0)) + ((base_hour * 3600 + base_min * 60 + base_sec) * 1000)
    ms = total_ms % 1000
    total_s = total_ms // 1000
    sec = total_s % 60
    total_m = total_s // 60
    minute = total_m % 60
    hour = (total_m // 60) % 24
    return {"saat": hour, "dakika": minute, "saniye": sec, "milisaniye": ms}


def format_server_clock_str(t_sec: float, base_hour: int = 14, base_min: int = 30, base_sec: int = 0) -> str:
    d = format_server_clock_dict(t_sec, base_hour, base_min, base_sec)
    return f"{d['saat']:02d}:{d['dakika']:02d}:{d['saniye']:02d}.{d['milisaniye']:03d}"


def qr_text_checksum(text: str) -> str:
    """Short deterministic CRC/SHA checksum per KTR 4.2.5 text confirmation."""
    return hashlib.sha256(text.encode("utf-8")).hexdigest()[:8].upper()


def check_qr_45deg_wall_visibility(
    cam_n_m: float,
    cam_e_m: float,
    cam_alt_m: float,
    qr_n_m: float,
    qr_e_m: float,
    walls_enabled: bool = True,
) -> Tuple[bool, float, float]:
    """
    Exact 3D ray-frustum visibility check against the four 45-degree 3 m tall shield plates
    surrounding the 2 m x 2 m QR ground plate (Sartname §6.2 Sekil 3).

    Returns:
      (all_corners_clear, visible_corner_fraction [0..1], elevation_deg_to_center)
    """
    dn_c = cam_n_m - qr_n_m
    de_c = cam_e_m - qr_e_m
    horiz_c = math.hypot(dn_c, de_c)
    elev_deg = math.degrees(math.atan2(max(0.0, cam_alt_m), max(1e-6, horiz_c)))

    if not walls_enabled:
        return (cam_alt_m > 0.5), (1.0 if cam_alt_m > 0.5 else 0.0), elev_deg

    if cam_alt_m <= SHIELD_WALL_HEIGHT_M:
        # Below rim height: only visible if literally inside the 45° pit
        in_pit = abs(dn_c) < SHIELD_TOP_HALF_M and abs(de_c) < SHIELD_TOP_HALF_M
        return in_pit, (1.0 if in_pit else 0.0), elev_deg

    t_rim = SHIELD_WALL_HEIGHT_M / cam_alt_m
    # Sample 4 corners + center of the 2m x 2m QR plate
    sample_pts = [
        (-QR_HALF_M, -QR_HALF_M),
        (-QR_HALF_M, +QR_HALF_M),
        (+QR_HALF_M, +QR_HALF_M),
        (+QR_HALF_M, -QR_HALF_M),
        (0.0, 0.0),
    ]
    clear_cnt = 0
    corners_clear = 0
    for idx, (pn, pe) in enumerate(sample_pts):
        # Point where straight ray from (qr_n+pn, qr_e+pe, 0) to camera crosses z = 3.0 m
        n_at_rim = pn + t_rim * (dn_c - pn)
        e_at_rim = pe + t_rim * (de_c - pe)
        if abs(n_at_rim) <= SHIELD_TOP_HALF_M and abs(e_at_rim) <= SHIELD_TOP_HALF_M:
            clear_cnt += 1
            if idx < 4:
                corners_clear += 1

    return (corners_clear == 4), (clear_cnt / float(len(sample_pts))), elev_deg


def check_corners_fully_in_av(corners_uv: Sequence[Tuple[float, float]]) -> bool:
    """Sartname §6.2 zero-tolerance rule: ALL 4 QR corners must lie strictly inside AV."""
    if len(corners_uv) < 4:
        return False
    for u, v in corners_uv[:4]:
        if not (AV_U_MIN <= u <= AV_U_MAX and AV_V_MIN <= v <= AV_V_MAX):
            return False
    return True


def check_bbox_fully_in_av(bbox_uv: Tuple[float, float, float, float]) -> bool:
    u_min, v_min, u_max, v_max = bbox_uv
    if u_max <= u_min or v_max <= v_min:
        return False
    return (
        AV_U_MIN <= u_min
        and u_max <= AV_U_MAX
        and AV_V_MIN <= v_min
        and v_max <= AV_V_MAX
    )


@dataclass
class KamikazeFrameAudit:
    sim_time_sec: float
    fsm_state: str
    control_mode: str
    alt_agl_m: float
    airspeed_mps: float
    pitch_deg: float
    nz_g: float
    slant_range_m: float
    elevation_deg: float
    walls_enabled: bool
    gt_qr_in_frame: bool
    gt_qr_all_corners_clear: bool
    gt_qr_visible_fraction: float
    gt_qr_fully_in_av: bool
    gt_qr_bbox_uv: Tuple[float, float, float, float]
    det_detected: bool
    det_decoded: bool
    det_qr_text: str
    det_source: str
    det_fully_in_av: bool
    det_bbox_uv: Tuple[float, float, float, float]
    det_err_ex: float
    det_err_ey: float
    valid_read_count: int
    det_is_new_frame: bool = True
    det_frame_id: int = -1


@dataclass
class KamikazePacket:
    packet_id: int
    dive_start_sim_sec: float
    dive_end_sim_sec: float
    dive_start_alt_m: float
    dive_end_alt_m: float
    kamikazeBaslangicZamani: Dict[str, int]
    kamikazeBitisZamani: Dict[str, int]
    qrMetni: str
    qr_checksum: str
    packet_sent_sim_sec: float
    packet_delay_ms: float
    detector_source: str
    consecutive_reads: int
    total_reads: int
    delivery_mode: str = "local_in_memory_no_http"
    http_status: Optional[int] = None
    # Judge verdict fields (filled independently by KamikazeJudgeEvaluator)
    judge_valid: bool = False
    judge_reason: str = "PENDING"
    judge_score_delta: float = 0.0
    window_frames_total: int = 0
    window_frames_gt_full_av: int = 0
    window_frames_decoded_match: int = 0
    window_unique_decoded_frames: int = 0


class KamikazeStateMachine:
    """
    SAS Aerospace KTR §4.2 Kamikaze Mission State Machine:
      APPROACH -> DIVE_ALIGN -> DIVING -> QR_CONFIRMED -> PULL_UP -> CLIMB_OUT -> COMPLETE
                                       \\-> ABORT_PULL_UP -> CLIMB_OUT (if floor reached before read)
    """

    def __init__(
        self,
        expected_qr_text: str = "milliTeknoloji",
        consecutive_reads_required: int = 2,
        pullup_alt_m: float = DEFAULT_PULLUP_ALT_M,
        min_dive_start_alt_m: float = MIN_DIVE_START_ALT_M,
        climb_target_alt_m: float = 105.0,
    ) -> None:
        self.expected_qr_text = expected_qr_text
        self.consecutive_reads_required = max(1, int(consecutive_reads_required))
        self.pullup_alt_m = float(pullup_alt_m)
        self.min_dive_start_alt_m = float(min_dive_start_alt_m)
        self.climb_target_alt_m = float(climb_target_alt_m)

        self.state: str = "APPROACH"
        self.dive_start_sim_sec: Optional[float] = None
        self.dive_start_alt_m: float = 0.0
        self.dive_end_sim_sec: Optional[float] = None
        self.dive_end_alt_m: float = 0.0
        self.last_decoded_text: str = ""
        self.confirmed_qr_text: str = ""
        self.consecutive_reads: int = 0
        self.total_successful_reads: int = 0
        self.packet_sent: bool = False
        self.abort_reason: str = ""
        self._confirm_hold_sec: float = 0.0
        self._packet_counter: int = 0
        self._last_counted_frame_id: int = -1

    def trigger_dive_start(self, sim_time_sec: float, alt_agl_m: float) -> None:
        self.state = "DIVING"
        self.dive_start_sim_sec = sim_time_sec
        self.dive_start_alt_m = alt_agl_m
        self.consecutive_reads = 0
        self.last_decoded_text = ""

    def update(
        self,
        *,
        sim_time_sec: float,
        dt: float,
        alt_agl_m: float,
        horiz_dist_m: float,
        heading_err_deg: float,
        det_detected: bool,
        det_decoded: bool,
        det_qr_text: str,
        det_fully_in_av: bool,
        det_area_pct: float,
        detector_source: str,
        det_is_new_frame: bool = True,
        det_frame_id: int = -1,
        dive_entry_dist_m: float = 135.0,
        allow_below_100m_start: bool = False,
    ) -> Optional[KamikazePacket]:
        """Advance FSM and emit a KamikazePacket when KTR 4.2.5 independent multi-frame confirmation succeeds."""
        emitted: Optional[KamikazePacket] = None

        # Strictly guard against counting the same camera frame twice (e.g. 8-10 FPS camera polled at 25 Hz)
        is_fresh_decode = (
            det_is_new_frame
            and det_decoded
            and bool(det_qr_text)
            and (det_frame_id < 0 or det_frame_id != self._last_counted_frame_id)
        )

        if self.state == "APPROACH":
            # Transition to DIVE_ALIGN when lined up and closing toward entry corridor
            if horiz_dist_m <= dive_entry_dist_m + 55.0 and abs(heading_err_deg) <= 22.0:
                self.state = "DIVE_ALIGN"

        elif self.state == "DIVE_ALIGN":
            alt_ok = allow_below_100m_start or (alt_agl_m >= self.min_dive_start_alt_m + 2.0)
            if horiz_dist_m <= dive_entry_dist_m and abs(heading_err_deg) <= 14.0 and alt_ok:
                self.trigger_dive_start(sim_time_sec, alt_agl_m)

        elif self.state == "DIVING":
            # Track real QR decodes on INDEPENDENT camera frames only (KTR 4.2.5)
            if is_fresh_decode:
                if det_frame_id >= 0:
                    self._last_counted_frame_id = det_frame_id
                self.total_successful_reads += 1
                if det_qr_text == self.last_decoded_text:
                    self.consecutive_reads += 1
                else:
                    self.last_decoded_text = det_qr_text
                    self.consecutive_reads = 1

                if (
                    not self.packet_sent
                    and self.consecutive_reads >= self.consecutive_reads_required
                    and det_fully_in_av
                ):
                    self.confirmed_qr_text = det_qr_text
                    self.dive_end_sim_sec = sim_time_sec
                    self.dive_end_alt_m = alt_agl_m
                    self.state = "QR_CONFIRMED"
                    self.packet_sent = True
                    self._packet_counter += 1
                    self._confirm_hold_sec = 0.0
                    d_start = self.dive_start_sim_sec if self.dive_start_sim_sec is not None else max(0.0, sim_time_sec - 4.0)
                    emitted = KamikazePacket(
                        packet_id=self._packet_counter,
                        dive_start_sim_sec=d_start,
                        dive_end_sim_sec=sim_time_sec,
                        dive_start_alt_m=self.dive_start_alt_m,
                        dive_end_alt_m=alt_agl_m,
                        kamikazeBaslangicZamani=format_server_clock_dict(d_start),
                        kamikazeBitisZamani=format_server_clock_dict(sim_time_sec),
                        qrMetni=det_qr_text,
                        qr_checksum=qr_text_checksum(det_qr_text),
                        packet_sent_sim_sec=sim_time_sec,
                        packet_delay_ms=0.0,
                        detector_source=detector_source,
                        consecutive_reads=self.consecutive_reads,
                        total_reads=self.total_successful_reads,
                    )

            # Safety pull-up trigger (KTR 4.2.4 & 8.3.4): minimum safe altitude OR excessive close-range area OR flew past target
            if self.state == "DIVING":
                eff_pullup_alt = self.pullup_alt_m - (3.0 if self.consecutive_reads >= 1 else 0.0)
                if alt_agl_m <= eff_pullup_alt:
                    self.abort_reason = f"MIN_ALT_PULLUP ({alt_agl_m:.1f}m <= {eff_pullup_alt:.1f}m)"
                    self.state = "ABORT_PULL_UP"
                elif det_area_pct >= 18.0:
                    self.abort_reason = f"EXCESSIVE_CLOSING_AREA ({det_area_pct:.1f}%)"
                    self.state = "ABORT_PULL_UP"
                elif horiz_dist_m < 8.0 and alt_agl_m < 42.0:
                    self.abort_reason = "PASSED_OVER_TARGET_WITHOUT_CONFIRM"
                    self.state = "ABORT_PULL_UP"

        elif self.state == "QR_CONFIRMED":
            # Keep counting genuinely new decoded frames briefly as we initiate smooth pull-up
            if is_fresh_decode:
                if det_frame_id >= 0:
                    self._last_counted_frame_id = det_frame_id
                self.total_successful_reads += 1
            self._confirm_hold_sec += dt
            if alt_agl_m <= self.pullup_alt_m + 10.0 or self._confirm_hold_sec >= 0.08 or horiz_dist_m <= 28.0:
                self.state = "PULL_UP"

        elif self.state in ("PULL_UP", "ABORT_PULL_UP"):
            if is_fresh_decode:
                if det_frame_id >= 0:
                    self._last_counted_frame_id = det_frame_id
                self.total_successful_reads += 1
                # If pull-up initiated right as QR entered decode range, confirm genuine independent multi-frame AV decode
                if not self.packet_sent and det_fully_in_av:
                    if det_qr_text == self.last_decoded_text:
                        self.consecutive_reads += 1
                    else:
                        self.last_decoded_text = det_qr_text
                        self.consecutive_reads = 1
                    if self.consecutive_reads >= self.consecutive_reads_required:
                        self.confirmed_qr_text = det_qr_text
                        self.dive_end_sim_sec = sim_time_sec
                        self.dive_end_alt_m = alt_agl_m
                        self.packet_sent = True
                        self.state = "PULL_UP"
                        self._packet_counter += 1
                        d_start = self.dive_start_sim_sec if self.dive_start_sim_sec is not None else max(0.0, sim_time_sec - 4.0)
                        emitted = KamikazePacket(
                            packet_id=self._packet_counter,
                            dive_start_sim_sec=d_start,
                            dive_end_sim_sec=sim_time_sec,
                            dive_start_alt_m=self.dive_start_alt_m,
                            dive_end_alt_m=alt_agl_m,
                            kamikazeBaslangicZamani=format_server_clock_dict(d_start),
                            kamikazeBitisZamani=format_server_clock_dict(sim_time_sec),
                            qrMetni=det_qr_text,
                            qr_checksum=qr_text_checksum(det_qr_text),
                            packet_sent_sim_sec=sim_time_sec,
                            packet_delay_ms=0.0,
                            detector_source=detector_source,
                            consecutive_reads=self.consecutive_reads,
                            total_reads=self.total_successful_reads,
                        )
            # Once safely climbing out past 55 m AGL, enter CLIMB_OUT
            if alt_agl_m >= max(55.0, self.pullup_alt_m + 22.0):
                self.state = "CLIMB_OUT"

        elif self.state == "CLIMB_OUT":
            if alt_agl_m >= self.climb_target_alt_m - 6.0:
                self.state = "COMPLETE"

        return emitted


class KamikazeJudgeEvaluator:
    """
    Independent TEKNOFEST 2026 §6.2 & §7.2.2 Kamikaze Judge.
    Audits packets strictly against Ground-Truth QR corner projections, 45° shield-wall
    line-of-sight, telemetry dive start altitude (>=100 m), 2 s window rules, and safety limits.
    """

    def __init__(
        self,
        expected_qr_text: str = "milliTeknoloji",
        floor_alt_m: float = DEFAULT_FLOOR_ALT_M,
        max_structural_g: float = KTR_MAX_STRUCTURAL_G,
    ) -> None:
        self.expected_qr_text = expected_qr_text
        self.floor_alt_m = float(floor_alt_m)
        self.max_structural_g = float(max_structural_g)

        self.frame_audits: List[KamikazeFrameAudit] = []
        self.packets: List[KamikazePacket] = []
        self.valid_kamikaze_awarded: bool = False
        self.total_score: float = 0.0
        self.hss_violation_sec: float = 0.0
        self.hss_penalty_pts: float = 0.0
        self.min_alt_agl_m: float = 9999.0
        self.max_nz_g: float = 1.0
        self.max_dive_speed_mps: float = 0.0
        self.max_dive_pitch_deg: float = 0.0
        self.floor_breach_sec: float = 0.0
        self.structural_g_exceeded: bool = False

    def record_frame(self, audit: KamikazeFrameAudit, dt: float, in_active_hss: bool = False) -> None:
        self.frame_audits.append(audit)
        if audit.alt_agl_m < self.min_alt_agl_m:
            self.min_alt_agl_m = audit.alt_agl_m
        if audit.nz_g > self.max_nz_g:
            self.max_nz_g = audit.nz_g
        if audit.nz_g > self.max_structural_g:
            self.structural_g_exceeded = True
        if audit.fsm_state in ("DIVING", "QR_CONFIRMED", "PULL_UP", "ABORT_PULL_UP"):
            if audit.airspeed_mps > self.max_dive_speed_mps:
                self.max_dive_speed_mps = audit.airspeed_mps
            if -audit.pitch_deg > self.max_dive_pitch_deg:
                self.max_dive_pitch_deg = -audit.pitch_deg
        if audit.alt_agl_m < self.floor_alt_m:
            self.floor_breach_sec += dt
        if in_active_hss:
            self.hss_violation_sec += dt
            self.hss_penalty_pts = math.floor(self.hss_violation_sec) * PENALTY_HSS_PER_SEC

    def submit_packet(self, pkt: KamikazePacket) -> KamikazePacket:
        self.packets.append(pkt)
        return pkt

    def finalize_verdicts(self) -> Dict[str, object]:
        """Evaluate all submitted packets using the full recorded timeline ([t_end - 1s, t_end + 1s])."""
        self.total_score = 0.0
        self.valid_kamikaze_awarded = False

        for pkt in self.packets:
            reasons: List[str] = []

            # Rule 1: Dive start altitude >= 100.0 m AGL
            if pkt.dive_start_alt_m < MIN_DIVE_START_ALT_M:
                reasons.append(f"DIVE_START_ALT_LOW ({pkt.dive_start_alt_m:.1f}m < {MIN_DIVE_START_ALT_M:.0f}m)")

            # Rule 2: Packet delivery timing <= 2.0 s after dive end
            if pkt.packet_delay_ms > MAX_PACKET_DELAY_MS:
                reasons.append(f"PACKET_LATE ({pkt.packet_delay_ms:.0f}ms > {MAX_PACKET_DELAY_MS:.0f}ms)")

            # Rule 3: QR text must match exact expected payload
            if pkt.qrMetni != self.expected_qr_text:
                reasons.append(f"QR_TEXT_MISMATCH (got='{pkt.qrMetni}', expected='{self.expected_qr_text}')")

            # Rule 4: 2-second window around dive_end_sim_sec ([t_end - 1.0, t_end + 1.0])
            t0 = pkt.dive_end_sim_sec - EVAL_WINDOW_HALF_SEC
            t1 = pkt.dive_end_sim_sec + EVAL_WINDOW_HALF_SEC
            win = [f for f in self.frame_audits if t0 <= f.sim_time_sec <= t1]
            pkt.window_frames_total = len(win)
            full_av_frames = [
                f for f in win
                if f.gt_qr_in_frame and f.gt_qr_all_corners_clear and f.gt_qr_fully_in_av
            ]
            decoded_frames = [
                f for f in win
                if f.det_is_new_frame and f.det_decoded and f.det_qr_text == self.expected_qr_text
            ]
            unique_ids = {f.det_frame_id for f in decoded_frames if f.det_frame_id >= 0}
            unique_decoded_cnt = len(unique_ids) if unique_ids else len(decoded_frames)
            autonomous_frames = [f for f in win if f.control_mode == "AUTONOMOUS"]

            pkt.window_frames_gt_full_av = len(full_av_frames)
            pkt.window_frames_decoded_match = len(decoded_frames)
            pkt.window_unique_decoded_frames = unique_decoded_cnt

            if not win:
                reasons.append("NO_FRAMES_IN_2S_WINDOW")
            if len(full_av_frames) < 1:
                reasons.append("QR_NOT_FULLY_IN_AV_ZERO_TOLERANCE")
            if len(decoded_frames) < 1:
                reasons.append("QR_NOT_DECODED_IN_2S_WINDOW")
            if len(autonomous_frames) < len(win):
                reasons.append("NOT_FULLY_AUTONOMOUS")

            if not reasons:
                pkt.judge_valid = True
                if not self.valid_kamikaze_awarded:
                    self.valid_kamikaze_awarded = True
                    pkt.judge_score_delta = SCORE_VALID_KAMIKAZE
                    pkt.judge_reason = "VALID_AUTONOMOUS_KAMIKAZE (+300)"
                else:
                    pkt.judge_score_delta = 0.0
                    pkt.judge_reason = "VALID_DUPLICATE_NO_EXTRA_PTS (max 1/sortie)"
            else:
                pkt.judge_valid = False
                pkt.judge_score_delta = PENALTY_INVALID_KAMIKAZE
                pkt.judge_reason = "INVALID: " + "; ".join(reasons)

            self.total_score += pkt.judge_score_delta

        # Include HSS penalty if applicable
        self.total_score += self.hss_penalty_pts

        # Theoretical KTR 4.2.4 G-load estimate for comparison
        v_dive = max(18.0, self.max_dive_speed_mps)
        ktr_n_est = 1.0 + (v_dive * v_dive) / (80.0 * 9.81)

        return {
            "valid_kamikaze": self.valid_kamikaze_awarded,
            "packets_submitted": len(self.packets),
            "packets_valid": sum(1 for p in self.packets if p.judge_valid),
            "packets_invalid": sum(1 for p in self.packets if not p.judge_valid),
            "total_score": round(self.total_score, 2),
            "hss_violation_sec": round(self.hss_violation_sec, 3),
            "hss_penalty_pts": round(self.hss_penalty_pts, 2),
            "min_alt_agl_m": round(self.min_alt_agl_m, 2) if self.min_alt_agl_m < 9000.0 else 0.0,
            "configured_floor_alt_m": round(self.floor_alt_m, 2),
            "floor_alt_note": "[ASSUMPTION] Configurable floor; TEKNOFEST 2026 field min/max altitude limits are announced on competition day.",
            "floor_breach_sec": round(self.floor_breach_sec, 3),
            "max_nz_g": round(self.max_nz_g, 3),
            "structural_g_exceeded": self.structural_g_exceeded,
            "max_dive_speed_mps": round(self.max_dive_speed_mps, 2),
            "max_dive_pitch_deg": round(self.max_dive_pitch_deg, 2),
            "ktr_424_theoretical_n_r80": round(ktr_n_est, 3),
        }
