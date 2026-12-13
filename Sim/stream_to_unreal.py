"""
SAS Aerospace - Talon 1400 Live JSBSim -> Unreal Engine 5.7 UDP Bridge Streamer
Runs real-time 200 Hz JSBSim 6-DoF physics (or replays a logged CSV flight file)
and streams compact JSON state packets at 60 Hz over UDP to ATalonFlightBridgeActor
in L_FlightTest (default 127.0.0.1:5505).

Examples:
  # Live catapult launch -> 50 m climb -> 60 km/h cruise -> 60 deg bank turn -> pull-up
  Sim/.venv/bin/python Sim/stream_to_unreal.py

  # Live with 4 m/s crosswind and looping demo
  Sim/.venv/bin/python Sim/stream_to_unreal.py --scenario catapult --wind-mps 4.0 --loop

  # Live high-G maneuver test
  Sim/.venv/bin/python Sim/stream_to_unreal.py --scenario gforce

  # Deterministic replay of a logged CSV test run
  Sim/.venv/bin/python Sim/stream_to_unreal.py --mode replay --csv Sim/results/catapult_cruise_calm.csv
"""
import argparse
import csv
import json
import math
import os
import socket
import sys
import time

import jsbsim

SIM_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(SIM_DIR)
JSBSIM_ROOT = os.path.join(SIM_DIR, "JSBSim")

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
ISA_P0_PA = 101325.0
ISA_RHO0 = 1.225


def isa_pressure_pa(alt_m: float) -> float:
    return ISA_P0_PA * ((1.0 - 2.25577e-5 * max(-500.0, alt_m)) ** 5.25588)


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


def make_udp_packet(fdm, t_s, lat0_deg, lon0_deg, phase):
    lat_deg = fdm["position/lat-gc-deg"]
    lon_deg = fdm["position/long-gc-deg"]
    north_m = math.radians(lat_deg - lat0_deg) * EARTH_R_M
    east_m = math.radians(lon_deg - lon0_deg) * EARTH_R_M * math.cos(math.radians(lat0_deg))
    alt_m = fdm["position/h-agl-ft"] * FT_TO_M
    alt_msl_m = fdm["position/h-sl-ft"] * FT_TO_M
    vt_mps = fdm["velocities/vt-fps"] * FPS_TO_MPS
    vn_mps = fdm["velocities/v-north-fps"] * FPS_TO_MPS
    ve_mps = fdm["velocities/v-east-fps"] * FPS_TO_MPS
    vu_mps = -fdm["velocities/v-down-fps"] * FPS_TO_MPS
    u_mps = fdm["velocities/u-fps"] * FPS_TO_MPS
    v_mps = fdm["velocities/v-fps"] * FPS_TO_MPS
    w_mps = fdm["velocities/w-fps"] * FPS_TO_MPS
    p_dps = fdm["velocities/p-rad_sec"] * RAD_TO_DEG
    q_dps = fdm["velocities/q-rad_sec"] * RAD_TO_DEG
    r_dps = fdm["velocities/r-rad_sec"] * RAD_TO_DEG
    baro_pa = fdm["atmosphere/P-psf"] * PSF_TO_PA
    qbar_pa = fdm["aero/qbar-psf"] * PSF_TO_PA
    ail_l_deg = fdm["fcs/left-aileron-pos-rad"] * RAD_TO_DEG
    ail_r_deg = fdm["fcs/right-aileron-pos-rad"] * RAD_TO_DEG
    vtail_l_deg = fdm["fcs/vtail-left-norm"] * 15.0
    vtail_r_deg = fdm["fcs/vtail-right-norm"] * 15.0
    thrust_n = fdm["propulsion/engine[0]/thrust-lbs"] * LBF_TO_N
    power_w = fdm["propulsion/engine[0]/power-hp"] * HP_TO_W
    return {
        "t": round(t_s, 4),
        "n": round(north_m, 4),
        "e": round(east_m, 4),
        "alt": round(alt_m, 4),
        "alt_msl": round(alt_msl_m, 4),
        "lat": round(lat_deg, 7),
        "lon": round(lon_deg, 7),
        "origin_lat": round(lat0_deg, 7),
        "origin_lon": round(lon0_deg, 7),
        "vn": round(vn_mps, 3),
        "ve": round(ve_mps, 3),
        "vu": round(vu_mps, 3),
        "u_mps": round(u_mps, 3),
        "v_mps": round(v_mps, 3),
        "w_mps": round(w_mps, 3),
        "roll": round(fdm["attitude/phi-deg"], 3),
        "pitch": round(fdm["attitude/theta-deg"], 3),
        "yaw": round(fdm["attitude/psi-deg"], 3),
        "p_dps": round(p_dps, 3),
        "q_dps": round(q_dps, 3),
        "r_dps": round(r_dps, 3),
        "ias_kmh": round(vt_mps * MPS_TO_KMH, 2),
        "vt_mps": round(vt_mps, 2),
        "nx": round(fdm["accelerations/n-pilot-x-norm"], 4),
        "ny": round(fdm["accelerations/n-pilot-y-norm"], 4),
        "nz": round(-fdm["accelerations/n-pilot-z-norm"], 4),
        "alpha": round(fdm["aero/alpha-deg"], 2),
        "beta": round(fdm["aero/beta-deg"], 2),
        "baro_pa": round(baro_pa, 2),
        "qbar_pa": round(qbar_pa, 2),
        "rpm": round(fdm["propulsion/engine[0]/propeller-rpm"], 1),
        "thrust_n": round(thrust_n, 3),
        "power_w": round(power_w, 2),
        "thr": round(fdm["fcs/throttle-pos-norm"], 3),
        "ail": round(fdm["fcs/aileron-cmd-norm"], 3),
        "elev": round(fdm["fcs/elevator-cmd-norm"], 3),
        "rud": round(fdm["fcs/rudder-cmd-norm"], 3),
        "ail_l_deg": round(ail_l_deg, 2),
        "ail_r_deg": round(ail_r_deg, 2),
        "vtail_l_deg": round(vtail_l_deg, 2),
        "vtail_r_deg": round(vtail_r_deg, 2),
        "phase": phase,
    }


def run_live_catapult(sock, addr, wind_mps, duration_s, send_hz, record_csv=""):
    fdm = new_fdm("reset_catapult")
    fdm["atmosphere/wind-east-fps"] = wind_mps * MPS_TO_FPS
    fdm["forces/hold-down"] = 1
    fdm["fcs/throttle-cmd-norm"] = 0.0
    fdm["fcs/catapult-force-lbs"] = 0.0

    # Pre-launch motor spool on rail (1.0 s) so ESC + prop spin up cleanly before launch
    for k in range(int(1.0 / DT)):
        fdm["fcs/throttle-cmd-norm"] = min(0.82, 0.82 * (k / (0.6 / DT)))
        fdm.run()

    lat0 = fdm["position/lat-gc-deg"]
    lon0 = fdm["position/long-gc-deg"]

    target_alt_m = 50.0
    target_vt_mps = 60.0 / 3.6
    alt_int = 0.0
    vt_int = 0.0
    send_stride = max(1, int(round((1.0 / DT) / send_hz)))
    t_wall0 = time.perf_counter()
    steps = int(duration_s / DT)
    csv_file = None
    csv_writer = None
    if record_csv:
        os.makedirs(os.path.dirname(os.path.abspath(record_csv)), exist_ok=True)
        csv_file = open(record_csv, "w", newline="")

    for step in range(steps):
        t = step * DT
        alt_m = fdm["position/h-agl-ft"] * FT_TO_M
        vt_mps = fdm["velocities/vt-fps"] * FPS_TO_MPS
        phi_deg = fdm["attitude/phi-deg"]
        theta_deg = fdm["attitude/theta-deg"]
        p_dps = fdm["velocities/p-rad_sec"] * RAD_TO_DEG
        q_dps = fdm["velocities/q-rad_sec"] * RAD_TO_DEG

        if t < 0.8:
            # Countdown hold on rail so viewer sees spool-up on catapult
            phase = "RAIL SPOOL"
            fdm["forces/hold-down"] = 1
            fdm["fcs/catapult-force-lbs"] = 0.0
            fdm["fcs/throttle-cmd-norm"] = 0.82
            fdm["fcs/elevator-cmd-norm"] = 0.0
            fdm["fcs/aileron-cmd-norm"] = 0.0
            fdm["fcs/rudder-cmd-norm"] = 0.0
        elif t < 1.08:
            phase = "CATAPULT"
            fdm["forces/hold-down"] = 0
            fdm["fcs/catapult-force-lbs"] = 27.5
            fdm["fcs/throttle-cmd-norm"] = 0.82
            fdm["fcs/elevator-cmd-norm"] = 0.0
            fdm["fcs/aileron-cmd-norm"] = 0.0
            fdm["fcs/rudder-cmd-norm"] = 0.0
        elif t < 24.0:
            fdm["forces/hold-down"] = 0
            fdm["fcs/catapult-force-lbs"] = 0.0
            phase = "CLIMB" if alt_m < 44.0 else "CRUISE"
            alt_err = target_alt_m - alt_m
            alt_int = max(-20.0, min(20.0, alt_int + alt_err * DT))
            theta_cmd = max(-8.0, min(14.0, 0.42 * alt_err + 0.05 * alt_int))
            elev_cmd = max(-0.85, min(0.85, -0.045 * (theta_cmd - theta_deg) + 0.012 * q_dps))
            ail_cmd = max(-0.7, min(0.7, 0.032 * (0.0 - phi_deg) - 0.009 * p_dps))
            vt_err = target_vt_mps - vt_mps
            vt_int = max(-0.3, min(0.3, vt_int + vt_err * 0.08 * DT))
            thr_cmd = max(0.08, min(0.88, 0.28 + 0.09 * vt_err + vt_int + 0.018 * max(0.0, theta_cmd)))
            fdm["fcs/elevator-cmd-norm"] = elev_cmd
            fdm["fcs/aileron-cmd-norm"] = ail_cmd
            fdm["fcs/rudder-cmd-norm"] = 0.0
            fdm["fcs/throttle-cmd-norm"] = thr_cmd
        elif t < 36.0:
            # Smooth 58 deg banked orbit turn (~1.85 G) holding ~62-66 km/h
            phase = "BANK TURN"
            phi_cmd = 58.0
            theta_cmd = 4.5 + max(-6.0, min(8.0, 0.25 * (target_alt_m - alt_m)))
            fdm["fcs/aileron-cmd-norm"] = max(-0.85, min(0.85, 0.030 * (phi_cmd - phi_deg) - 0.008 * p_dps))
            fdm["fcs/elevator-cmd-norm"] = max(-0.85, min(0.85, -0.048 * (theta_cmd - theta_deg) + 0.011 * q_dps))
            fdm["fcs/rudder-cmd-norm"] = 0.08
            vt_err = (64.0 / 3.6) - vt_mps
            fdm["fcs/throttle-cmd-norm"] = max(0.08, min(0.42, 0.20 + 0.06 * vt_err))
        elif t < 40.0:
            # Controlled operational pull-up (~2.5-2.8 G)
            phase = "PULL-UP"
            theta_cmd = 26.0
            fdm["fcs/aileron-cmd-norm"] = max(-0.85, min(0.85, 0.032 * (0.0 - phi_deg) - 0.009 * p_dps))
            fdm["fcs/elevator-cmd-norm"] = max(-0.85, min(0.85, -0.055 * (theta_cmd - theta_deg) + 0.009 * q_dps))
            fdm["fcs/rudder-cmd-norm"] = 0.0
            fdm["fcs/throttle-cmd-norm"] = 0.42
        else:
            phase = "CRUISE"
            alt_err = target_alt_m - alt_m
            theta_cmd = max(-10.0, min(12.0, 0.35 * alt_err))
            fdm["fcs/aileron-cmd-norm"] = max(-0.7, min(0.7, 0.032 * (0.0 - phi_deg) - 0.009 * p_dps))
            fdm["fcs/elevator-cmd-norm"] = max(-0.85, min(0.85, -0.045 * (theta_cmd - theta_deg) + 0.012 * q_dps))
            fdm["fcs/rudder-cmd-norm"] = 0.0
            vt_err = target_vt_mps - vt_mps
            fdm["fcs/throttle-cmd-norm"] = max(0.08, min(0.85, 0.28 + 0.08 * vt_err))

        fdm.run()

        if step % send_stride == 0:
            pkt = make_udp_packet(fdm, t, lat0, lon0, phase)
            sock.sendto(json.dumps(pkt, separators=(",", ":")).encode("utf-8"), addr)
            if csv_file is not None:
                if csv_writer is None:
                    csv_writer = csv.DictWriter(csv_file, fieldnames=list(pkt.keys()))
                    csv_writer.writeheader()
                csv_writer.writerow(pkt)
            if step % (send_stride * 15) == 0:
                print(
                    f"\r[LIVE] t={pkt['t']:5.1f}s | {pkt['phase']:10s} | "
                    f"IAS={pkt['ias_kmh']:5.1f} km/h | ALT={pkt['alt']:5.1f} m | "
                    f"Nz={pkt['nz']:4.2f} G | pqr=({pkt['p_dps']:+5.1f},{pkt['q_dps']:+5.1f},{pkt['r_dps']:+5.1f}) dps | "
                    f"RPM={pkt['rpm']:6.0f}",
                    end="", flush=True,
                )
            # Real-time pacing
            target_wall = t_wall0 + t
            now = time.perf_counter()
            if target_wall > now:
                time.sleep(target_wall - now)
    if csv_file is not None:
        csv_file.close()
    print()


def run_replay_csv(sock, addr, csv_path, speed):
    with open(csv_path, newline="") as f:
        rows = list(csv.DictReader(f))
    if not rows:
        raise RuntimeError(f"CSV file is empty: {csv_path}")

    lat0 = float(rows[0]["lat_deg"])
    lon0 = float(rows[0]["lon_deg"])
    t0_sim = float(rows[0]["t_s"])
    t0_wall = time.perf_counter()
    prev_pos = None
    prev_t = None

    for idx, row in enumerate(rows):
        t_s = float(row["t_s"]) - t0_sim
        lat = float(row["lat_deg"])
        lon = float(row["lon_deg"])
        north_m = math.radians(lat - lat0) * EARTH_R_M
        east_m = math.radians(lon - lon0) * EARTH_R_M * math.cos(math.radians(lat0))
        alt_m = float(row["alt_agl_m"])
        vt_mps = float(row["vt_mps"])
        if prev_pos is not None and (t_s - prev_t) > 1e-4:
            dt_r = t_s - prev_t
            vn_mps = (north_m - prev_pos[0]) / dt_r
            ve_mps = (east_m - prev_pos[1]) / dt_r
            vu_mps = (alt_m - prev_pos[2]) / dt_r
        else:
            vn_mps = ve_mps = vu_mps = 0.0
        prev_pos = (north_m, east_m, alt_m)
        prev_t = t_s
        ail_cmd = float(row.get("ail_cmd", row.get("aileron", 0.0)))
        elev_cmd = float(row.get("elev_cmd", row.get("elevator", 0.0)))
        rud_cmd = float(row.get("rud_cmd", row.get("rudder", 0.0)))
        pkt = {
            "t": round(t_s, 4),
            "n": round(north_m, 4),
            "e": round(east_m, 4),
            "alt": round(alt_m, 4),
            "alt_msl": round(alt_m, 4),
            "lat": round(lat, 7),
            "lon": round(lon, 7),
            "origin_lat": round(lat0, 7),
            "origin_lon": round(lon0, 7),
            "vn": round(vn_mps, 3),
            "ve": round(ve_mps, 3),
            "vu": round(vu_mps, 3),
            "u_mps": round(vt_mps, 3),
            "v_mps": 0.0,
            "w_mps": 0.0,
            "roll": round(float(row["roll_deg"]), 3),
            "pitch": round(float(row["pitch_deg"]), 3),
            "yaw": round(float(row["yaw_deg"]), 3),
            "p_dps": round(float(row.get("p_dps", 0.0)), 3),
            "q_dps": round(float(row.get("q_dps", 0.0)), 3),
            "r_dps": round(float(row.get("r_dps", 0.0)), 3),
            "ias_kmh": round(float(row["vt_kmh"]), 2),
            "vt_mps": round(vt_mps, 2),
            "nx": round(float(row.get("nx_g", 0.0)), 4),
            "ny": round(float(row.get("ny_g", 0.0)), 4),
            "nz": round(float(row["nz_g"]), 4),
            "alpha": round(float(row["alpha_deg"]), 2),
            "beta": round(float(row["beta_deg"]), 2),
            "baro_pa": round(isa_pressure_pa(alt_m), 2),
            "qbar_pa": round(0.5 * ISA_RHO0 * vt_mps * vt_mps, 2),
            "rpm": round(float(row["rpm"]), 1),
            "thrust_n": round(float(row.get("thrust_n", 0.0)), 3),
            "power_w": round(float(row.get("shaft_power_w", 0.0)), 2),
            "thr": round(float(row["throttle"]), 3),
            "ail": round(ail_cmd, 3),
            "elev": round(elev_cmd, 3),
            "rud": round(rud_cmd, 3),
            "ail_l_deg": round(ail_cmd * 15.0, 2),
            "ail_r_deg": round(-ail_cmd * 15.0, 2),
            "vtail_l_deg": round(float(row.get("vtail_l_deg", 0.0)), 2),
            "vtail_r_deg": round(float(row.get("vtail_r_deg", 0.0)), 2),
            "phase": row["phase"].upper(),
        }
        sock.sendto(json.dumps(pkt, separators=(",", ":")).encode("utf-8"), addr)
        if idx % 10 == 0:
            print(
                f"\r[REPLAY] t={pkt['t']:5.1f}s | {pkt['phase']:10s} | "
                f"IAS={pkt['ias_kmh']:5.1f} km/h | ALT={pkt['alt']:5.1f} m | "
                f"Nz={pkt['nz']:4.2f} G | RPM={pkt['rpm']:6.0f}",
                end="", flush=True,
            )
        target_wall = t0_wall + (t_s / max(0.05, speed))
        now = time.perf_counter()
        if target_wall > now:
            time.sleep(target_wall - now)
    print()


def main():
    parser = argparse.ArgumentParser(description="Talon 1400 JSBSim -> Unreal Engine 5.7 UDP Streamer")
    parser.add_argument("--mode", choices=("live", "replay"), default="live")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=5505)
    parser.add_argument("--wind-mps", type=float, default=0.0, help="Crosswind m/s in live mode")
    parser.add_argument("--duration", type=float, default=50.0, help="Live flight duration in seconds")
    parser.add_argument("--hz", type=float, default=100.0, help="UDP transmit rate in Hz (default 100 Hz)")
    parser.add_argument("--csv", default=os.path.join(ROOT, "Sim/results/catapult_cruise_calm.csv"))
    parser.add_argument("--speed", type=float, default=1.0, help="Replay speed multiplier")
    parser.add_argument("--record-csv", default="", help="Optional CSV path to log live 6-DoF packets")
    parser.add_argument("--loop", action="store_true", help="Loop continuously until Ctrl+C")
    args = parser.parse_args()

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    addr = (args.host, args.port)
    print(f"Talon 1400 JSBSim UDP Bridge -> {args.host}:{args.port} (mode={args.mode})")

    try:
        while True:
            if args.mode == "live":
                run_live_catapult(sock, addr, args.wind_mps, args.duration, args.hz, args.record_csv)
            else:
                run_replay_csv(sock, addr, args.csv, args.speed)
            if not args.loop:
                break
    except KeyboardInterrupt:
        print("\nStopped by user.")
    finally:
        sock.close()


if __name__ == "__main__":
    main()
