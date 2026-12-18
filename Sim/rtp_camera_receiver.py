"""
Talon 1400 — Low-latency H.264 RTP/UDP camera receiver (GStreamer / FFmpeg).

Shared by:
  - Sim/ros2_unreal_bridge_node.py (Ubuntu 24.04 + ROS 2 Jazzy central bridge)
  - Sim/receive_from_unreal.py (CLI diagnostics, frame capture, and telemetry monitor)

Decoder backend priority when decoder="auto":
  1. PyGObject GStreamer (`gi` + `appsink` with drop=true, max-buffers=1, sync=false):
     negotiates resolution dynamically from H.264 SPS/PPS with lowest latency.
  2. `gst-launch-1.0` subprocess (`fdsink fd=1` raw BGR):
     works on Ubuntu with `gstreamer1.0-tools` even if `python3-gi` is absent.
  3. `ffmpeg` subprocess (temp SDP -> raw BGR24):
     cross-platform fallback when GStreamer is not installed.
"""
from __future__ import annotations

import os
import shutil
import struct
import subprocess
import tempfile
import threading
import time
from dataclasses import dataclass
from typing import Iterator, Optional, Tuple


@dataclass
class RtpPacketHeader:
    version: int
    padding: bool
    extension: bool
    csrc_count: int
    marker: bool
    payload_type: int
    seq: int
    timestamp: int
    ssrc: int
    header_len: int
    nal_type: int


def parse_rtp_header(packet: bytes) -> Optional[RtpPacketHeader]:
    """Parse an RFC 3550 RTP header + RFC 6184 H.264 NAL unit type byte."""
    if len(packet) < 12:
        return None
    b0, b1, seq, ts, ssrc = struct.unpack("!BBHII", packet[:12])
    version = (b0 >> 6) & 0x03
    if version != 2:
        return None
    padding = bool((b0 >> 5) & 0x01)
    extension = bool((b0 >> 4) & 0x01)
    csrc_count = b0 & 0x0F
    marker = bool((b1 >> 7) & 0x01)
    payload_type = b1 & 0x7F

    offset = 12 + csrc_count * 4
    if extension:
        if len(packet) < offset + 4:
            return None
        _, ext_words = struct.unpack("!HH", packet[offset : offset + 4])
        offset += 4 + ext_words * 4
    if offset >= len(packet):
        return None

    nal_type = packet[offset] & 0x1F
    return RtpPacketHeader(
        version=version,
        padding=padding,
        extension=extension,
        csrc_count=csrc_count,
        marker=marker,
        payload_type=payload_type,
        seq=seq,
        timestamp=ts,
        ssrc=ssrc,
        header_len=offset,
        nal_type=nal_type,
    )


def build_h264_sdp(port: int = 5600, payload_type: int = 96, bind_ip: str = "0.0.0.0") -> str:
    """Build a minimal RFC 4566 / RFC 6184 SDP description for H.264 RTP/UDP."""
    return (
        "v=0\n"
        "o=- 0 0 IN IP4 127.0.0.1\n"
        "s=Talon 1400 IMX477 H264 RTP Stream\n"
        f"c=IN IP4 {bind_ip}\n"
        "t=0 0\n"
        f"m=video {int(port)} RTP/AVP {int(payload_type)}\n"
        f"a=rtpmap:{int(payload_type)} H264/90000\n"
        f"a=fmtp:{int(payload_type)} packetization-mode=1\n"
    )


def build_gstreamer_pipeline(
    port: int = 5600,
    bind_address: str = "0.0.0.0",
    payload_type: int = 96,
    jitter_ms: int = 15,
    sink: str = "appsink",
    width: int = 0,
    height: int = 0,
) -> str:
    """Construct a low-latency, multi-threaded GStreamer H.264 RTP/UDP receive pipeline."""
    caps = (
        f"application/x-rtp,media=video,clock-rate=90000,"
        f"encoding-name=H264,payload={int(payload_type)}"
    )
    parts = [
        f'udpsrc address={bind_address} port={int(port)} buffer-size=4194304 caps="{caps}"'
    ]
    if jitter_ms > 0:
        # Keep drop-on-latency disabled before H.264 decoding: dropping a single P-frame
        # packet stalls decoding until the next IDR keyframe (~1 s -> 1-3 FPS).
        # Frame dropping happens strictly AFTER decode (leaky queue + appsink drop=true).
        parts.append(f"rtpjitterbuffer latency={int(jitter_ms)}")
    parts.extend([
        "queue max-size-buffers=0 max-size-bytes=0 max-size-time=200000000",
        "rtph264depay",
        "h264parse",
        "avdec_h264 max-threads=0",
        "queue max-size-buffers=1 leaky=downstream",
        "videoconvert n-threads=0",
    ])

    raw_caps = "video/x-raw,format=BGR"
    if width > 0 and height > 0:
        parts.append("videoscale")
        raw_caps += f",width={int(width)},height={int(height)}"
    parts.append(raw_caps)

    if sink == "appsink":
        parts.append("appsink name=sink emit-signals=false sync=false max-buffers=1 drop=true")
    elif sink == "fdsink":
        parts.append("queue max-size-buffers=1 leaky=downstream")
        parts.append("fdsink fd=1 sync=false")
    else:
        parts.append(sink)

    return " ! ".join(parts)


def encode_bgr_to_jpeg(bgr_bytes: bytes, width: int, height: int, quality: int = 85) -> Optional[bytes]:
    """Encode a BGR8 frame buffer into JPEG bytes (uses OpenCV if available, else Pillow)."""
    q = max(10, min(100, int(quality)))
    try:
        import cv2  # type: ignore
        import numpy as np

        frame = np.frombuffer(bgr_bytes, dtype=np.uint8).reshape((height, width, 3))
        ok, buf = cv2.imencode(".jpg", frame, [int(cv2.IMWRITE_JPEG_QUALITY), q])
        if ok:
            return buf.tobytes()
    except Exception:
        pass

    try:
        import io
        from PIL import Image  # type: ignore

        img = Image.frombytes("RGB", (width, height), bgr_bytes, "raw", "BGR")
        out = io.BytesIO()
        img.save(out, format="JPEG", quality=q)
        return out.getvalue()
    except Exception:
        return None


def _has_gi_gstreamer() -> bool:
    try:
        import gi  # type: ignore

        gi.require_version("Gst", "1.0")
        from gi.repository import Gst  # noqa: F401
        return True
    except Exception:
        return False


def _read_exact_fd(stream, size: int, stop_evt: threading.Event) -> Optional[bytes]:
    buf = bytearray(size)
    view = memoryview(buf)
    got = 0
    while got < size:
        if stop_evt.is_set():
            return None
        chunk = stream.read(size - got)
        if not chunk:
            return None
        n = len(chunk)
        view[got : got + n] = chunk
        got += n
    return bytes(buf)


class RtpH264Receiver:
    """
    Receives RFC 6184 H.264 RTP/UDP packets and yields decoded BGR8 frames:
      (width: int, height: int, bgr_bytes: bytes)
    """

    def __init__(
        self,
        port: int = 5600,
        bind_address: str = "0.0.0.0",
        payload_type: int = 96,
        jitter_ms: int = 15,
        decoder: str = "auto",
        expected_width: int = 640,
        expected_height: int = 480,
        logger=None,
    ):
        self.port = int(port)
        self.bind_address = bind_address
        self.payload_type = int(payload_type)
        self.jitter_ms = int(jitter_ms)
        self.decoder = (decoder or "auto").strip().lower()
        self.expected_width = int(expected_width)
        self.expected_height = int(expected_height)
        self._logger = logger
        self.active_backend: str = ""

    def _log(self, level: str, msg: str) -> None:
        if self._logger is not None:
            fn = getattr(self._logger, level, None)
            if callable(fn):
                fn(msg)
                return
        print(f"[rtp_receiver:{level}] {msg}")

    def resolve_backend(self) -> str:
        if self.decoder in ("gi", "gst", "gstreamer"):
            if _has_gi_gstreamer():
                return "gi"
            if shutil.which("gst-launch-1.0"):
                return "gst-cli"
            raise RuntimeError(
                "GStreamer requested but neither python3-gi Gst nor gst-launch-1.0 was found. "
                "Install on Ubuntu: sudo apt install python3-gi gstreamer1.0-tools "
                "gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-libav"
            )
        if self.decoder == "gst-cli":
            if shutil.which("gst-launch-1.0"):
                return "gst-cli"
            raise RuntimeError("gst-launch-1.0 not found in PATH")
        if self.decoder == "ffmpeg":
            if shutil.which("ffmpeg"):
                return "ffmpeg"
            raise RuntimeError("ffmpeg not found in PATH")

        # auto priority: PyGObject GStreamer -> gst-launch-1.0 -> ffmpeg
        if _has_gi_gstreamer():
            return "gi"
        if shutil.which("gst-launch-1.0"):
            return "gst-cli"
        if shutil.which("ffmpeg"):
            return "ffmpeg"
        raise RuntimeError(
            "No RTP H.264 decoder backend found (tried python3-gi GStreamer, gst-launch-1.0, ffmpeg). "
            "On Ubuntu 24.04 install: sudo apt install python3-gi gstreamer1.0-tools "
            "gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-libav"
        )

    def iter_frames(self, stop_evt: threading.Event) -> Iterator[Tuple[int, int, bytes]]:
        backend = self.resolve_backend()
        self.active_backend = backend
        if backend == "gi":
            yield from self._iter_gi_gstreamer(stop_evt)
        elif backend == "gst-cli":
            yield from self._iter_gst_cli(stop_evt)
        elif backend == "ffmpeg":
            yield from self._iter_ffmpeg_cli(stop_evt)
        else:
            raise RuntimeError(f"Unsupported decoder backend: {backend}")

    def _iter_gi_gstreamer(self, stop_evt: threading.Event) -> Iterator[Tuple[int, int, bytes]]:
        import gi  # type: ignore

        gi.require_version("Gst", "1.0")
        from gi.repository import Gst  # type: ignore

        Gst.init(None)
        pipeline_str = build_gstreamer_pipeline(
            port=self.port,
            bind_address=self.bind_address,
            payload_type=self.payload_type,
            jitter_ms=self.jitter_ms,
            sink="appsink",
        )
        self._log("info", f"Starting GStreamer (gi) RTP H.264 pipeline: {pipeline_str}")
        pipeline = Gst.parse_launch(pipeline_str)
        appsink = pipeline.get_by_name("sink")
        if appsink is None:
            raise RuntimeError("Failed to locate GStreamer appsink element 'sink'")

        bus = pipeline.get_bus()
        ret = pipeline.set_state(Gst.State.PLAYING)
        if ret == Gst.StateChangeReturn.FAILURE:
            pipeline.set_state(Gst.State.NULL)
            raise RuntimeError("GStreamer pipeline failed to enter PLAYING state")

        try:
            while not stop_evt.is_set():
                # Pull latest frame with 250 ms timeout so stop_evt is checked promptly
                sample = appsink.emit("try-pull-sample", 250 * Gst.MSECOND)
                if sample is None:
                    if bus is not None:
                        msg = bus.pop_filtered(Gst.MessageType.ERROR | Gst.MessageType.EOS)
                        if msg is not None:
                            if msg.type == Gst.MessageType.ERROR:
                                err, dbg = msg.parse_error()
                                raise RuntimeError(f"GStreamer error: {err} ({dbg})")
                            break
                    continue

                caps = sample.get_caps()
                struct_caps = caps.get_structure(0)
                w = int(struct_caps.get_value("width"))
                h = int(struct_caps.get_value("height"))
                buf = sample.get_buffer()
                ok, map_info = buf.map(Gst.MapFlags.READ)
                if not ok:
                    continue
                try:
                    raw = bytes(map_info.data)
                finally:
                    buf.unmap(map_info)

                expected_len = w * h * 3
                if len(raw) == expected_len:
                    yield (w, h, raw)
                elif len(raw) > expected_len:
                    yield (w, h, raw[:expected_len])
        finally:
            pipeline.set_state(Gst.State.NULL)

    def _iter_gst_cli(self, stop_evt: threading.Event) -> Iterator[Tuple[int, int, bytes]]:
        w = self.expected_width
        h = self.expected_height
        frame_bytes = w * h * 3
        pipeline_str = build_gstreamer_pipeline(
            port=self.port,
            bind_address=self.bind_address,
            payload_type=self.payload_type,
            jitter_ms=self.jitter_ms,
            sink="fdsink",
            width=w,
            height=h,
        )
        cmd = ["gst-launch-1.0", "-q"] + _split_gst_args(pipeline_str)
        self._log("info", f"Starting gst-launch-1.0 RTP H.264 pipeline ({w}x{h} BGR8, port={self.port})")
        proc = subprocess.Popen(
            cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            bufsize=frame_bytes * 2,
        )
        try:
            assert proc.stdout is not None
            while not stop_evt.is_set():
                frame = _read_exact_fd(proc.stdout, frame_bytes, stop_evt)
                if frame is None:
                    break
                yield (w, h, frame)
        finally:
            _terminate_proc(proc)

    def _iter_ffmpeg_cli(self, stop_evt: threading.Event) -> Iterator[Tuple[int, int, bytes]]:
        w = self.expected_width
        h = self.expected_height
        frame_bytes = w * h * 3
        sdp_text = build_h264_sdp(port=self.port, payload_type=self.payload_type, bind_ip=self.bind_address)
        fd, sdp_path = tempfile.mkstemp(prefix="talon_rtp_", suffix=".sdp")
        try:
            with os.fdopen(fd, "w", encoding="utf-8") as f:
                f.write(sdp_text)
            cmd = [
                "ffmpeg",
                "-hide_banner",
                "-loglevel", "warning",
                "-nostats",
                "-protocol_whitelist", "file,udp,rtp",
                "-fflags", "nobuffer",
                "-flags", "low_delay",
                "-reorder_queue_size", "8",
                "-i", sdp_path,
                "-vf", f"scale={w}:{h}",
                "-f", "rawvideo",
                "-pix_fmt", "bgr24",
                "pipe:1",
            ]
            self._log("info", f"Starting ffmpeg RTP H.264 receiver ({w}x{h} BGR8, port={self.port})")
            proc = subprocess.Popen(
                cmd,
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                bufsize=frame_bytes * 2,
            )
            try:
                assert proc.stdout is not None
                while not stop_evt.is_set():
                    frame = _read_exact_fd(proc.stdout, frame_bytes, stop_evt)
                    if frame is None:
                        break
                    yield (w, h, frame)
            finally:
                _terminate_proc(proc)
        finally:
            try:
                os.unlink(sdp_path)
            except OSError:
                pass


def _split_gst_args(pipeline_str: str) -> list[str]:
    import shlex

    return shlex.split(pipeline_str)


def _terminate_proc(proc: subprocess.Popen) -> None:
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=2.0)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=1.0)
    for stream in (proc.stdout, proc.stderr):
        if stream is not None:
            try:
                stream.close()
            except Exception:
                pass
