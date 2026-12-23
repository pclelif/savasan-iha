#!/usr/bin/env python3
"""
Standalone External AI Loopback Test Client (TCP 5510 / RTP 5600 -> UDP 5512)

Simulates the external AI inference process on the same PC (127.0.0.1) or over LAN:
  1. Reads live raw IMX477 frames from Unreal Engine:
       - --transport tcp (default): TCP 5510 (28-byte 'TJPG' header + raw JPEG)
       - --transport rtp          : RTP/UDP 5600 (H.264 via GStreamer / FFmpeg)
  2. Runs detection with the agreed AI scanning rules:
       - 3x3 center-out Round-Robin with 20% overlap (1 Full + 9 Tiles in SEARCH)
       - Dynamic ROI_ZOOM when tracked target <= 22% of frame
       - FULL frame when tracked target > 22% of frame
  3. Sends normalized [0..1] JSON detection packets to UDP 5512 every frame
     (including detected=false during SEARCH so the sim HUD shows live scan tiles).

Usage (same PC):
  1. Open L_LockOnTest in UE5 -> Play -> TAB -> Detector: EXT AI (UDP 5512)
  2. In a terminal:
       Sim/.venv/bin/python Sim/mock_external_ai_udp5512.py
     or with RTP/UDP 5600 H.264:
       Sim/.venv/bin/python Sim/mock_external_ai_udp5512.py --transport rtp
"""
from __future__ import annotations

import argparse
import json
import os
import socket
import struct
import sys
import time
from typing import Optional

SIM_DIR = os.path.dirname(os.path.abspath(__file__))
if SIM_DIR not in sys.path:
    sys.path.insert(0, SIM_DIR)

from vision_detector import KtrClassicCvDetector, parse_tile_grid

TJPG_HEADER_FMT = "!4sIdHHII"
TJPG_HEADER_SIZE = struct.calcsize(TJPG_HEADER_FMT)


def _recv_exact(sock: socket.socket, n: int) -> Optional[bytes]:
    chunks = []
    got = 0
    while got < n:
        part = sock.recv(n - got)
        if not part:
            return None
        chunks.append(part)
        got += len(part)
    return b"".join(chunks)


def _build_udp5512_payload(det, source_label: str) -> dict:
    return {
        "detector_source": source_label,
        "target_id": det.target_id,
        "detected": bool(det.detected),
        "confidence": round(float(det.confidence), 4),
        "latency_ms": round(float(det.latency_ms), 2),
        "ah_box_uv": [round(float(x), 5) for x in det.ah_box_uv],
        "scan_mode": det.scan_mode,
        "scan_grid": [int(det.scan_grid[0]), int(det.scan_grid[1])],
        "scan_tile_idx": int(det.scan_tile_idx),
        "scan_tile_count": int(det.scan_tile_count),
        "scan_tile_uv": [round(float(x), 4) for x in det.scan_tile_uv],
    }


def run_tcp_loop(args, detector: KtrClassicCvDetector, tx_sock: socket.socket):
    dest = (args.sim_host, args.det_port)
    print(f"[MockAI] Connecting TCP JPEG camera at {args.sim_host}:{args.cam_port} -> sending UDP JSON to {dest[0]}:{dest[1]}")
    frames = 0
    t_stat = time.perf_counter()
    last_det = None

    while True:
        sock = None
        try:
            sock = socket.create_connection((args.sim_host, args.cam_port), timeout=2.0)
            sock.settimeout(2.0)
            print(f"[MockAI] Connected to TCP {args.sim_host}:{args.cam_port}")
            while True:
                hdr = _recv_exact(sock, TJPG_HEADER_SIZE)
                if not hdr:
                    break
                magic, _seq, _ts, _w, _h, jsz, _flags = struct.unpack(TJPG_HEADER_FMT, hdr)
                if magic != b"TJPG" or jsz <= 0 or jsz > 10 * 1024 * 1024:
                    raise ValueError(f"Invalid TJPG header: magic={magic!r}, size={jsz}")
                jpeg_bytes = _recv_exact(sock, jsz)
                if not jpeg_bytes:
                    break

                det = detector.detect_jpeg(jpeg_bytes, desired_target=args.target)
                payload = _build_udp5512_payload(det, args.source_name)
                tx_sock.sendto(json.dumps(payload).encode("utf-8"), dest)
                frames += 1
                last_det = det

                now = time.perf_counter()
                if now - t_stat >= 1.0:
                    fps = frames / (now - t_stat)
                    print(
                        f"[MockAI TCP] {fps:5.1f} FPS | mode={det.scan_mode:8s} | "
                        f"det={int(det.detected)} | tgt={det.target_id} | "
                        f"size={det.bbox_max_pct:4.1f}% | lat={det.latency_ms:4.1f}ms"
                    )
                    frames = 0
                    t_stat = now
        except KeyboardInterrupt:
            raise
        except Exception as exc:
            print(f"[MockAI] TCP waiting/reconnecting ({exc})...")
            time.sleep(0.5)
        finally:
            if sock is not None:
                try:
                    sock.close()
                except Exception:
                    pass


def run_rtp_loop(args, detector: KtrClassicCvDetector, tx_sock: socket.socket):
    import threading
    import numpy as np
    from rtp_camera_receiver import RtpH264Receiver

    dest = (args.sim_host, args.det_port)
    print(f"[MockAI] Listening RTP/UDP H.264 on port {args.rtp_port} -> sending UDP JSON to {dest[0]}:{dest[1]}")
    rx = RtpH264Receiver(
        port=args.rtp_port,
        expected_width=args.width,
        expected_height=args.height,
    )
    stop_evt = threading.Event()
    frames = 0
    t_stat = time.perf_counter()
    try:
        for w, h, bgr_bytes in rx.iter_frames(stop_evt):
            bgr = np.frombuffer(bgr_bytes, dtype=np.uint8).reshape((h, w, 3))
            rgb = bgr[:, :, ::-1]
            det = detector.detect_rgb(rgb, desired_target=args.target)
            payload = _build_udp5512_payload(det, args.source_name)
            tx_sock.sendto(json.dumps(payload).encode("utf-8"), dest)
            frames += 1

            now = time.perf_counter()
            if now - t_stat >= 1.0:
                fps = frames / (now - t_stat)
                print(
                    f"[MockAI RTP] {fps:5.1f} FPS ({w}x{h}) | mode={det.scan_mode:8s} | "
                    f"det={int(det.detected)} | tgt={det.target_id} | "
                    f"size={det.bbox_max_pct:4.1f}% | lat={det.latency_ms:4.1f}ms"
                )
                frames = 0
                t_stat = now
    finally:
        stop_evt.set()


def main():
    p = argparse.ArgumentParser(description="Standalone Mock External AI Client for UDP 5512 Closed-Loop Tests")
    p.add_argument("--transport", choices=("tcp", "rtp"), default="tcp", help="Camera input transport (tcp=5510 JPEG, rtp=5600 H.264)")
    p.add_argument("--sim-host", default="127.0.0.1", help="Unreal / JSBSim host IP (default 127.0.0.1)")
    p.add_argument("--cam-port", type=int, default=5510, help="Unreal TCP JPEG port (default 5510)")
    p.add_argument("--rtp-port", type=int, default=5600, help="Local RTP/UDP H.264 port (default 5600)")
    p.add_argument("--det-port", type=int, default=5512, help="Target UDP detection port (default 5512)")
    p.add_argument("--width", type=int, default=640, help="Expected RTP stream width (default 640)")
    p.add_argument("--height", type=int, default=480, help="Expected RTP stream height (default 480)")
    p.add_argument("--target", default="any", choices=("any", "rival_1", "rival_2"), help="Desired target filter")
    p.add_argument("--tile-grid", default="3x3", help="Search tile grid (off, 2x2, 3x3, 4x3)")
    p.add_argument("--tile-overlap", type=float, default=0.20, help="Tile overlap fraction (default 0.20)")
    p.add_argument("--tiles-per-frame", type=int, default=1, help="Tiles per SEARCH frame (default 1 = 1 Full + 9 Tiles round-robin)")
    p.add_argument("--source-name", default="mock_external_ai", help="detector_source field sent in UDP 5512 JSON")
    args = p.parse_args()

    detector = KtrClassicCvDetector(
        tile_grid=parse_tile_grid(args.tile_grid),
        tile_overlap=args.tile_overlap,
        tiles_per_frame=args.tiles_per_frame,
        center_out=True,
        roi_zoom_max_pct=22.0,
        search_include_full=True,
    )
    tx_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        if args.transport == "rtp":
            run_rtp_loop(args, detector, tx_sock)
        else:
            run_tcp_loop(args, detector, tx_sock)
    except KeyboardInterrupt:
        print("\n[MockAI] Stopped.")
    finally:
        tx_sock.close()


if __name__ == "__main__":
    main()
