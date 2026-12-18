"""
Automated verification test for Talon 1400 H.264 RTP/UDP camera pipeline:
  - RFC 3550 / RFC 6184 RTP packet parsing (SPS/PPS/IDR/FU-A, marker bit, extensions)
  - SDP generation and Sim/talon_h264_rtp.sdp validation
  - GStreamer low-latency pipeline construction (appsink & fdsink)
  - Live loopback UDP RTP packet reception & sequence tracking
  - Syntax & module verification of ros2_unreal_bridge_node.py and receive_from_unreal.py
  - Optional end-to-end FFmpeg -> RTP/UDP -> RtpH264Receiver decode test when tools are installed
"""
import ast
import os
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time

SIM_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, SIM_DIR)

from receive_from_unreal import _run_rtp_packet_inspector
from rtp_camera_receiver import (
    RtpH264Receiver,
    build_gstreamer_pipeline,
    build_h264_sdp,
    parse_rtp_header,
)


def make_rtp_packet(seq: int, timestamp: int, payload: bytes, pt: int = 96, marker: bool = False, ssrc: int = 0x1400ABCD) -> bytes:
    b0 = 0x80  # V=2, P=0, X=0, CC=0
    b1 = (0x80 if marker else 0x00) | (pt & 0x7F)
    hdr = struct.pack("!BBHII", b0, b1, seq & 0xFFFF, timestamp & 0xFFFFFFFF, ssrc & 0xFFFFFFFF)
    return hdr + payload


def test_rtp_header_parser():
    # SPS NAL (type 7)
    pkt_sps = make_rtp_packet(seq=100, timestamp=90000, payload=bytes([0x67, 0x42, 0xE0, 0x1F]), pt=96, marker=False)
    h = parse_rtp_header(pkt_sps)
    assert h is not None and h.version == 2 and h.payload_type == 96
    assert h.seq == 100 and h.timestamp == 90000 and not h.marker and h.nal_type == 7

    # FU-A NAL (type 28) with marker bit (end of frame)
    pkt_fua = make_rtp_packet(seq=101, timestamp=90000, payload=bytes([0x7C, 0x45, 0xAA, 0xBB]), pt=96, marker=True)
    h2 = parse_rtp_header(pkt_fua)
    assert h2 is not None and h2.marker and h2.nal_type == 28 and h2.seq == 101

    # RTP header with extension (X=1, 1 word = 4 bytes)
    b0 = 0x90  # V=2, X=1
    b1 = 96
    ext_hdr = struct.pack("!BBHIIHH", b0, b1, 200, 180000, 0x11223344, 0xBEDE, 1) + b"\x00\x00\x00\x00" + bytes([0x65, 0x88])
    h3 = parse_rtp_header(ext_hdr)
    assert h3 is not None and h3.extension and h3.nal_type == 5 and h3.header_len == 20

    # Invalid / truncated packets
    assert parse_rtp_header(b"\x80\x60\x00") is None
    assert parse_rtp_header(bytes([0x40] + [0] * 15)) is None  # wrong version (V=1)
    print("[PASS] RFC 3550 / RFC 6184 RTP header parsing")


def test_sdp_and_gstreamer_pipeline():
    sdp = build_h264_sdp(port=5600, payload_type=96, bind_ip="0.0.0.0")
    assert "m=video 5600 RTP/AVP 96" in sdp
    assert "a=rtpmap:96 H264/90000" in sdp
    assert "packetization-mode=1" in sdp

    sdp_file = os.path.join(SIM_DIR, "talon_h264_rtp.sdp")
    assert os.path.isfile(sdp_file), f"Missing {sdp_file}"
    with open(sdp_file, "r", encoding="utf-8") as f:
        disk_sdp = f.read()
    assert "m=video 5600 RTP/AVP 96" in disk_sdp and "H264/90000" in disk_sdp

    p_app = build_gstreamer_pipeline(port=5600, bind_address="0.0.0.0", payload_type=96, jitter_ms=15, sink="appsink")
    assert "udpsrc address=0.0.0.0 port=5600" in p_app
    assert "rtpjitterbuffer latency=15" in p_app
    assert "drop-on-latency=true" not in p_app, "Pre-decode drop-on-latency corrupts H.264 P-frames"
    assert "rtph264depay" in p_app and "avdec_h264 max-threads=0" in p_app
    assert "queue max-size-buffers=1 leaky=downstream" in p_app
    assert "videoconvert n-threads=0" in p_app
    assert "appsink name=sink emit-signals=false sync=false max-buffers=1 drop=true" in p_app

    p_fd = build_gstreamer_pipeline(port=5600, sink="fdsink", width=640, height=480)
    assert "videoscale" in p_fd and "width=640,height=480" in p_fd and "fdsink fd=1" in p_fd
    assert p_fd.count("leaky=downstream") >= 2
    print("[PASS] SDP description & multi-threaded low-latency GStreamer pipeline generation")


def test_loopback_rtp_udp_inspector():
    # Pick a free UDP port on loopback
    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    probe.bind(("127.0.0.1", 0))
    port = probe.getsockname()[1]
    probe.close()

    stop_evt = threading.Event()
    state = {"telemetry": None, "sensors": None, "tel_count": 0}
    result = {"frames": 0}

    def run_rx():
        result["frames"] = _run_rtp_packet_inspector("127.0.0.1", port, state, stop_evt, duration=0.8)

    rx_thread = threading.Thread(target=run_rx, daemon=True)
    rx_thread.start()
    time.sleep(0.1)

    tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    seq = 1
    ts = 0
    for _ in range(10):
        # 2 packets per frame (FU-A start + FU-A end with marker=True)
        tx.sendto(make_rtp_packet(seq, ts, bytes([0x7C, 0x85]) + b"\x11" * 200, pt=96, marker=False), ("127.0.0.1", port))
        seq += 1
        tx.sendto(make_rtp_packet(seq, ts, bytes([0x7C, 0x45]) + b"\x22" * 200, pt=96, marker=True), ("127.0.0.1", port))
        seq += 1
        ts += 3600  # 90000 / 25 FPS
        time.sleep(0.02)
    tx.close()

    rx_thread.join(timeout=2.5)
    stop_evt.set()
    assert result["frames"] == 10, f"Expected 10 RTP frames over loopback UDP, got {result['frames']}"
    print(f"[PASS] Live loopback UDP RTP stream ({result['frames']}/10 frames, port={port})")


def test_python_bridge_syntax_and_exports():
    for fname in ("ros2_unreal_bridge_node.py", "receive_from_unreal.py", "rtp_camera_receiver.py"):
        fpath = os.path.join(SIM_DIR, fname)
        with open(fpath, "r", encoding="utf-8") as f:
            src = f.read()
        tree = ast.parse(src, filename=fname)
        assert tree is not None
    with open(os.path.join(SIM_DIR, "ros2_unreal_bridge_node.py"), "r", encoding="utf-8") as f:
        bridge_src = f.read()
    assert 'declare_parameter("camera_transport", "rtp_h264")' in bridge_src
    assert 'declare_parameter("rtp_port", 5600)' in bridge_src
    assert 'declare_parameter("rtp_width", 640)' in bridge_src
    assert 'declare_parameter("rtp_height", 480)' in bridge_src
    assert '"/camera/image_raw"' in bridge_src
    assert '"/camera/image_raw/compressed"' in bridge_src
    assert "_compressed_loop" in bridge_src, "JPEG compression should run in async latest-frame worker thread"
    assert "[cam-stats]" in bridge_src, "Periodic camera performance stats log should be present"
    assert "list(jpeg_bytes)" not in bridge_src, "Old slow list(jpeg_bytes) conversion should be removed"
    print("[PASS] ROS 2 bridge & receiver syntax and topic contract checks")


def test_optional_live_h264_rtp_encode_decode():
    if not shutil.which("ffmpeg"):
        print("[SKIP] Optional end-to-end FFmpeg H.264 RTP encode/decode (ffmpeg not installed on this host)")
        return

    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    probe.bind(("127.0.0.1", 0))
    port = probe.getsockname()[1]
    probe.close()

    stop_evt = threading.Event()
    rx = RtpH264Receiver(
        port=port,
        bind_address="127.0.0.1",
        payload_type=96,
        jitter_ms=10,
        decoder="auto",
        expected_width=320,
        expected_height=240,
    )
    got_frames = []

    def rx_worker():
        try:
            for w, h, bgr in rx.iter_frames(stop_evt):
                got_frames.append((w, h, len(bgr)))
                if len(got_frames) >= 5:
                    stop_evt.set()
                    break
        except Exception:
            pass

    t = threading.Thread(target=rx_worker, daemon=True)
    t.start()
    time.sleep(0.3)

    tx_cmd = [
        "ffmpeg", "-hide_banner", "-loglevel", "error",
        "-f", "lavfi", "-i", "testsrc2=size=320x240:rate=25:duration=2",
        "-c:v", "libx264", "-preset", "ultrafast", "-tune", "zerolatency",
        "-profile:v", "baseline", "-pix_fmt", "yuv420p", "-bf", "0", "-g", "10",
        "-x264-params", "repeat-headers=1",
        "-payload_type", "96", "-flush_packets", "1",
        "-f", "rtp", f"rtp://127.0.0.1:{port}?pkt_size=1200",
    ]
    subprocess.run(tx_cmd, check=True, timeout=10)
    t.join(timeout=3.0)
    stop_evt.set()
    assert len(got_frames) >= 3, f"Expected >=3 decoded H.264 RTP frames, got {len(got_frames)}"
    w, h, nbytes = got_frames[0]
    assert nbytes == w * h * 3
    print(f"[PASS] End-to-end FFmpeg -> H.264 RTP/UDP -> {rx.active_backend} decode ({len(got_frames)} frames @ {w}x{h})")


if __name__ == "__main__":
    test_rtp_header_parser()
    test_sdp_and_gstreamer_pipeline()
    test_loopback_rtp_udp_inspector()
    test_python_bridge_syntax_and_exports()
    test_optional_live_h264_rtp_encode_decode()
    print("\nALL RTP/UDP H.264 CAMERA PIPELINE TESTS PASSED.")
