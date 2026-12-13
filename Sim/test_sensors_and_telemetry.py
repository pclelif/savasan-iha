"""
Automated verification test for Talon 1400 6-DoF telemetry, coordinate transforms,
synthetic sensor suite (IMU, GNSS, Baro, Pitot, Mag), and UDP streaming pipeline.
"""
import json
import math
import os
import socket
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sensor_models import (
    ANKARA_MAG_NED_TESLA,
    G0,
    SensorNoiseConfig,
    SyntheticSensorSuite,
    extract_canonical_state,
    ned_attitude_to_enu_flu_quat,
    rotate_ned_to_body_frd,
)
import stream_to_unreal


def assert_close(actual, expected, tol, label):
    if abs(actual - expected) > tol:
        raise AssertionError(f"{label}: expected {expected} +/- {tol}, got {actual}")


def test_coordinate_and_attitude_math():
    # 1. Heading 0 deg (North), level flight -> ENU yaw = +90 deg (+Y North)
    qx, qy, qz, qw = ned_attitude_to_enu_flu_quat(0.0, 0.0, 0.0)
    assert_close(qw, math.cos(math.pi / 4), 1e-6, "ENU north qw")
    assert_close(qz, math.sin(math.pi / 4), 1e-6, "ENU north qz")
    assert_close(qx, 0.0, 1e-6, "ENU north qx")
    assert_close(qy, 0.0, 1e-6, "ENU north qy")

    # 2. Heading 90 deg (East), level flight -> ENU yaw = 0 deg (+X East -> identity quat)
    qx, qy, qz, qw = ned_attitude_to_enu_flu_quat(0.0, 0.0, 90.0)
    assert_close(qw, 1.0, 1e-6, "ENU east qw")
    assert_close(qz, 0.0, 1e-6, "ENU east qz")

    # 3. True NED packet (z = -Alt, vz = -Climb) vs ENU packet equivalence
    pkt_ned = {"coord_frame": "ned", "x": 120.0, "y": -35.0, "z": -50.0, "alt_agl": 50.0,
               "vx": 16.0, "vy": 2.0, "vz": -1.5, "climb_mps": 1.5}
    pkt_enu = {"coord_frame": "enu", "x": -35.0, "y": 120.0, "z": 50.0, "alt_agl": 50.0,
               "vx": 2.0, "vy": 16.0, "vz": 1.5, "climb_mps": 1.5}
    s_ned = extract_canonical_state(pkt_ned)
    s_enu = extract_canonical_state(pkt_enu)
    for k in ("north_m", "east_m", "down_m", "alt_agl_m", "vn_mps", "ve_mps", "vd_mps", "vu_mps"):
        assert_close(s_ned[k], s_enu[k], 1e-6, f"NED vs ENU {k}")

    # 4. Magnetometer rotation preserves exact field norm across arbitrary 3D attitude
    b_norm = math.sqrt(sum(c * c for c in ANKARA_MAG_NED_TESLA))
    bx, by, bz = rotate_ned_to_body_frd(ANKARA_MAG_NED_TESLA, 42.0, -17.5, 213.0)
    b_rot_norm = math.sqrt(bx * bx + by * by + bz * bz)
    assert_close(b_rot_norm, b_norm, 1e-12, "Magnetometer rotation norm")
    print("[PASS] Coordinate frames (NED/ENU/FRD/FLU) & attitude transforms")


def test_jsbsim_packet_and_synthetic_sensors():
    fdm = stream_to_unreal.new_fdm("reset_catapult")
    fdm["forces/hold-down"] = 1
    for _ in range(100):
        fdm["fcs/throttle-cmd-norm"] = 0.82
        fdm.run()
    lat0 = fdm["position/lat-gc-deg"]
    lon0 = fdm["position/long-gc-deg"]

    # Launch & climb 2 seconds so angular rates, velocities, control surfaces, and pressures are all active
    fdm["forces/hold-down"] = 0
    for k in range(400):
        t = k * stream_to_unreal.DT
        fdm["fcs/catapult-force-lbs"] = 27.5 if t < 0.28 else 0.0
        fdm["fcs/aileron-cmd-norm"] = 0.25 if t >= 0.3 else 0.0
        fdm["fcs/elevator-cmd-norm"] = -0.15 if t >= 0.3 else 0.0
        fdm["fcs/rudder-cmd-norm"] = 0.10 if t >= 0.3 else 0.0
        fdm.run()

    pkt = stream_to_unreal.make_udp_packet(fdm, 2.0, lat0, lon0, "CLIMB")
    required_keys = [
        "t", "n", "e", "alt", "alt_msl", "lat", "lon", "origin_lat", "origin_lon",
        "vn", "ve", "vu", "u_mps", "v_mps", "w_mps",
        "roll", "pitch", "yaw", "p_dps", "q_dps", "r_dps",
        "ias_kmh", "vt_mps", "nx", "ny", "nz", "alpha", "beta",
        "baro_pa", "qbar_pa", "rpm", "thrust_n", "power_w",
        "thr", "ail", "elev", "rud", "ail_l_deg", "ail_r_deg", "vtail_l_deg", "vtail_r_deg", "phase",
    ]
    missing = [k for k in required_keys if k not in pkt]
    if missing:
        raise AssertionError(f"Missing keys in JSBSim packet: {missing}")

    assert pkt["vt_mps"] > 10.0, f"Expected airspeed > 10 m/s after catapult, got {pkt['vt_mps']}"
    assert pkt["baro_pa"] > 95000.0 and pkt["baro_pa"] < 103000.0, f"Bad baro_pa: {pkt['baro_pa']}"
    assert pkt["qbar_pa"] > 50.0, f"Bad qbar_pa: {pkt['qbar_pa']}"
    assert abs(pkt["p_dps"]) > 0.1 or abs(pkt["q_dps"]) > 0.1, "Expected non-zero angular rates during maneuver"
    assert abs(pkt["ail_l_deg"]) > 1.0, "Expected non-zero aileron deflection"

    # Ground-truth sensor check (enable_noise=False, default enable_pitot=False)
    gt_suite = SyntheticSensorSuite(SensorNoiseConfig(enable_noise=False, seed=42))
    gt = gt_suite.sample(pkt)
    assert "pitot" not in gt, "Pitot should be disabled by default until confirmed on airframe"
    assert_close(gt["imu_frd"]["az_mps2"], -pkt["nz"] * G0, 1e-3, "GT IMU FRD az")
    assert_close(gt["imu_flu"]["az_mps2"], +pkt["nz"] * G0, 1e-3, "GT IMU FLU az")
    assert_close(gt["imu_frd"]["gx_rads"], math.radians(pkt["p_dps"]), 1e-4, "GT IMU FRD gx")
    assert_close(gt["imu_flu"]["gy_rads"], -math.radians(pkt["q_dps"]), 1e-4, "GT IMU FLU gy")
    assert_close(gt["baro"]["pressure_pa"], pkt["baro_pa"], 1e-2, "GT Baro Pa")
    assert_close(gt["gps"]["lat_deg"], pkt["lat"], 1e-6, "GT GPS lat")

    # Optional pitot check when explicitly enabled
    pitot_suite = SyntheticSensorSuite(SensorNoiseConfig(enable_noise=False, enable_pitot=True, seed=42))
    gt_pitot = pitot_suite.sample(pkt)
    assert "pitot" in gt_pitot and gt_pitot["pitot"]["ias_mps"] > 10.0, "Optional pitot output invalid"

    # Deterministic noisy sensor check (same seed -> bit-exact match)
    n1 = SyntheticSensorSuite(SensorNoiseConfig(enable_noise=True, seed=123))
    n2 = SyntheticSensorSuite(SensorNoiseConfig(enable_noise=True, seed=123))
    s1 = n1.sample(pkt)
    s2 = n2.sample(pkt)
    if s1 != s2:
        raise AssertionError("Noisy sensor suite is not deterministic for identical seed!")
    if s1["imu_frd"] == gt["imu_frd"]:
        raise AssertionError("Noise enabled produced zero perturbation on IMU!")

    # Verify JSON payload stays well under standard 1472-byte UDP MTU
    raw = json.dumps(pkt, separators=(",", ":")).encode("utf-8")
    assert len(raw) < 1200, f"UDP packet too large: {len(raw)} bytes"
    print(f"[PASS] JSBSim 6-DoF packet ({len(pkt)} fields, {len(raw)} bytes) & synthetic sensors (deterministic)")


def test_udp_loopback_and_replay():
    sock_rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock_rx.bind(("127.0.0.1", 0))
    port = sock_rx.getsockname()[1]
    sock_rx.settimeout(2.0)

    received = []

    def rx_worker():
        while len(received) < 5:
            try:
                data, _ = sock_rx.recvfrom(8192)
                received.append(json.loads(data.decode("utf-8")))
            except socket.timeout:
                break

    t = threading.Thread(target=rx_worker, daemon=True)
    t.start()

    sock_tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        stream_to_unreal.run_live_catapult(sock_tx, ("127.0.0.1", port), wind_mps=0.0, duration_s=0.15, send_hz=50.0)
    finally:
        sock_tx.close()
    t.join(timeout=2.0)
    sock_rx.close()

    assert len(received) >= 5, f"Expected >=5 UDP packets on loopback, got {len(received)}"
    for k in ("p_dps", "q_dps", "r_dps", "nx", "ny", "nz", "baro_pa", "qbar_pa", "lat", "lon", "ail_l_deg", "vtail_l_deg"):
        assert k in received[-1], f"Missing {k} in received loopback packet"
    print(f"[PASS] Live UDP loopback ({len(received)} packets received with full 6-DoF telemetry)")


if __name__ == "__main__":
    test_coordinate_and_attitude_math()
    test_jsbsim_packet_and_synthetic_sensors()
    test_udp_loopback_and_replay()
    print("\nALL SENSOR & TELEMETRY VERIFICATION TESTS PASSED.")
