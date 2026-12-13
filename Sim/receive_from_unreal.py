"""
talon 1400 — unreal engine -> ros 2 test receiver (udp 6-dof telemetry + synthetic sensors + tcp jpeg camera)

connects to:
  - tcp camera stream:  ATalonCameraStreamActor (default host:5510, 28-byte 'TJPG' header + jpeg)
  - udp telemetry out:  ATalonFlightBridgeActor (default 0.0.0.0:5506, compact utf-8 json)

examples:
  # localhost test (camera + telemetry + synthetic sensors)
  Sim/.venv/bin/python Sim/receive_from_unreal.py --save-frame Sim/results/tcp_live_frame.jpg

  # telemetry & synthetic sensor verification only (no camera connection needed)
  Sim/.venv/bin/python Sim/receive_from_unreal.py --telemetry-only --record-jsonl Sim/results/live_sensors.jsonl

  # remote test over tailscale (unreal running on mac with tailscale ip 100.x.y.z)
  Sim/.venv/bin/python Sim/receive_from_unreal.py --host 100.x.y.z --cam-port 5510 --tel-port 5506
"""
import argparse
import json
import os
import socket
import struct
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sensor_models import SensorNoiseConfig, SyntheticSensorSuite, extract_canonical_state

HEADER_FMT = "!4sIdHHII"  # magic(4), seq(u32), ts(f64), w(u16), h(u16), jpeg_size(u32), flags(u32)
HEADER_SIZE = struct.calcsize(HEADER_FMT)  # 28 bytes


def recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray(n)
    view = memoryview(buf)
    got = 0
    while got < n:
        chunk = sock.recv_into(view[got:], n - got)
        if chunk == 0:
            raise ConnectionError("tcp connection closed by server")
        got += chunk
    return bytes(buf)


def format_telemetry_summary(tel: dict, sens: dict) -> str:
    s = extract_canonical_state(tel)
    imu = sens["imu_frd"]
    baro = sens["baro"]
    gps = sens["gps"]
    frame = tel.get("coord_frame", "ned")
    pitot_str = f" pitot={sens['pitot']['ias_mps']:.1f}m/s" if "pitot" in sens else ""
    return (
        f"tel({frame}): pos=({s['north_m']:+.1f}N,{s['east_m']:+.1f}E,{s['alt_agl_m']:.1f}m) "
        f"vel=({s['vn_mps']:+.1f},{s['ve_mps']:+.1f},{s['vu_mps']:+.1f})m/s "
        f"rpy=({s['roll_deg']:+.1f},{s['pitch_deg']:+.1f},{s['yaw_deg']:.1f}) "
        f"pqr=({s['p_dps']:+.1f},{s['q_dps']:+.1f},{s['r_dps']:+.1f})dps "
        f"ctrl(a={s['ail']:+.2f},e={s['elev']:+.2f},r={s['rud']:+.2f},t={s['thr']:.2f}) "
        f"imu_az={imu['az_mps2']:+.2f}m/s2 vt={s['vt_mps']:.1f}m/s{pitot_str} "
        f"baro={baro['pressure_pa']:.0f}Pa gps=({gps['lat_deg']:.5f},{gps['lon_deg']:.5f}) "
        f"[{tel.get('phase', '-')}]"
    )


def udp_telemetry_listener(
    bind_host: str,
    port: int,
    state: dict,
    stop_evt: threading.Event,
    sensors: SyntheticSensorSuite,
    record_jsonl: str = "",
):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind((bind_host, port))
    sock.settimeout(0.25)
    out_f = None
    if record_jsonl:
        os.makedirs(os.path.dirname(os.path.abspath(record_jsonl)), exist_ok=True)
        out_f = open(record_jsonl, "w", encoding="utf-8")
    try:
        while not stop_evt.is_set():
            try:
                data, _ = sock.recvfrom(8192)
            except socket.timeout:
                continue
            try:
                pkt = json.loads(data.decode("utf-8"))
                sens = sensors.sample(pkt)
                state["telemetry"] = pkt
                state["sensors"] = sens
                state["tel_count"] += 1
                if out_f is not None:
                    out_f.write(json.dumps({"telemetry": pkt, "sensors": sens}, separators=(",", ":")) + "\n")
            except Exception:
                pass
    finally:
        if out_f is not None:
            out_f.close()
        sock.close()


def main():
    parser = argparse.ArgumentParser(description="Talon 1400 Unreal -> ROS 2 TCP JPEG + UDP Telemetry/Sensor Receiver")
    parser.add_argument("--host", default="127.0.0.1", help="Unreal Engine host IP (localhost or Tailscale IP)")
    parser.add_argument("--cam-port", type=int, default=5510, help="TCP JPEG camera port (default 5510)")
    parser.add_argument("--tel-port", type=int, default=5506, help="Local UDP telemetry listen port (default 5506)")
    parser.add_argument("--tel-bind", default="0.0.0.0", help="Local UDP bind address (default 0.0.0.0)")
    parser.add_argument("--save-frame", default="", help="Optional path to save one received JPEG frame")
    parser.add_argument("--record-jsonl", default="", help="Optional JSONL path to log telemetry + synthetic sensors")
    parser.add_argument("--telemetry-only", action="store_true", help="Listen to UDP telemetry & sensors only (skip TCP camera)")
    parser.add_argument("--no-sensor-noise", action="store_true", help="Disable synthetic sensor noise (ground-truth sensors)")
    parser.add_argument("--enable-pitot", action="store_true", help="Enable optional synthetic pitot sensor (off by default)")
    parser.add_argument("--seed", type=int, default=42, help="Deterministic PRNG seed for synthetic sensor noise")
    parser.add_argument("--duration", type=float, default=0.0, help="Stop after N seconds (0 = run until Ctrl+C)")
    args = parser.parse_args()

    sensors = SyntheticSensorSuite(
        SensorNoiseConfig(enable_noise=not args.no_sensor_noise, enable_pitot=args.enable_pitot, seed=args.seed)
    )
    state = {"telemetry": None, "sensors": None, "tel_count": 0}
    stop_evt = threading.Event()
    tel_thread = threading.Thread(
        target=udp_telemetry_listener,
        args=(args.tel_bind, args.tel_port, state, stop_evt, sensors, args.record_jsonl),
        daemon=True,
    )
    tel_thread.start()

    print(
        f"listening udp telemetry on {args.tel_bind}:{args.tel_port} "
        f"(sensor_noise={not args.no_sensor_noise}, seed={args.seed})"
    )

    t_start = time.perf_counter()
    t_last_log = t_start
    frames_in_window = 0
    total_frames = 0
    saved_once = False

    try:
        if args.telemetry_only:
            while not stop_evt.is_set():
                now = time.perf_counter()
                if args.duration > 0 and (now - t_start) >= args.duration:
                    break
                if (now - t_last_log) >= 1.0:
                    t_last_log = now
                    tel = state["telemetry"]
                    sens = state["sensors"]
                    if tel and sens:
                        print(f"[tel #{state['tel_count']}] {format_telemetry_summary(tel, sens)}")
                    else:
                        print("[tel] waiting for UDP telemetry packets...")
                time.sleep(0.05)
        else:
            print(f"connecting tcp camera stream at {args.host}:{args.cam_port} ...")
            while not stop_evt.is_set():
                if args.duration > 0 and (time.perf_counter() - t_start) >= args.duration:
                    break
                sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                sock.settimeout(3.0)
                try:
                    sock.connect((args.host, args.cam_port))
                    sock.settimeout(3.0)
                    print(f"connected to tcp camera {args.host}:{args.cam_port}")
                    while not stop_evt.is_set():
                        if args.duration > 0 and (time.perf_counter() - t_start) >= args.duration:
                            break
                        hdr = recv_exact(sock, HEADER_SIZE)
                        magic, seq, ts, w, h, jpeg_size, flags = struct.unpack(HEADER_FMT, hdr)
                        if magic != b"TJPG":
                            raise ValueError(f"bad frame magic: {magic!r}")
                        if jpeg_size == 0 or jpeg_size > 10 * 1024 * 1024:
                            raise ValueError(f"invalid jpeg_size: {jpeg_size}")
                        jpeg_bytes = recv_exact(sock, jpeg_size)
                        valid_soi_eoi = jpeg_bytes.startswith(b"\xff\xd8") and jpeg_bytes.endswith(b"\xff\xd9")

                        total_frames += 1
                        frames_in_window += 1

                        if args.save_frame and not saved_once and valid_soi_eoi:
                            os.makedirs(os.path.dirname(os.path.abspath(args.save_frame)), exist_ok=True)
                            with open(args.save_frame, "wb") as f:
                                f.write(jpeg_bytes)
                            saved_once = True
                            print(f"\nsaved jpeg frame -> {args.save_frame} ({w}x{h}, {jpeg_size/1024:.1f} kb, seq={seq})")

                        now = time.perf_counter()
                        if (now - t_last_log) >= 1.0:
                            fps = frames_in_window / (now - t_last_log)
                            frames_in_window = 0
                            t_last_log = now
                            tel = state["telemetry"]
                            sens = state["sensors"]
                            tel_str = format_telemetry_summary(tel, sens) if (tel and sens) else "tel: waiting..."
                            print(
                                f"[cam] {fps:4.1f} fps | {w}x{h} | {jpeg_size/1024:5.1f} kb | "
                                f"seq={seq} | ts={ts:6.2f}s | jpeg_ok={valid_soi_eoi} | {tel_str}"
                            )
                except (ConnectionError, OSError, ValueError) as exc:
                    print(f"tcp camera reconnecting ({exc})...")
                    time.sleep(1.0)
                finally:
                    sock.close()
    except KeyboardInterrupt:
        print("\nstopped by user.")
    finally:
        stop_evt.set()
        tel_thread.join(timeout=1.0)
        print(f"summary: cam_frames={total_frames}, udp_telemetry_packets={state['tel_count']}")


if __name__ == "__main__":
    main()
