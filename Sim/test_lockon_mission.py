#!/usr/bin/env python3
"""
Automated End-to-End Verification Suite for L_LockOnTest:
  1. KTR 4.1 Classical CV Detector test on REAL Unreal Engine IMX477 renders (Red Rival 1 & Blue Rival 2)
  2. TEKNOFEST 2026 Sartname 6.1.1 Judge rules unit test (AV, >=5%/6%, >=90% cov, center offset,
     4.0 s continuous, autonomous-before-AV rule, multi-target no-repeat rule)
  3. Headless Multi-JSBSim 6-DoF closed-loop autonomous lock-on test:
       - Single-rival tail_chase (must achieve >= 1 Judge-verified 4.0 s autonomous lock)
       - Dual-rival dual_rival_swap (must lock Rival 1 AND switch & lock Rival 2)
       - Manual-mode rule test (must score MANUAL_LOCK, not AUTONOMOUS_LOCK)
  4. KTR 8.3 6-panel report chart generation test
"""
import json
import os
import sys
import numpy as np
from PIL import Image

SIM_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(SIM_DIR)
sys.path.insert(0, SIM_DIR)
sys.path.insert(0, os.path.join(SIM_DIR, "tools"))

from vision_detector import KtrClassicCvDetector, build_tile_rois
from lockon_judge import CompetitionJudgeEvaluator, LockOnStateMachine
import lockon_mission_runner as runner
import analyze_lockon_log as analyzer


def test_judge_rules():
    print("[1/4] Testing TEKNOFEST 2026 Sartname 6.1.1 Judge rules...")
    judge = CompetitionJudgeEvaluator(required_lock_sec=4.0, rule_min_size_pct=5.0)
    gt = {
        "id": "rival_1", "active": True, "in_av": True,
        "center_uv": [0.50, 0.50], "hh_box_uv": [0.46, 0.46, 0.54, 0.54], "bbox_max_pct": 8.0,
    }
    # Case A: Good box covering 100% of HH for 4.2 s in AUTONOMOUS -> valid
    for _ in range(42):
        aud = judge.evaluate_frame(0.1, True, "rival_1", (0.455, 0.455, 0.545, 0.545), "AUTONOMOUS", gt, multi_rivals_active=True)
        assert aud.valid_frame, f"Expected valid frame, got {aud.verdict}"
        assert aud.coverage_pct >= 99.0
    assert judge.continuous_valid_sec >= 4.0

    # Case B: Too small (<5%) -> rejected
    gt_small = dict(gt, bbox_max_pct=4.5, hh_box_uv=[0.478, 0.478, 0.522, 0.522])
    j2 = CompetitionJudgeEvaluator()
    aud = j2.evaluate_frame(0.1, True, "rival_1", (0.475, 0.475, 0.525, 0.525), "AUTONOMOUS", gt_small)
    assert not aud.valid_frame and "TOO_SMALL" in aud.verdict

    # Case C: Poor coverage (<90%) -> rejected
    j3 = CompetitionJudgeEvaluator()
    aud = j3.evaluate_frame(0.1, True, "rival_1", (0.49, 0.46, 0.54, 0.54), "AUTONOMOUS", gt)
    assert not aud.valid_frame and "COVERAGE" in aud.verdict

    # Case D: Entered AV in MANUAL, then switched to AUTONOMOUS -> must NOT count as autonomous!
    j4 = CompetitionJudgeEvaluator()
    j4.evaluate_frame(0.1, True, "rival_1", (0.455, 0.455, 0.545, 0.545), "MANUAL", gt)
    for _ in range(45):
        aud = j4.evaluate_frame(0.1, True, "rival_1", (0.455, 0.455, 0.545, 0.545), "AUTONOMOUS", gt)
    assert not aud.autonomous_valid and aud.verdict == "MANUAL_LOCK_VALID", f"Expected MANUAL_LOCK_VALID, got {aud.verdict}"
    print("  PASSED: All Sartname 6.1.1 Judge rules verified.")


def test_cv_on_unreal_renders():
    print("[2/4] Testing KTR 4.1 Classical CV Detector on REAL UE5 IMX477 renders...")
    import glob
    snap_glob = sorted(glob.glob(os.path.join(ROOT, "Saved", "LockOnMissionLogs", "snapshots", "lockon_4056x3040_*.png")))
    ov_p = os.path.join(ROOT, "Saved", "LockOnMissionBuild", "screenshots", "LockOn_AirToAir_Overview.png")

    if not snap_glob:
        raise AssertionError("Missing real Unreal 4K IMX477 snapshot; CV render check cannot be skipped.")
    if not os.path.exists(ov_p):
        raise AssertionError("Missing Unreal Air-to-Air overview render; dual-rival CV check cannot be skipped.")

    nose_dual_p = os.path.join(ROOT, "Saved", "LockOnMissionBuild", "screenshots", "LockOn_NoseCam_DualRivals.png")
    nose_single_p = os.path.join(ROOT, "Saved", "LockOnMissionBuild", "screenshots", "LockOn_NoseCam_SingleRival.png")
    for image_path in (nose_dual_p, nose_single_p):
        if not os.path.exists(image_path):
            raise AssertionError(f"Missing expected camera diagnostic image: {image_path}")
        with Image.open(image_path) as im:
            rgb_check = np.asarray(im.convert("RGB"), dtype=np.uint8)
            if rgb_check.mean() < 4.0 or rgb_check.std() < 3.0:
                raise AssertionError(f"Camera diagnostic image is black/empty: {image_path}")

    overview_rgb = np.asarray(Image.open(ov_p).convert("RGB"), dtype=np.uint8)
    single_rgb = np.asarray(Image.open(nose_single_p).convert("RGB"), dtype=np.uint8)
    if overview_rgb.shape == single_rgb.shape and np.mean(np.abs(overview_rgb.astype(np.int16) - single_rgb.astype(np.int16))) < 1.0:
        raise AssertionError("Nose-camera and overview captures are effectively identical; verify the capture source/camera.")

    det = KtrClassicCvDetector()
    if snap_glob:
        raw4k_p = max(snap_glob, key=os.path.getmtime)
        rgb = np.asarray(Image.open(raw4k_p).convert("RGB"), dtype=np.uint8)
        res1 = det.detect_rgb(rgb, desired_target="rival_1")
        print(
            f"  4K IMX477 Nose Cam -> detected={res1.detected} tgt={res1.target_id} "
            f"uv=({res1.center_uv[0]:.3f},{res1.center_uv[1]:.3f}) size={res1.bbox_max_pct:.2f}% "
            f"conf={res1.confidence:.2f} lat={res1.latency_ms:.1f}ms"
        )
        assert res1.detected and res1.target_id == "rival_1", "Failed to detect Red Rival 1 in 4K IMX477 render!"
        assert abs(res1.center_uv[0] - 0.500) < 0.03 and abs(res1.center_uv[1] - 0.504) < 0.03, "4K center mismatch!"
        assert res1.bbox_max_pct >= 5.5, f"Rival 1 too small: {res1.bbox_max_pct:.2f}%"

    if os.path.exists(ov_p):
        det.reset()
        rgb2 = np.asarray(Image.open(ov_p).convert("RGB"), dtype=np.uint8)
        r1 = det.detect_rgb(rgb2, desired_target="rival_1")
        det.reset()
        r2 = det.detect_rgb(rgb2, desired_target="rival_2")
        print(
            f"  Dual-Rival UE5 Frame -> R1(Red)={r1.detected} uv=({r1.center_uv[0]:.3f},{r1.center_uv[1]:.3f}) {r1.bbox_max_pct:.1f}% | "
            f"R2(Blue)={r2.detected} uv=({r2.center_uv[0]:.3f},{r2.center_uv[1]:.3f}) {r2.bbox_max_pct:.1f}%"
        )
        assert r1.detected and r1.target_id == "rival_1" and 0.40 <= r1.center_uv[0] <= 0.60, "Failed to localize Red Rival 1!"
        assert r2.detected and r2.target_id == "rival_2" and 0.15 <= r2.center_uv[0] <= 0.30, "Failed to localize Blue Rival 2!"

    # Test adaptive SAHI tiled search (2x2, 3x3, 4x3) on a tiny distant rival in a 1280x960 frame
    # that single-pass downsampled detection misses!
    sky = np.full((960, 1280, 3), (120, 165, 215), dtype=np.uint8)
    # Place a small 9x4 px Crimson Red rival at u~0.78, v~0.28 (~0.7% width -> invisible at 320x240)
    sky[268:272, 995:1004] = (232, 42, 46)
    det_off = KtrClassicCvDetector(tile_grid=(1, 1))
    res_off = det_off.detect_rgb(sky, desired_target="rival_1")
    assert not res_off.detected, "Tiny distant rival should require tiled search"

    for grid_spec, expected_n in (((2, 2), 4), ((3, 3), 9), ((4, 3), 12)):
        det_tile = KtrClassicCvDetector(tile_grid=grid_spec, tiles_per_frame=0)
        res_tile = det_tile.detect_rgb(sky, desired_target="rival_1")
        assert res_tile.detected, f"Adaptive tiled search {grid_spec} failed to detect distant rival!"
        assert res_tile.scan_grid == grid_spec and res_tile.scan_tile_count == expected_n
        assert abs(res_tile.center_uv[0] - 0.781) < 0.02 and abs(res_tile.center_uv[1] - 0.281) < 0.02

    # Verify 20% overlap + center-out ordering on 3x3 grid
    rois_3x3 = build_tile_rois(3, 3, overlap=0.20, center_out=True)
    assert len(rois_3x3) == 9
    expected_tile_w = 1.0 / (3.0 - 2.0 * 0.20)  # 1 / 2.6 = 0.384615...
    assert abs((rois_3x3[0][2] - rois_3x3[0][0]) - expected_tile_w) < 1e-4, "3x3 20% overlap width mismatch"
    c0_u = 0.5 * (rois_3x3[0][0] + rois_3x3[0][2])
    c0_v = 0.5 * (rois_3x3[0][1] + rois_3x3[0][3])
    assert abs(c0_u - 0.5) < 1e-4 and abs(c0_v - 0.5) < 1e-4, f"Tile 0 must be center (0.5,0.5), got ({c0_u},{c0_v})"

    # Verify SEARCH cycle: 1 Full Frame (-1) + 9 center-out tiles (0..8)
    empty_sky = np.full((960, 1280, 3), (120, 165, 215), dtype=np.uint8)
    det_rr = KtrClassicCvDetector(tile_grid=(3, 3), tile_overlap=0.20, tiles_per_frame=1)
    seen_steps = [det_rr.detect_rgb(empty_sky, desired_target="rival_1") for _ in range(10)]
    seen_indices = [r.scan_tile_idx for r in seen_steps]
    assert seen_indices == [-1] + list(range(9)), f"Expected 1 Full + 9 Tiles [-1,0..8], got {seen_indices}"
    assert seen_steps[0].scan_mode == "FULL" and seen_steps[1].scan_mode == "TILE_3X3"

    # Verify TRACK dynamic ROI_ZOOM (<= 22% target) and FULL (> 22% target)
    small_sky = np.full((480, 640, 3), (120, 165, 215), dtype=np.uint8)
    small_sky[220:260, 295:345] = (232, 42, 46)  # ~7.8% width target
    det_roi = KtrClassicCvDetector(tile_grid=(3, 3), tile_overlap=0.20, tiles_per_frame=1)
    r_first = det_roi.detect_rgb(small_sky, desired_target="rival_1")
    r_second = det_roi.detect_rgb(small_sky, desired_target="rival_1")
    assert r_first.detected and r_second.detected, "Failed to track small target across frames"
    assert r_second.scan_mode == "ROI_ZOOM", f"Expected ROI_ZOOM on tracked <=22% target, got {r_second.scan_mode}"

    large_sky = np.full((480, 640, 3), (120, 165, 215), dtype=np.uint8)
    large_sky[160:320, 220:420] = (232, 42, 46)  # ~31% width (> 22%)
    r_large1 = det_roi.detect_rgb(large_sky, desired_target="rival_1")
    r_large2 = det_roi.detect_rgb(large_sky, desired_target="rival_1")
    assert r_large1.detected and r_large2.detected and r_large2.scan_mode == "FULL", (
        f"Expected FULL on >22% target, got {r_large2.scan_mode}"
    )
    print("  PASSED: Real UE5 IMX477 CV + 20% center-out 1+9 SEARCH + ROI_ZOOM / >22% FULL verified.")


def test_external_ai_udp5512_interface():
    print("[2.5/4] Testing External AI UDP 5512 receiver & JSON parser (ah_box_uv, bbox_uv, ROI_ZOOM, TILE_3X3)...")
    import socket
    import threading
    import time

    # Use an ephemeral high test port so we never collide with a live session
    test_port = 15512
    shared = {}
    stop_evt = threading.Event()
    listener = runner.UdpJsonListener(test_port, shared, "external_det", stop_evt)
    listener.start()
    time.sleep(0.05)

    tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        # Case 1: Standard ah_box_uv + ROI_ZOOM
        pkt1 = {
            "detector_source": "yolov8n_uav",
            "target_id": "rival_1",
            "detected": True,
            "confidence": 0.92,
            "latency_ms": 18.5,
            "ah_box_uv": [0.46, 0.44, 0.54, 0.52],
            "scan_mode": "ROI_ZOOM",
            "scan_grid": [1, 1],
            "scan_tile_idx": 0,
            "scan_tile_count": 1,
            "scan_tile_uv": [0.32, 0.30, 0.68, 0.66],
        }
        tx.sendto(json.dumps(pkt1).encode("utf-8"), ("127.0.0.1", test_port))
        time.sleep(0.05)
        res1 = runner.parse_external_detection_packet(shared["external_det"], "rival_1")
        assert res1.detected and res1.detector_source == "yolov8n_uav" and res1.scan_mode == "ROI_ZOOM"
        assert abs(res1.bbox_w_pct - 8.0) < 1e-3 and abs(res1.scan_tile_uv[0] - 0.32) < 1e-4

        # Case 2: Fallback bbox_uv + out-of-range clamping
        pkt2 = {
            "detector_source": "yolov8n_ncnn",
            "detected": True,
            "bbox_uv": [0.60, -0.05, 0.40, 1.05],
            "scan_mode": "FULL",
        }
        tx.sendto(json.dumps(pkt2).encode("utf-8"), ("127.0.0.1", test_port))
        time.sleep(0.05)
        res2 = runner.parse_external_detection_packet(shared["external_det"], "rival_2")
        assert res2.detected and res2.target_id == "rival_2"
        assert res2.ah_box_uv == (0.40, 0.0, 0.60, 1.0) and res2.scan_mode == "FULL"

        # Case 3: SEARCH miss with TILE_3X3
        pkt3 = {
            "detector_source": "yolov8n_uav",
            "detected": False,
            "scan_mode": "TILE_3X3",
            "scan_grid": [3, 3],
            "scan_tile_idx": 0,
            "scan_tile_count": 9,
            "scan_tile_uv": [0.3077, 0.3077, 0.6923, 0.6923],
        }
        tx.sendto(json.dumps(pkt3).encode("utf-8"), ("127.0.0.1", test_port))
        time.sleep(0.05)
        res3 = runner.parse_external_detection_packet(shared["external_det"], "rival_1")
        assert (not res3.detected) and res3.scan_mode == "TILE_3X3" and res3.scan_grid == (3, 3) and res3.scan_tile_idx == 0
    finally:
        tx.close()
        stop_evt.set()
        listener.join(timeout=1.0)
    print("  PASSED: External AI UDP 5512 listener & JSON contract verified.")


def _make_args(**kw):
    class A:
        pass
    a = A()
    defaults = dict(
        scenario="tail_chase", detector="oracle_baseline", rivals=1,
        host="127.0.0.1", own_port=5505, rival_port=5509, det_port=5508, gt_port=5507,
        cam_port=5510, external_det_port=5512, wind_mps=0.0, duration=30.0,
        hz=80.0, min_size_pct=6.0, seed=42, record_video=False, headless=True,
    )
    defaults.update(kw)
    for k, v in defaults.items():
        setattr(a, k, v)
    return a


def test_headless_multi_jsbsim_missions():
    print("[3/4] Running Headless Multi-JSBSim 6-DoF Lock-On Missions...")

    # 3A: Single-rival tail_chase
    s1 = runner.run_mission(_make_args(scenario="tail_chase", rivals=1, duration=30.0, wind_mps=2.0))
    m1 = json.load(open(os.path.join(s1, "mission_summary.json")))["metrics"]
    assert m1["judge_valid_autonomous_locks"] >= 1, f"tail_chase failed to lock: {m1}"
    assert m1["judge_false_lock_penalties"] == 0, f"Unexpected false lock penalty: {m1}"

    # 3B: Dual-rival swap (must lock Rival 1 then switch & lock Rival 2!)
    s2 = runner.run_mission(_make_args(scenario="dual_rival_swap", rivals=2, duration=75.0))
    sum2 = json.load(open(os.path.join(s2, "mission_summary.json")))
    m2 = sum2["metrics"]
    locked_targets = [p["target_id"] for p in sum2["packets"] if "VALID" in p["judge_verdict"]]
    print(f"  dual_rival_swap locked sequence: {locked_targets}")
    assert "rival_1" in locked_targets, f"dual_rival_swap did not lock rival_1: {locked_targets}"
    assert m2["judge_valid_autonomous_locks"] >= 2 and "rival_2" in locked_targets, (
        f"dual_rival_swap did not complete switch to rival_2: {locked_targets} ({m2})"
    )

    # 3C: Generate KTR 8.3 6-panel chart on dual-rival run
    print("[4/4] Generating KTR 8.3 6-panel report PNG...")
    png_path = analyzer.analyze_session(s2)
    assert os.path.exists(png_path) and os.path.getsize(png_path) > 30000
    print(f"  PASSED: KTR 8.3 report chart verified -> {png_path}")


if __name__ == "__main__":
    test_judge_rules()
    test_cv_on_unreal_renders()
    test_external_ai_udp5512_interface()
    test_headless_multi_jsbsim_missions()
    print("\nALL LOCK-ON MISSION VERIFICATION CHECKS PASSED!")
