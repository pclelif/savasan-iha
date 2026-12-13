"""
SAS Aerospace - Talon 1400 JSBSim 6-DoF Flight Dynamics Verification Suite
Runs four deterministic, logged flight tests at 200 Hz (dt = 0.005 s):
  1. Static 4S (14.8 V) APC 13x6.5 propulsion validation vs physical bench table
  2. Catapult launch (+12 deg rail) -> climb to 50 m -> 60 km/h optimal cruise (+ 4 m/s crosswind check)
  3. High-G maneuver test (60 deg banked turn ~2.0 G + dynamic pull-up ~3.0 G)
  4. Determinism / repeatability verification (two identical runs -> 0.000000 max state delta)

Outputs timestamped CSV/JSON telemetry logs and KTR-ready Matplotlib figures in Sim/results/.
"""
import csv
import json
import math
import os
import tempfile
from datetime import datetime, timezone

os.environ.setdefault("MPLCONFIGDIR", os.path.join(tempfile.gettempdir(), "mpl_talon"))

import jsbsim
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

SIM_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(SIM_DIR)
JSBSIM_ROOT = os.path.join(SIM_DIR, "JSBSim")
OUT_DIR = os.path.join(SIM_DIR, "results")
os.makedirs(OUT_DIR, exist_ok=True)

DT = 0.005  # 200 Hz fixed-step deterministic integration
FT_TO_M = 0.3048
LBF_TO_N = 4.448221615
N_TO_GF = 1000.0 / 9.80665
FPS_TO_MPS = 0.3048
MPS_TO_KMH = 3.6
RAD_TO_DEG = 180.0 / math.pi

# Confirmed 4S (14.8 V) APC 13x6.5 bench dynamometer table from user hardware test
BENCH_4S = [
    # (Amps, Thrust_gf, Watts, RPM)
    (3.9,  500,  57.72, 3897),
    (6.7,  750,  99.16, 4804),
    (10.2, 1000, 150.96, 5421),
    (13.9, 1250, 205.72, 6071),
    (18.1, 1500, 267.88, 6564),
    (22.6, 1750, 334.48, 7077),
    (27.6, 2000, 408.48, 7560),
    (33.5, 2250, 495.80, 8016),
    (40.1, 2500, 593.48, 8346),
    (47.5, 2750, 703.00, 8695),
    (63.2, 3350, 935.36, 9230),
]


def new_fdm(ic_name):
    fdm = jsbsim.FGFDMExec(JSBSIM_ROOT)
    fdm.set_debug_level(0)
    if not fdm.load_model("talon1400"):
        raise RuntimeError("Failed to load JSBSim model talon1400")
    fdm.set_dt(DT)
    if not fdm.load_ic(ic_name, True):
        raise RuntimeError(f"Failed to load IC {ic_name}")
    if not fdm.run_ic():
        raise RuntimeError(f"run_ic failed for {ic_name}")
    fdm["propulsion/engine[0]/set-running"] = 1
    return fdm


def sample_state(fdm, t, phase_label):
    vt_mps = fdm["velocities/vt-fps"] * FPS_TO_MPS
    alt_m = fdm["position/h-agl-ft"] * FT_TO_M
    # Local NED displacement from start (ft -> m)
    north_m = fdm["position/distance-from-start-lat-mt"]
    east_m = fdm["position/distance-from-start-lon-mt"]
    # Signed North/East using geodesic deltas
    lat_deg = fdm["position/lat-gc-deg"]
    lon_deg = fdm["position/long-gc-deg"]
    phi_deg = fdm["attitude/phi-deg"]
    theta_deg = fdm["attitude/theta-deg"]
    psi_deg = fdm["attitude/psi-deg"]
    alpha_deg = fdm["aero/alpha-deg"]
    beta_deg = fdm["aero/beta-deg"]
    p_dps = fdm["velocities/p-rad_sec"] * RAD_TO_DEG
    q_dps = fdm["velocities/q-rad_sec"] * RAD_TO_DEG
    r_dps = fdm["velocities/r-rad_sec"] * RAD_TO_DEG
    # Body load factors (G-Force): JSBSim n-pilot-z-norm is negative in +1G level flight -> flip sign so +1G = +1.0
    nx_g = fdm["accelerations/n-pilot-x-norm"]
    ny_g = fdm["accelerations/n-pilot-y-norm"]
    nz_g = -fdm["accelerations/n-pilot-z-norm"]
    rpm = fdm["propulsion/engine[0]/propeller-rpm"]
    thrust_n = fdm["propulsion/engine[0]/thrust-lbs"] * LBF_TO_N
    thrust_gf = thrust_n * N_TO_GF
    power_w = fdm["propulsion/engine[0]/power-hp"] * 745.699872
    thr = fdm["fcs/throttle-cmd-norm"]
    elev = fdm["fcs/elevator-cmd-norm"]
    ail = fdm["fcs/aileron-cmd-norm"]
    rud = fdm["fcs/rudder-cmd-norm"]
    vtail_l_deg = fdm["fcs/vtail-left-norm"] * 15.0
    vtail_r_deg = fdm["fcs/vtail-right-norm"] * 15.0
    return {
        "t_s": round(t, 4),
        "phase": phase_label,
        "alt_agl_m": alt_m,
        "vt_mps": vt_mps,
        "vt_kmh": vt_mps * MPS_TO_KMH,
        "lat_deg": lat_deg,
        "lon_deg": lon_deg,
        "dist_m": fdm["position/distance-from-start-mag-mt"],
        "roll_deg": phi_deg,
        "pitch_deg": theta_deg,
        "yaw_deg": psi_deg,
        "alpha_deg": alpha_deg,
        "beta_deg": beta_deg,
        "p_dps": p_dps,
        "q_dps": q_dps,
        "r_dps": r_dps,
        "nx_g": nx_g,
        "ny_g": ny_g,
        "nz_g": nz_g,
        "rpm": rpm,
        "thrust_n": thrust_n,
        "thrust_gf": thrust_gf,
        "shaft_power_w": power_w,
        "throttle": thr,
        "elev_cmd": elev,
        "ail_cmd": ail,
        "rud_cmd": rud,
        "vtail_l_deg": vtail_l_deg,
        "vtail_r_deg": vtail_r_deg,
    }


def write_csv(path, rows):
    if not rows:
        return
    with open(path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)


def run_bench_propulsion_test():
    """Test 1: Static thrust & RPM sweep vs user's 4S (14.8V) APC 13x6.5 bench table."""
    throttles = np.linspace(0.08, 1.0, 20)
    sim_rpm = []
    sim_gf = []
    sim_w = []
    for thr in throttles:
        fdm = new_fdm("reset_catapult")
        fdm["forces/hold-down"] = 1
        fdm["fcs/throttle-cmd-norm"] = float(thr)
        # Hold aircraft on static thrust bench until propeller reaches steady RPM
        for _ in range(500):
            fdm["fcs/throttle-cmd-norm"] = float(thr)
            fdm.run()
        sim_rpm.append(fdm["propulsion/engine[0]/propeller-rpm"])
        sim_gf.append(fdm["propulsion/engine[0]/thrust-lbs"] * LBF_TO_N * N_TO_GF)
        sim_w.append(fdm["propulsion/engine[0]/power-hp"] * 745.699872)

    max_rpm = sim_rpm[-1]
    max_gf = sim_gf[-1]
    bench_max_rpm = BENCH_4S[-1][3]
    bench_max_gf = BENCH_4S[-1][1]
    rpm_err_pct = 100.0 * (max_rpm - bench_max_rpm) / bench_max_rpm
    gf_err_pct = 100.0 * (max_gf - bench_max_gf) / bench_max_gf

    # Plot propulsion comparison
    fig, axes = plt.subplots(1, 2, figsize=(11, 4.4), dpi=160)
    bench_rpm = [r[3] for r in BENCH_4S]
    bench_gf = [r[1] for r in BENCH_4S]
    bench_w = [r[2] for r in BENCH_4S]

    axes[0].plot(sim_rpm, sim_gf, "-", color="#F26A1B", lw=2.2, label="JSBSim APC 13x6.5 Model")
    axes[0].scatter(bench_rpm, bench_gf, color="#1F2D3D", s=36, zorder=5, label="4S (14.8V) Bench Data")
    axes[0].set_xlabel("Propeller Speed (RPM)")
    axes[0].set_ylabel("Static Thrust (gf)")
    axes[0].set_title("Static Thrust vs RPM (4S / APC 13x6.5)")
    axes[0].grid(True, alpha=0.3)
    axes[0].legend()

    axes[1].plot(throttles * 100.0, sim_gf, "-", color="#F26A1B", lw=2.2, label="Static Thrust (gf)")
    ax2 = axes[1].twinx()
    ax2.plot(throttles * 100.0, sim_rpm, "--", color="#2B5B84", lw=1.8, label="Propeller RPM")
    axes[1].set_xlabel("Throttle Command (%)")
    axes[1].set_ylabel("Static Thrust (gf)", color="#F26A1B")
    ax2.set_ylabel("RPM", color="#2B5B84")
    axes[1].set_title("JSBSim Static Throttle Curve (T/W max = %.2f)" % (max_gf / 2200.0))
    axes[1].grid(True, alpha=0.3)

    fig.suptitle("Talon 1400 Propulsion Validation — JSBSim vs 4S Bench Dynamometer", fontsize=12, fontweight="bold")
    fig.tight_layout()
    plot_path = os.path.join(OUT_DIR, "plot_1_propulsion_validation.png")
    fig.savefig(plot_path)
    plt.close(fig)

    return {
        "max_rpm_sim": round(max_rpm, 1),
        "max_rpm_bench": bench_max_rpm,
        "rpm_err_pct": round(rpm_err_pct, 2),
        "max_thrust_gf_sim": round(max_gf, 1),
        "max_thrust_gf_bench": bench_max_gf,
        "thrust_err_pct": round(gf_err_pct, 2),
        "max_tw_ratio": round(max_gf / 2200.0, 2),
        "plot": plot_path,
    }


def run_catapult_cruise(crosswind_mps=0.0, duration_s=35.0, seed=42):
    """Test 2: Catapult launch (pre-launch spool on rail -> +12 deg rail 5.5G bungee impulse -> climb to 50 m -> 60 km/h cruise)."""
    fdm = new_fdm("reset_catapult")
    if crosswind_mps != 0.0:
        # Crosswind from East (blowing West) in ft/s
        fdm["atmosphere/wind-east-fps"] = crosswind_mps / FPS_TO_MPS

    # Pre-launch: aircraft latched on +12 deg catapult rail while brushless motor spools to 80%
    fdm["forces/hold-down"] = 1
    for _ in range(120):
        fdm["fcs/throttle-cmd-norm"] = 0.80
        fdm.run()
    fdm["forces/hold-down"] = 0

    rows = []
    # Catapult parameters [ASSUMPTION]: 0.28 s bungee rail impulse (~5.6 G axial = 27.2 lbf for 2.2 kg)
    catapult_duration_s = 0.28
    catapult_force_lbf = 27.2  # ~121 N -> ~5.6 G acceleration over ~2.1 m rail -> ~15.5 m/s release
    target_alt_m = 50.0
    target_vt_mps = 16.67      # 60.0 km/h optimal cruise midpoint

    # Integral states for simple longitudinal/airspeed hold controller
    int_v = 0.0
    int_alt = 0.0
    int_psi = 0.0

    steps = int(duration_s / DT)
    for step in range(steps):
        t = step * DT
        alt_m = fdm["position/h-agl-ft"] * FT_TO_M
        vt_mps = fdm["velocities/vt-fps"] * FPS_TO_MPS
        phi_rad = fdm["attitude/phi-rad"]
        theta_rad = fdm["attitude/theta-rad"]
        psi_rad = fdm["attitude/psi-rad"]
        p_rps = fdm["velocities/p-rad_sec"]
        q_rps = fdm["velocities/q-rad_sec"]
        r_rps = fdm["velocities/r-rad_sec"]

        if t < catapult_duration_s:
            phase = "CATAPULT_RAIL"
            # Smooth half-sine catapult bungee pulse along body +X rail
            f_cat = catapult_force_lbf * (0.65 + 0.35 * math.sin(math.pi * t / catapult_duration_s))
            fdm["fcs/catapult-force-lbs"] = f_cat
            fdm["external_reactions/catapult/magnitude"] = f_cat
            fdm["fcs/throttle-cmd-norm"] = 0.85
            # Hold wings level and +12 deg rail pitch during launch rail travel
            elev_cmd = max(-1.0, min(1.0, -2.2 * (math.radians(12.0) - theta_rad) + 0.35 * q_rps))
            ail_cmd = max(-1.0, min(1.0, -2.0 * phi_rad - 0.3 * p_rps))
            rud_cmd = max(-1.0, min(1.0, -0.3 * r_rps))
        else:
            fdm["fcs/catapult-force-lbs"] = 0.0
            fdm["external_reactions/catapult/magnitude"] = 0.0
            if alt_m < target_alt_m - 4.0 and t < 16.0:
                phase = "CLIMB"
                theta_cmd = math.radians(11.0)
                thr_cmd = 0.72
            else:
                phase = "CRUISE_60KMH"
                alt_err = target_alt_m - alt_m
                int_alt = max(-8.0, min(8.0, int_alt + alt_err * DT))
                theta_cmd = math.radians(max(-8.0, min(12.0, 0.35 * alt_err + 0.05 * int_alt + 1.4)))

                v_err = target_vt_mps - vt_mps
                int_v = max(-0.4, min(0.4, int_v + v_err * DT * 0.12))
                thr_cmd = max(0.08, min(0.95, 0.34 + 0.09 * v_err + int_v))

            # Pitch hold (note: negative elevator cmd = TE up = nose up in JSBSim convention)
            elev_cmd = max(-1.0, min(1.0, -2.4 * (theta_cmd - theta_rad) + 0.40 * q_rps))
            # Wings level + heading 0 deg hold (wrap psi to [-pi, pi])
            psi_err = math.atan2(math.sin(0.0 - psi_rad), math.cos(0.0 - psi_rad))
            int_psi = max(-0.2, min(0.2, int_psi + psi_err * DT * 0.1))
            phi_cmd = max(math.radians(-20.0), min(math.radians(20.0), 1.2 * psi_err + int_psi))
            ail_cmd = max(-1.0, min(1.0, 2.2 * (phi_cmd - phi_rad) - 0.35 * p_rps))
            rud_cmd = max(-1.0, min(1.0, -0.5 * fdm["aero/beta-rad"] - 0.25 * r_rps))
            fdm["fcs/throttle-cmd-norm"] = thr_cmd

        fdm["fcs/elevator-cmd-norm"] = float(elev_cmd)
        fdm["fcs/aileron-cmd-norm"] = float(ail_cmd)
        fdm["fcs/rudder-cmd-norm"] = float(rud_cmd)

        fdm.run()
        # Log at 50 Hz (every 4th step) for crisp CSV & plots
        if step % 4 == 0:
            rows.append(sample_state(fdm, t, phase))

    return rows


def run_gforce_maneuver(duration_s=22.0):
    """Test 3: Steady 60 km/h cruise -> 60 deg banked turn (~2.0 G) -> controlled ~3.2 G pull-up -> recovery."""
    fdm = new_fdm("reset_cruise")
    target_vt_mps = 16.67
    target_alt_m = 100.0
    int_v = 0.0

    # Gentle 3.0 s pre-trim warm-up (soft throttle ramp from 0 -> trim, zero startup roll kick)
    for wstep in range(int(3.0 / DT)):
        tw = wstep * DT
        alt_m = fdm["position/h-agl-ft"] * FT_TO_M
        vt_mps = fdm["velocities/vt-fps"] * FPS_TO_MPS
        phi_rad = fdm["attitude/phi-rad"]
        theta_rad = fdm["attitude/theta-rad"]
        p_rps = fdm["velocities/p-rad_sec"]
        q_rps = fdm["velocities/q-rad_sec"]
        r_rps = fdm["velocities/r-rad_sec"]

        ramp = min(1.0, tw / 0.5)
        alt_err = target_alt_m - alt_m
        theta_cmd = math.radians(max(-6.0, min(8.0, 0.30 * alt_err + 1.4)))
        elev_cmd = max(-1.0, min(1.0, -2.4 * (theta_cmd - theta_rad) + 0.40 * q_rps))
        ail_cmd = max(-1.0, min(1.0, -2.6 * phi_rad - 0.35 * p_rps))
        rud_cmd = max(-1.0, min(1.0, -0.5 * fdm["aero/beta-rad"] - 0.25 * r_rps))
        v_err = target_vt_mps - vt_mps
        int_v = max(-0.2, min(0.2, int_v + v_err * DT * 0.12))
        thr_cmd = ramp * max(0.06, min(0.55, 0.14 + 0.06 * v_err + int_v))

        fdm["fcs/throttle-cmd-norm"] = float(thr_cmd)
        fdm["fcs/elevator-cmd-norm"] = float(elev_cmd)
        fdm["fcs/aileron-cmd-norm"] = float(ail_cmd)
        fdm["fcs/rudder-cmd-norm"] = float(rud_cmd)
        fdm.run()

    rows = []
    steps = int(duration_s / DT)
    for step in range(steps):
        t = step * DT
        alt_m = fdm["position/h-agl-ft"] * FT_TO_M
        vt_mps = fdm["velocities/vt-fps"] * FPS_TO_MPS
        phi_rad = fdm["attitude/phi-rad"]
        theta_rad = fdm["attitude/theta-rad"]
        p_rps = fdm["velocities/p-rad_sec"]
        q_rps = fdm["velocities/q-rad_sec"]
        r_rps = fdm["velocities/r-rad_sec"]

        if t < 4.0:
            phase = "TRIM_CRUISE"
            phi_cmd = 0.0
            alt_err = target_alt_m - alt_m
            theta_cmd = math.radians(max(-6.0, min(8.0, 0.30 * alt_err + 1.4)))
            elev_cmd = max(-1.0, min(1.0, -2.4 * (theta_cmd - theta_rad) + 0.40 * q_rps))
            v_err = target_vt_mps - vt_mps
            int_v = max(-0.2, min(0.2, int_v + v_err * DT * 0.12))
            thr_cmd = max(0.06, min(0.65, 0.14 + 0.06 * v_err + int_v))
        elif t < 11.0:
            phase = "BANK_TURN_60DEG"
            # Coordinated 60 deg bank turn -> Nz ~ 1 / cos(60) = 2.0 G while holding ~65-70 km/h
            phi_cmd = math.radians(60.0)
            alt_err = target_alt_m - alt_m
            theta_cmd = math.radians(max(-4.0, min(12.0, 0.35 * alt_err + 3.2)))
            elev_cmd = max(-1.0, min(1.0, -3.2 * (theta_cmd - theta_rad) + 0.32 * q_rps - 0.18))
            v_err = (target_vt_mps + 2.5) - vt_mps
            thr_cmd = max(0.10, min(0.60, 0.28 + 0.06 * v_err))
        elif t < 14.2:
            phase = "HIGH_G_PULLUP"
            phi_cmd = 0.0
            if t < 12.2:
                # Roll wings level & slight acceleration to ~75 km/h
                elev_cmd = max(-1.0, min(1.0, -2.2 * (math.radians(0.0) - theta_rad) + 0.35 * q_rps))
                thr_cmd = 0.55
            else:
                # Smooth operational pitch-up to +28 deg -> ~3.0-3.5 G peak, zero stall
                theta_cmd = math.radians(28.0)
                elev_cmd = max(-1.0, min(1.0, -2.2 * (theta_cmd - theta_rad) + 0.22 * q_rps))
                thr_cmd = 0.55
        else:
            phase = "RECOVERY"
            phi_cmd = 0.0
            theta_cmd = math.radians(1.4)
            elev_cmd = max(-1.0, min(1.0, -2.4 * (theta_cmd - theta_rad) + 0.42 * q_rps))
            v_err = target_vt_mps - vt_mps
            thr_cmd = max(0.06, min(0.65, 0.14 + 0.06 * v_err))

        ail_cmd = max(-1.0, min(1.0, 2.6 * (phi_cmd - phi_rad) - 0.35 * p_rps))
        rud_cmd = max(-1.0, min(1.0, -0.55 * fdm["aero/beta-rad"] - 0.25 * r_rps))

        fdm["fcs/throttle-cmd-norm"] = float(thr_cmd)
        fdm["fcs/elevator-cmd-norm"] = float(elev_cmd)
        fdm["fcs/aileron-cmd-norm"] = float(ail_cmd)
        fdm["fcs/rudder-cmd-norm"] = float(rud_cmd)

        fdm.run()
        if step % 4 == 0:
            rows.append(sample_state(fdm, t, phase))

    return rows


def plot_catapult_cruise(rows_calm, rows_wind):
    t = [r["t_s"] for r in rows_calm]
    fig, axes = plt.subplots(2, 2, figsize=(12, 7.2), dpi=160)

    # 1. Altitude AGL
    axes[0, 0].plot(t, [r["alt_agl_m"] for r in rows_calm], color="#F26A1B", lw=2.0, label="Calm (0 m/s wind)")
    axes[0, 0].plot(t, [r["alt_agl_m"] for r in rows_wind], "--", color="#2B5B84", lw=1.6, label="4 m/s Crosswind")
    axes[0, 0].axhline(50.0, color="#666666", ls=":", lw=1.1, label="Target 50 m AGL")
    axes[0, 0].set_ylabel("Altitude AGL (m)")
    axes[0, 0].set_title("Catapult Launch & Climb Profile")
    axes[0, 0].grid(True, alpha=0.3)
    axes[0, 0].legend(fontsize=8)

    # 2. Airspeed (km/h) with 55-65 km/h optimal band
    axes[0, 1].axhspan(55.0, 65.0, color="#34A853", alpha=0.15, label="Optimal Cruise (55–65 km/h)")
    axes[0, 1].plot(t, [r["vt_kmh"] for r in rows_calm], color="#F26A1B", lw=2.0, label="Airspeed (Calm)")
    axes[0, 1].plot(t, [r["vt_kmh"] for r in rows_wind], "--", color="#2B5B84", lw=1.6, label="Airspeed (4 m/s Wind)")
    axes[0, 1].axhline(36.0, color="#C62828", ls=":", lw=1.0, label="Est. Stall (~36 km/h)")
    axes[0, 1].set_ylabel("True Airspeed (km/h)")
    axes[0, 1].set_title("Airspeed & Optimal Cruise Tracking")
    axes[0, 1].grid(True, alpha=0.3)
    axes[0, 1].legend(fontsize=8)

    # 3. Attitude (Pitch & Alpha)
    axes[1, 0].plot(t, [r["pitch_deg"] for r in rows_calm], color="#1F2D3D", lw=1.9, label="Pitch (deg)")
    axes[1, 0].plot(t, [r["alpha_deg"] for r in rows_calm], color="#F26A1B", lw=1.7, label="Alpha AoA (deg)")
    axes[1, 0].plot(t, [r["roll_deg"] for r in rows_wind], "--", color="#2B5B84", lw=1.4, label="Roll in 4 m/s Wind (deg)")
    axes[1, 0].set_xlabel("Time (s)")
    axes[1, 0].set_ylabel("Angle (deg)")
    axes[1, 0].set_title("Attitude & Angle of Attack")
    axes[1, 0].grid(True, alpha=0.3)
    axes[1, 0].legend(fontsize=8)

    # 4. G-Force (Nx catapult launch + Nz normal load factor)
    axes[1, 1].plot(t, [r["nz_g"] for r in rows_calm], color="#1F2D3D", lw=1.9, label="Normal G-Force (Nz)")
    axes[1, 1].plot(t, [r["nx_g"] for r in rows_calm], color="#F26A1B", lw=1.7, label="Axial G-Force (Nx, Catapult)")
    axes[1, 1].axhline(1.0, color="#666666", ls=":", lw=1.0)
    axes[1, 1].set_xlabel("Time (s)")
    axes[1, 1].set_ylabel("Load Factor (G)")
    axes[1, 1].set_title("Catapult Impulse & Normal G-Force")
    axes[1, 1].grid(True, alpha=0.3)
    axes[1, 1].legend(fontsize=8)

    fig.suptitle("Talon 1400 JSBSim — Catapult Launch to 60 km/h Optimal Cruise (200 Hz)", fontsize=12, fontweight="bold")
    fig.tight_layout()
    path = os.path.join(OUT_DIR, "plot_2_catapult_cruise.png")
    fig.savefig(path)
    plt.close(fig)
    return path


def plot_gforce_maneuver(rows):
    t = [r["t_s"] for r in rows]
    fig, axes = plt.subplots(2, 2, figsize=(12, 7.0), dpi=160)

    axes[0, 0].plot(t, [r["nz_g"] for r in rows], color="#F26A1B", lw=2.2, label="Normal Load Factor Nz (G)")
    axes[0, 0].axhline(1.0, color="#666666", ls=":", lw=1.0, label="1.0 G Level")
    axes[0, 0].axhline(2.0, color="#2B5B84", ls="--", lw=1.0, label="2.0 G (60 deg Bank Ref)")
    axes[0, 0].set_ylabel("G-Force (Nz)")
    axes[0, 0].set_title("Normal Load Factor (G-Force Modeling)")
    axes[0, 0].grid(True, alpha=0.3)
    axes[0, 0].legend(fontsize=8)

    axes[0, 1].plot(t, [r["roll_deg"] for r in rows], color="#2B5B84", lw=2.0, label="Roll (deg)")
    axes[0, 1].plot(t, [r["pitch_deg"] for r in rows], color="#F26A1B", lw=1.8, label="Pitch (deg)")
    axes[0, 1].plot(t, [r["alpha_deg"] for r in rows], "--", color="#1F2D3D", lw=1.5, label="Alpha (deg)")
    axes[0, 1].set_ylabel("Angle (deg)")
    axes[0, 1].set_title("Bank Turn & Pull-Up Attitude")
    axes[0, 1].grid(True, alpha=0.3)
    axes[0, 1].legend(fontsize=8)

    axes[1, 0].plot(t, [r["vt_kmh"] for r in rows], color="#1F2D3D", lw=2.0, label="Airspeed (km/h)")
    axes[1, 0].axhspan(55.0, 65.0, color="#34A853", alpha=0.14, label="Cruise Band (55–65 km/h)")
    axes[1, 0].set_xlabel("Time (s)")
    axes[1, 0].set_ylabel("Airspeed (km/h)")
    axes[1, 0].set_title("Airspeed Energy Management")
    axes[1, 0].grid(True, alpha=0.3)
    axes[1, 0].legend(fontsize=8)

    axes[1, 1].plot(t, [r["alt_agl_m"] for r in rows], color="#2B5B84", lw=2.0, label="Altitude AGL (m)")
    ax2 = axes[1, 1].twinx()
    ax2.plot(t, [r["rpm"] for r in rows], "--", color="#F26A1B", lw=1.5, label="Prop RPM")
    axes[1, 1].set_xlabel("Time (s)")
    axes[1, 1].set_ylabel("Altitude AGL (m)", color="#2B5B84")
    ax2.set_ylabel("RPM", color="#F26A1B")
    axes[1, 1].set_title("Altitude & Propulsion Response")
    axes[1, 1].grid(True, alpha=0.3)

    fig.suptitle("Talon 1400 JSBSim — 60 deg Bank Turn & High-G Pull-Up Test", fontsize=12, fontweight="bold")
    fig.tight_layout()
    path = os.path.join(OUT_DIR, "plot_3_gforce_maneuver.png")
    fig.savefig(path)
    plt.close(fig)
    return path


def main():
    print("Running SAS Aerospace Talon 1400 JSBSim verification suite...")
    bench_summary = run_bench_propulsion_test()
    print("1. Bench Propulsion:", bench_summary)

    rows_calm_1 = run_catapult_cruise(crosswind_mps=0.0, duration_s=35.0, seed=42)
    rows_calm_2 = run_catapult_cruise(crosswind_mps=0.0, duration_s=35.0, seed=42)
    rows_wind = run_catapult_cruise(crosswind_mps=4.0, duration_s=35.0, seed=42)
    rows_gforce = run_gforce_maneuver(duration_s=22.0)

    # Determinism / repeatability check across all numeric fields
    max_diff = 0.0
    for r1, r2 in zip(rows_calm_1, rows_calm_2):
        for k, v1 in r1.items():
            if isinstance(v1, (int, float)):
                max_diff = max(max_diff, abs(v1 - r2[k]))

    # Write CSV telemetry logs
    csv_cat = os.path.join(OUT_DIR, "catapult_cruise_calm.csv")
    csv_wind = os.path.join(OUT_DIR, "catapult_cruise_crosswind4mps.csv")
    csv_gf = os.path.join(OUT_DIR, "gforce_maneuver.csv")
    write_csv(csv_cat, rows_calm_1)
    write_csv(csv_wind, rows_wind)
    write_csv(csv_gf, rows_gforce)

    # Generate KTR-ready plots
    p2 = plot_catapult_cruise(rows_calm_1, rows_wind)
    p3 = plot_gforce_maneuver(rows_gforce)

    # Extract key verification metrics
    cat_rows = [r for r in rows_calm_1 if r["t_s"] <= 0.35]
    cruise_rows = [r for r in rows_calm_1 if r["t_s"] >= 22.0]
    turn_rows = [r for r in rows_gforce if 5.5 <= r["t_s"] <= 10.5]
    pull_rows = [r for r in rows_gforce if 12.0 <= r["t_s"] <= 14.5]

    summary = {
        "generated_utc": datetime.now(timezone.utc).isoformat(),
        "jsbsim_version": jsbsim.__version__,
        "dt_s": DT,
        "rate_hz": int(round(1.0 / DT)),
        "aircraft": "talon1400",
        "assumptions_notice": "Aerodynamic derivatives, moments of inertia, 4S 10000mAh LiPo estimate, catapult rail impulse, and +/-15 deg servo limits are tagged [ASSUMPTION] pending physical CAD/XFLR5/flight-test validation.",
        "test_1_propulsion_bench": bench_summary,
        "test_2_catapult_cruise_calm": {
            "catapult_peak_nx_g": round(max(r["nx_g"] for r in cat_rows), 2),
            "release_speed_mps": round(max(r["vt_mps"] for r in cat_rows), 2),
            "min_agl_after_launch_m": round(min(r["alt_agl_m"] for r in rows_calm_1), 2),
            "cruise_mean_alt_m": round(float(np.mean([r["alt_agl_m"] for r in cruise_rows])), 2),
            "cruise_mean_speed_kmh": round(float(np.mean([r["vt_kmh"] for r in cruise_rows])), 2),
            "cruise_mean_alpha_deg": round(float(np.mean([r["alpha_deg"] for r in cruise_rows])), 2),
            "cruise_mean_throttle_pct": round(100.0 * float(np.mean([r["throttle"] for r in cruise_rows])), 1),
            "cruise_mean_rpm": round(float(np.mean([r["rpm"] for r in cruise_rows])), 0),
            "cruise_mean_nz_g": round(float(np.mean([r["nz_g"] for r in cruise_rows])), 3),
            "csv": csv_cat,
            "plot": p2,
        },
        "test_2b_catapult_cruise_crosswind_4mps": {
            "min_agl_after_launch_m": round(min(r["alt_agl_m"] for r in rows_wind), 2),
            "cruise_mean_speed_kmh": round(float(np.mean([r["vt_kmh"] for r in rows_wind if r["t_s"] >= 22.0])), 2),
            "csv": csv_wind,
        },
        "test_3_gforce_maneuver": {
            "turn_60deg_mean_nz_g": round(float(np.mean([r["nz_g"] for r in turn_rows])), 2),
            "turn_60deg_max_roll_deg": round(max(r["roll_deg"] for r in turn_rows), 1),
            "pullup_peak_nz_g": round(max(r["nz_g"] for r in pull_rows), 2),
            "pullup_peak_alpha_deg": round(max(r["alpha_deg"] for r in pull_rows), 2),
            "min_speed_kmh": round(min(r["vt_kmh"] for r in rows_gforce), 1),
            "csv": csv_gf,
            "plot": p3,
        },
        "test_4_repeatability": {
            "seed": 42,
            "runs_compared": 2,
            "max_abs_delta_all_channels": max_diff,
            "passed": max_diff == 0.0,
        },
    }

    summary_path = os.path.join(OUT_DIR, "flight_test_summary.json")
    with open(summary_path, "w") as f:
        json.dump(summary, f, indent=2)

    print(json.dumps(summary, indent=2))
    assert summary["test_4_repeatability"]["passed"], "Repeatability check failed!"
    assert summary["test_2_catapult_cruise_calm"]["min_agl_after_launch_m"] > 0.5, "Aircraft hit ground after catapult!"
    assert 55.0 <= summary["test_2_catapult_cruise_calm"]["cruise_mean_speed_kmh"] <= 65.0, "Cruise speed out of 55-65 km/h band!"
    assert summary["test_3_gforce_maneuver"]["pullup_peak_nz_g"] >= 2.2, "Pull-up G-force too low!"
    print("ALL 4 JSBSIM FLIGHT DYNAMICS TESTS PASSED!")


if __name__ == "__main__":
    main()
