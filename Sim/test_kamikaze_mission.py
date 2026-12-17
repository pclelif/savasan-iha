#!/usr/bin/env python3
"""
SAS Aerospace — Automated Verification Suite for Kamikaze (QR Dive) Mission (L_KamikazeTest)

Tests (zero faking — real ISO 18004 pixel decoding + real 200 Hz JSBSim 6-DoF):
  1. ISO 18004 QR Encoder + Reed-Solomon Error Correction + Perspective/Rotated Pixel Decoder
  2. TEKNOFEST 2026 §6.2 Judge Unit Tests:
       - 45° 3 m shield-wall occlusion blocks level-cruise reading & clears during steep dive
       - Minimum dive start altitude >= 100 m enforcement
       - Zero-tolerance full-AV containment (all 4 corners strictly inside [0.25..0.75]x[0.10..0.90])
       - 2 s evaluation window & <= 2 s packet deadline
       - Wrong QR text -> -30 penalty
  3. Headless 6-DoF JSBSim `kamikaze_standard_dive` (45° walls ON, real pixel QR decode -> +300)
  4. Headless 6-DoF JSBSim `kamikaze_open_runway` (walls OFF, reference-video style -> +300)
  5. Headless 6-DoF JSBSim `kamikaze_crosswind` (4.0 m/s crosswind -> +300)
  6. Headless 6-DoF JSBSim `kamikaze_hss_approach` (KTR §5 HSS avoidance + valid Kamikaze, 0.00 s HSS viol)
  7. Headless 6-DoF JSBSim `kamikaze_low_alt_abort` (unreadable QR -> automatic safe pull-up, 0 false packet)
  8. KTR §8.3.4 6-panel chart generation verification
"""
from __future__ import annotations

import io
import json
import math
import os
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import numpy as np
from PIL import Image

SIM_DIR = os.path.dirname(os.path.abspath(__file__))
TOOLS_DIR = os.path.join(SIM_DIR, "tools")
sys.path.insert(0, SIM_DIR)
sys.path.insert(0, TOOLS_DIR)

from qr_codec import (
    KamikazeQrDetector,
    compute_homography,
    decode_qr_matrix,
    encode_qr_matrix,
    render_qr_image,
)
from kamikaze_judge import (
    KamikazeFrameAudit,
    KamikazeJudgeEvaluator,
    KamikazePacket,
    KamikazeStateMachine,
    check_corners_fully_in_av,
    check_qr_45deg_wall_visibility,
    format_server_clock_dict,
    qr_text_checksum,
)
from kamikaze_mission_runner import run_kamikaze_mission
from analyze_kamikaze_log import generate_kamikaze_chart


def test_1_qr_codec_and_real_pixel_decode() -> None:
    print("[TEST 1] ISO 18004 QR Codec, Reed-Solomon ECC & Perspective Pixel Decoding ...")
    for payload in ("milliTeknoloji", "TEKNOFEST2026", "SAS_KMKZ_2026"):
        mat = encode_qr_matrix(payload, ec_level="M")
        assert decode_qr_matrix(mat) == payload
        # Corrupt 3 data modules and prove RS corrects them
        corrupted = mat.copy()
        corrupted[10, 12] ^= 1
        corrupted[13, 14] ^= 1
        corrupted[16, 11] ^= 1
        assert decode_qr_matrix(corrupted) == payload

    # Render rotated, perspective-foreshortened QR onto noisy runway + sky background
    qr_img, _ = render_qr_image("milliTeknoloji", size_px=512, quiet_modules=2, ec_level="M", version=1)
    qr_arr = np.asarray(qr_img)
    bg = np.full((960, 1280, 3), (150, 142, 126), dtype=np.uint8)
    bg[:140, :] = (205, 220, 240)
    ang = math.radians(28.0)
    c, s = math.cos(ang), math.sin(ang)
    base = np.array([[-48, -42], [48, -42], [54, 44], [-54, 44]], dtype=np.float64)
    dst_quad = np.stack([base[:, 0] * c - base[:, 1] * s + 640, base[:, 0] * s + base[:, 1] * c + 500], axis=1)
    src_quad = np.array([[0, 0], [511, 0], [511, 511], [0, 511]], dtype=np.float64)
    H_inv = compute_homography(dst_quad, src_quad)
    assert H_inv is not None
    yy, xx = np.mgrid[410:590, 540:740]
    w_h = H_inv[2, 0] * xx + H_inv[2, 1] * yy + H_inv[2, 2]
    sx = (H_inv[0, 0] * xx + H_inv[0, 1] * yy + H_inv[0, 2]) / w_h
    sy = (H_inv[1, 0] * xx + H_inv[1, 1] * yy + H_inv[1, 2]) / w_h
    mask = (sx >= 0) & (sx <= 511) & (sy >= 0) & (sy <= 511)
    bg[yy[mask], xx[mask]] = qr_arr[sy[mask].astype(int), sx[mask].astype(int)]
    rng = np.random.default_rng(11)
    bg = np.clip(bg.astype(np.int16) + rng.integers(-6, 7, size=bg.shape), 0, 255).astype(np.uint8)

    res = KamikazeQrDetector(quiet_modules=2).detect_rgb(bg)
    assert res.detected and res.decoded and res.qr_text == "milliTeknoloji", f"Decode failed: {res}"
    print(f"  PASS -> decoded '{res.qr_text}' via {res.detector_source} in {res.latency_ms:.1f} ms")


def test_2_judge_rules_and_45deg_walls() -> None:
    print("[TEST 2] TEKNOFEST 2026 §6.2 Judge Rules & 45-Degree 3 m Shield-Wall Occlusion ...")
    # Level cruise 220 m away at 100 m AGL (24.4 deg elevation) MUST be occluded by 45° 3 m walls!
    clear_far, frac_far, el_far = check_qr_45deg_wall_visibility(60.0, 0.0, 100.0, 280.0, 0.0, walls_enabled=True)
    assert not clear_far and frac_far == 0.0, f"Expected full occlusion in flat cruise, got {clear_far}, {frac_far}"

    # Steep dive (45 m AGL, 32 m horiz -> 54.6 deg elevation) MUST clear all 4 corners!
    clear_dive, frac_dive, el_dive = check_qr_45deg_wall_visibility(248.0, 0.0, 45.0, 280.0, 0.0, walls_enabled=True)
    assert clear_dive and frac_dive == 1.0, f"Expected clear sightline in dive, got {clear_dive}, {frac_dive}"

    # Zero-tolerance AV check: 3 corners inside + 1 corner at u=0.249 MUST FAIL!
    assert check_corners_fully_in_av([(0.30, 0.20), (0.60, 0.20), (0.60, 0.70), (0.30, 0.70)])
    assert not check_corners_fully_in_av([(0.249, 0.20), (0.60, 0.20), (0.60, 0.70), (0.30, 0.70)])

    # Helper to build synthetic judge timeline
    def run_judge_case(start_alt: float, gt_full_av: bool, qr_txt: str, pkt_delay_ms: float) -> dict:
        ev = KamikazeJudgeEvaluator(expected_qr_text="milliTeknoloji")
        for i in range(50):
            t_s = 10.0 + i * 0.04
            ev.record_frame(
                KamikazeFrameAudit(
                    sim_time_sec=t_s, fsm_state="DIVING", control_mode="AUTONOMOUS",
                    alt_agl_m=42.0, airspeed_mps=27.0, pitch_deg=-35.0, nz_g=1.4,
                    slant_range_m=50.0, elevation_deg=55.0, walls_enabled=True,
                    gt_qr_in_frame=True, gt_qr_all_corners_clear=True, gt_qr_visible_fraction=1.0,
                    gt_qr_fully_in_av=gt_full_av, gt_qr_bbox_uv=(0.45, 0.45, 0.55, 0.55),
                    det_detected=True, det_decoded=True, det_qr_text=qr_txt,
                    det_source="vision_qr_numpy", det_fully_in_av=gt_full_av,
                    det_bbox_uv=(0.45, 0.45, 0.55, 0.55), det_err_ex=0.0, det_err_ey=0.0,
                    valid_read_count=5,
                ),
                dt=0.04,
            )
        ev.submit_packet(
            KamikazePacket(
                packet_id=1, dive_start_sim_sec=8.0, dive_end_sim_sec=11.0,
                dive_start_alt_m=start_alt, dive_end_alt_m=42.0,
                kamikazeBaslangicZamani=format_server_clock_dict(8.0),
                kamikazeBitisZamani=format_server_clock_dict(11.0),
                qrMetni=qr_txt, qr_checksum=qr_text_checksum(qr_txt),
                packet_sent_sim_sec=11.0 + pkt_delay_ms * 0.001,
                packet_delay_ms=pkt_delay_ms, detector_source="vision_qr_numpy",
                consecutive_reads=3, total_reads=5,
            )
        )
        return ev.finalize_verdicts()

    v_ok = run_judge_case(105.0, True, "milliTeknoloji", 120.0)
    assert v_ok["valid_kamikaze"] and v_ok["total_score"] == 300.0
    v_low = run_judge_case(96.0, True, "milliTeknoloji", 120.0)
    assert (not v_low["valid_kamikaze"]) and v_low["total_score"] == -30.0
    v_av = run_judge_case(105.0, False, "milliTeknoloji", 120.0)
    assert (not v_av["valid_kamikaze"]) and v_av["total_score"] == -30.0
    v_late = run_judge_case(105.0, True, "milliTeknoloji", 2300.0)
    assert (not v_late["valid_kamikaze"]) and v_late["total_score"] == -30.0
    v_badtxt = run_judge_case(105.0, True, "WRONG_QR", 120.0)
    assert (not v_badtxt["valid_kamikaze"]) and v_badtxt["total_score"] == -30.0
    print(f"  PASS -> 45° walls occluded at el={el_far:.1f}°, clear at el={el_dive:.1f}°; all 5 judge edge cases verified")


def test_3_to_8_headless_6dof_scenarios_and_chart() -> None:
    scenarios = [
        ("kamikaze_standard_dive", True,  300.0, 42.0, 1.5),
        ("kamikaze_open_runway",   True,  300.0, 42.0, 1.5),
        ("kamikaze_crosswind",     True,  300.0, 44.0, 4.0),
        ("kamikaze_hss_approach",  True,  300.0, 48.0, 1.5),
        ("kamikaze_low_alt_abort", False,   0.0, 42.0, 1.5),
    ]
    latest_std_dir = ""
    for idx, (scen, exp_valid, exp_score, dur, wind) in enumerate(scenarios, start=3):
        print(f"[TEST {idx}] Headless 6-DoF JSBSim `{scen}` (wind={wind} m/s) ...")
        summary, sdir = run_kamikaze_mission(
            scenario=scen,
            duration_sec=dur,
            wind_mps=wind,
            seed=42,
            detector_mode="vision",
            headless=True,
        )
        j = summary["judge"]
        print(
            f"  -> fsm={summary['fsm_final_state']} dive_start={summary['dive_start_alt_m']}m "
            f"min_alt={j['min_alt_agl_m']}m max_nz={j['max_nz_g']}g max_v={j['max_dive_speed_mps']}m/s "
            f"reads={summary['total_successful_reads']} qr={summary['confirmed_qr_text']!r} "
            f"hss_viol={j['hss_violation_sec']}s valid={j['valid_kamikaze']} score={j['total_score']}"
        )
        assert summary["dive_start_alt_m"] >= 100.0, f"Dive start < 100 m in {scen}"
        assert j["min_alt_agl_m"] >= 20.0, f"Altitude floor breached ({j['min_alt_agl_m']}m < 20m) in {scen}"
        assert j["max_nz_g"] < 2.8, f"Structural G-load exceeded ({j['max_nz_g']}g >= 2.8g) in {scen}"
        assert j["hss_violation_sec"] == 0.0, f"HSS violation ({j['hss_violation_sec']}s) in {scen}"
        assert j["valid_kamikaze"] == exp_valid, f"Expected valid={exp_valid}, got {j['valid_kamikaze']} in {scen}"
        assert abs(j["total_score"] - exp_score) < 1e-6, f"Expected score={exp_score}, got {j['total_score']} in {scen}"
        if exp_valid:
            assert summary["confirmed_qr_text"] == "milliTeknoloji"
            assert summary["total_successful_reads"] >= 2
        else:
            assert len(summary["packets"]) == 0, "Abort scenario must NOT emit a false Kamikaze packet!"
        if scen == "kamikaze_standard_dive":
            latest_std_dir = sdir

    print("[TEST 8] KTR §8.3.4 6-Panel Chart Generation ...")
    out_png = generate_kamikaze_chart(latest_std_dir)
    assert os.path.exists(out_png) and os.path.getsize(out_png) > 40_000
    print(f"  PASS -> Generated {out_png} ({os.path.getsize(out_png) // 1024} KB)")


def test_9_independent_frame_id_guard() -> None:
    print("[TEST 9] Independent Frame-ID Anti-Double-Count Guard (8-10 FPS camera polled at 25 Hz) ...")
    fsm = KamikazeStateMachine(expected_qr_text="milliTeknoloji", consecutive_reads_required=2, pullup_alt_m=42.0)
    fsm.trigger_dive_start(10.0, 118.0)

    # First arrival of frame_id=101 -> MUST count exactly once and NOT emit packet yet
    pkt = fsm.update(
        sim_time_sec=12.00, dt=0.04, alt_agl_m=55.0, horiz_dist_m=45.0, heading_err_deg=0.0,
        det_detected=True, det_decoded=True, det_qr_text="milliTeknoloji", det_fully_in_av=True,
        det_area_pct=1.2, detector_source="vision_qr_numpy", det_is_new_frame=True, det_frame_id=101,
    )
    assert pkt is None and fsm.total_successful_reads == 1 and fsm.consecutive_reads == 1

    # Re-polling the SAME cached frame_id=101 ten times (both is_new_frame=False and mistakenly True with same ID)
    for k in range(10):
        pkt = fsm.update(
            sim_time_sec=12.04 + k * 0.04, dt=0.04, alt_agl_m=54.0, horiz_dist_m=44.0, heading_err_deg=0.0,
            det_detected=True, det_decoded=True, det_qr_text="milliTeknoloji", det_fully_in_av=True,
            det_area_pct=1.2, detector_source="vision_qr_numpy", det_is_new_frame=(k % 2 == 0), det_frame_id=101,
        )
        assert pkt is None, "Cached/duplicate frame_id must NEVER trigger multi-frame confirmation!"
    assert fsm.total_successful_reads == 1 and fsm.consecutive_reads == 1

    # Genuinely NEW frame_id=102 -> MUST confirm and emit KamikazePacket!
    pkt2 = fsm.update(
        sim_time_sec=12.50, dt=0.04, alt_agl_m=50.0, horiz_dist_m=40.0, heading_err_deg=0.0,
        det_detected=True, det_decoded=True, det_qr_text="milliTeknoloji", det_fully_in_av=True,
        det_area_pct=1.4, detector_source="vision_qr_numpy", det_is_new_frame=True, det_frame_id=102,
    )
    assert pkt2 is not None and pkt2.qrMetni == "milliTeknoloji" and fsm.total_successful_reads == 2
    print("  PASS -> 10x duplicate polls of frame_id=101 counted 0 extra reads; new frame_id=102 confirmed cleanly")


def test_10_real_http_api_kamikaze_bilgisi() -> None:
    print("[TEST 10] Real Local HTTP POST /api/kamikaze_bilgisi Delivery & Measured Latency ...")
    received = []

    class MockTeknofestHandler(BaseHTTPRequestHandler):
        def do_POST(self) -> None:
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length)
            received.append((self.path, json.loads(raw.decode("utf-8"))))
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(b'{"status":"ok"}')

        def log_message(self, fmt: str, *args: object) -> None:
            pass

    srv = ThreadingHTTPServer(("127.0.0.1", 0), MockTeknofestHandler)
    port = srv.server_address[1]
    th = threading.Thread(target=srv.serve_forever, daemon=True)
    th.start()
    try:
        url = f"http://127.0.0.1:{port}/api/kamikaze_bilgisi"
        summary, _ = run_kamikaze_mission(
            scenario="kamikaze_standard_dive",
            duration_sec=40.0,
            wind_mps=1.5,
            seed=42,
            headless=True,
            server_url=url,
        )
    finally:
        srv.shutdown()
        srv.server_close()

    assert len(received) == 1, f"Expected 1 HTTP POST, got {len(received)}"
    path, payload = received[0]
    assert path == "/api/kamikaze_bilgisi"
    assert payload["qrMetni"] == "milliTeknoloji"
    assert "kamikazeBaslangicZamani" in payload and "kamikazeBitisZamani" in payload
    pkt0 = summary["packets"][0]
    assert pkt0["delivery_mode"] == "http_post_verified"
    assert pkt0["http_status"] == 200
    assert 0.0 < pkt0["packet_delay_ms"] < 2000.0
    print(f"  PASS -> Real HTTP 200 ACK on {path}, measured RTT={pkt0['packet_delay_ms']:.2f} ms")


def test_11_multiseed_and_real_ue5_rig_frames() -> None:
    print("[TEST 11] Multi-Seed / Multi-QR Robustness + Real UE5 BP_IMX477CameraRig Frame Decode ...")
    for seed, qr_txt, wind in [(7, "TEKNOFEST2026", 0.5), (99, "SAS_AERO_26", 3.5)]:
        summary, _ = run_kamikaze_mission(
            scenario="kamikaze_standard_dive",
            duration_sec=40.0,
            wind_mps=wind,
            seed=seed,
            qr_text=qr_txt,
            headless=True,
        )
        j = summary["judge"]
        assert j["valid_kamikaze"] and j["total_score"] == 300.0, f"Failed seed={seed} qr={qr_txt}: {j}"
        assert summary["confirmed_qr_text"] == qr_txt
        assert j["min_alt_agl_m"] >= 20.0 and j["max_nz_g"] < 2.8
        print(f"  -> seed={seed} qr={qr_txt!r} wind={wind}m/s: min_alt={j['min_alt_agl_m']}m max_nz={j['max_nz_g']}g reads={summary['total_successful_reads']} score=300.0")

    # Verify real UE5 Metal 76-deg IMX477 rendered dive frames (JPEG Q=88 roundtrip)
    shot_dir = os.path.join(os.path.dirname(SIM_DIR), "Saved", "KamikazeBuild", "screenshots")
    det = KamikazeQrDetector(quiet_modules=2)
    ue_decoded = 0
    for fname, require_decode in [
        ("Kamikaze_LiveRig_Dive52m.png", False),  # 52 m: visual lock before Nyquist decode onset
        ("Kamikaze_LiveRig_Dive37m.png", True),   # 37 m: full ISO 18004 RS decode on real UE5 JPEG
        ("Kamikaze_Pit_Overview.png", True),      # 45 deg oblique overview: full RS decode
    ]:
        fpath = os.path.join(shot_dir, fname)
        if not os.path.exists(fpath):
            continue
        img = Image.open(fpath).convert("RGB")
        buf = io.BytesIO()
        img.save(buf, format="JPEG", quality=88)
        res = det.detect_jpeg(buf.getvalue())
        assert res.detected, f"Real UE5 visual detection failed on {fname}: {res}"
        if require_decode:
            assert res.decoded and res.qr_text == "milliTeknoloji", f"Real UE5 decode failed on {fname}: {res}"
            ue_decoded += 1
        print(f"  -> Real UE5 JPEG Q88 `{fname}`: det={res.detected} dec={res.decoded} txt={res.qr_text!r} (w={res.bbox_w_pct:.2f}%, {res.latency_ms:.1f} ms)")
    assert ue_decoded >= 2, "Expected >=2 real UE5 Metal rendered frames to decode 'milliTeknoloji'!"


def main() -> None:
    test_1_qr_codec_and_real_pixel_decode()
    test_2_judge_rules_and_45deg_walls()
    test_3_to_8_headless_6dof_scenarios_and_chart()
    test_9_independent_frame_id_guard()
    test_10_real_http_api_kamikaze_bilgisi()
    test_11_multiseed_and_real_ue5_rig_frames()
    print("\nALL 11/11 KAMIKAZE VERIFICATION TESTS PASSED!")


if __name__ == "__main__":
    main()
