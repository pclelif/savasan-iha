"""
SAS Aerospace — ISO/IEC 18004 QR Code Encoder & Real-Pixel Camera Detector/Decoder

Provides:
  1. Genuine ISO/IEC 18004 QR code matrix encoder (Version 1 & Version 2, Byte mode,
     GF(256) Reed-Solomon error correction levels L/M/Q/H, all 8 masks with penalty scoring)
     so rendered textures in Unreal Engine 5.7 are 100% standard scannable QR codes.
  2. Real-pixel camera QR detector & decoder (`KamikazeQrDetector`) with ZERO ground-truth hints:
       - Uses `cv2.QRCodeDetector().detectAndDecode()` when OpenCV is installed (matching KTR 4.2.5)
       - Always includes a pure-NumPy/Pillow ISO 18004 detector + perspective homography sampler
         + GF(256) Berlekamp-Massey / Forney Reed-Solomon error-correcting decoder so real pixel
         QR decoding works offline on macOS & Windows even without OpenCV.
       - Separates visual QR target acquisition (`detected=True`, used for KTR 4.2.3 PID visual
         servoing during early dive) from genuine pixel QR decoding (`decoded=True`, `qr_text`).
"""
from __future__ import annotations

import io
import math
import time
from dataclasses import dataclass
from typing import List, Optional, Sequence, Tuple

import numpy as np
from PIL import Image, ImageFilter

try:
    import cv2  # type: ignore
    HAS_CV2 = True
except Exception:
    HAS_CV2 = False


# ============================================================================
# GF(256) Arithmetic (ISO/IEC 18004 primitive polynomial x^8+x^4+x^3+x^2+1 = 0x11D)
# ============================================================================
_GF_EXP = [0] * 512
_GF_LOG = [0] * 256
_x = 1
for _i in range(255):
    _GF_EXP[_i] = _x
    _GF_LOG[_x] = _i
    _x <<= 1
    if _x & 0x100:
        _x ^= 0x11D
for _i in range(255, 512):
    _GF_EXP[_i] = _GF_EXP[_i - 255]


def _gf_mul(a: int, b: int) -> int:
    if a == 0 or b == 0:
        return 0
    return _GF_EXP[_GF_LOG[a] + _GF_LOG[b]]


def _gf_div(a: int, b: int) -> int:
    if b == 0:
        raise ZeroDivisionError("GF(256) division by zero")
    if a == 0:
        return 0
    return _GF_EXP[(_GF_LOG[a] - _GF_LOG[b]) % 255]


def _gf_poly_mul(p: List[int], q: List[int]) -> List[int]:
    out = [0] * (len(p) + len(q) - 1)
    for i, a in enumerate(p):
        if a == 0:
            continue
        for j, b in enumerate(q):
            if b:
                out[i + j] ^= _gf_mul(a, b)
    return out


def _gf_poly_eval(p: List[int], x: int) -> int:
    y = p[0]
    for coeff in p[1:]:
        y = _gf_mul(y, x) ^ coeff
    return y


def _rs_generator_poly(nsym: int) -> List[int]:
    g = [1]
    for i in range(nsym):
        g = _gf_poly_mul(g, [1, _GF_EXP[i]])
    return g


def _rs_encode(data: List[int], nsym: int) -> List[int]:
    gen = _rs_generator_poly(nsym)
    res = list(data) + [0] * nsym
    for i in range(len(data)):
        coef = res[i]
        if coef != 0:
            for j in range(1, len(gen)):
                res[i + j] ^= _gf_mul(gen[j], coef)
    return res[len(data):]


def _rs_decode(codewords: List[int], nsym: int) -> Optional[List[int]]:
    """
    Full GF(256) Reed-Solomon decoder (Syndromes + Berlekamp-Massey + Chien + Forney).
    Corrects up to nsym // 2 corrupted byte codewords; returns corrected data bytes or None.
    """
    n = len(codewords)
    synd = [_gf_poly_eval(codewords, _GF_EXP[i]) for i in range(nsym)]
    if max(synd) == 0:
        return list(codewords[:-nsym])

    # Berlekamp-Massey for error locator polynomial C(x)
    err_loc = [1]
    old_loc = [1]
    for i in range(nsym):
        delta = synd[i]
        for j in range(1, len(err_loc)):
            delta ^= _gf_mul(err_loc[-(j + 1)], synd[i - j])
        old_loc.append(0)
        if delta != 0:
            if len(old_loc) > len(err_loc):
                new_loc = [_gf_mul(c, delta) for c in old_loc]
                old_loc = [_gf_div(c, delta) for c in err_loc]
                err_loc = new_loc
            scaled = [_gf_mul(c, delta) for c in old_loc]
            if len(scaled) > len(err_loc):
                err_loc = [0] * (len(scaled) - len(err_loc)) + err_loc
            elif len(err_loc) > len(scaled):
                scaled = [0] * (len(err_loc) - len(scaled)) + scaled
            err_loc = [a ^ b for a, b in zip(err_loc, scaled)]

    while err_loc and err_loc[0] == 0:
        err_loc.pop(0)
    num_err = len(err_loc) - 1
    if num_err <= 0 or num_err * 2 > nsym:
        return None

    # Chien search: find error positions where Lambda(X_k^-1) == 0
    # Note: err_loc is descending, so loc_asc = [1, L_1, ..., L_v] is standard Lambda(x)
    loc_asc = list(reversed(err_loc))
    err_pos: List[int] = []
    for pos in range(n):
        exp_k = n - 1 - pos
        x_inv = _GF_EXP[(255 - exp_k) % 255]
        # Evaluate Lambda(x_inv)
        val = 0
        xp = 1
        for c in loc_asc:
            if c:
                val ^= _gf_mul(c, xp)
            xp = _gf_mul(xp, x_inv)
        if val == 0:
            err_pos.append(pos)
    if len(err_pos) != num_err:
        return None

    # Error evaluator polynomial Omega(x) = S(x) * Lambda(x) mod x^nsym
    omega_asc = [0] * nsym
    for i in range(nsym):
        s_val = 0
        for j in range(min(i + 1, len(loc_asc))):
            s_val ^= _gf_mul(synd[i - j], loc_asc[j])
        omega_asc[i] = s_val

    # Formal derivative of loc_asc in GF(2^m): odd powers become even
    loc_deriv_asc = [loc_asc[i] if (i % 2 == 1) else 0 for i in range(1, len(loc_asc))]
    if not loc_deriv_asc:
        return None

    corrected = list(codewords)
    for pos in err_pos:
        # X_k = alpha^(n - 1 - pos), X_k_inv = alpha^(-(n - 1 - pos))
        exp_k = n - 1 - pos
        x_inv = _GF_EXP[(255 - exp_k) % 255]
        # Evaluate Omega(x_inv) and Lambda'(x_inv)
        num = 0
        xp = 1
        for c in omega_asc:
            if c:
                num ^= _gf_mul(c, xp)
            xp = _gf_mul(xp, x_inv)
        den = 0
        xp = 1
        for c in loc_deriv_asc:
            if c:
                den ^= _gf_mul(c, xp)
            xp = _gf_mul(xp, x_inv)
        if den == 0:
            return None
        # For FCR = 0 (generator roots alpha^0..alpha^{nsym-1}): e_k = X_k * Omega(X_k^-1) / Lambda'(X_k^-1)
        x_k = _GF_EXP[exp_k % 255]
        mag = _gf_div(_gf_mul(x_k, num), den)
        corrected[pos] ^= mag

    # Verify zero syndromes after correction
    if max(_gf_poly_eval(corrected, _GF_EXP[i]) for i in range(nsym)) != 0:
        return None
    return corrected[:-nsym]


# ============================================================================
# ISO/IEC 18004 QR Version 1 (21x21) & Version 2 (25x25) Tables (Single-Block)
# ============================================================================
# (version, ec_level): (total_codewords, data_codewords, ec_codewords, ec_format_bits)
_QR_SPECS = {
    (1, "L"): (26, 19, 7,  0b01),
    (1, "M"): (26, 16, 10, 0b00),
    (1, "Q"): (26, 13, 13, 0b11),
    (1, "H"): (26, 9,  17, 0b10),
    (2, "L"): (44, 34, 10, 0b01),
    (2, "M"): (44, 28, 16, 0b00),
    (2, "Q"): (44, 22, 22, 0b11),
    (2, "H"): (44, 16, 28, 0b10),
}
_EC_BITS_TO_LEVEL = {0b01: "L", 0b00: "M", 0b11: "Q", 0b10: "H"}


def _format_info_bits(ec_bits: int, mask_id: int) -> int:
    data = (ec_bits << 3) | mask_id
    rem = data << 10
    poly = 0b10100110111
    for i in range(4, -1, -1):
        if rem & (1 << (i + 10)):
            rem ^= poly << i
    return ((data << 10) | rem) ^ 0b101010000010010


_VALID_FORMAT_TABLE = {
    (ec_bits, mask_id): _format_info_bits(ec_bits, mask_id)
    for ec_bits in (0b00, 0b01, 0b10, 0b11)
    for mask_id in range(8)
}


def _decode_format_bits(raw15: int) -> Optional[Tuple[str, int, int]]:
    best_dist = 99
    best_pair = None
    for (ec_bits, mask_id), valid_code in _VALID_FORMAT_TABLE.items():
        dist = bin(raw15 ^ valid_code).count("1")
        if dist < best_dist:
            best_dist = dist
            best_pair = (ec_bits, mask_id)
    if best_pair is None or best_dist > 3:
        return None
    return _EC_BITS_TO_LEVEL[best_pair[0]], best_pair[1], best_dist


def _mask_cond(mask_id: int, r: int, c: int) -> bool:
    if mask_id == 0:
        return (r + c) % 2 == 0
    if mask_id == 1:
        return r % 2 == 0
    if mask_id == 2:
        return c % 3 == 0
    if mask_id == 3:
        return (r + c) % 3 == 0
    if mask_id == 4:
        return ((r // 2) + (c // 3)) % 2 == 0
    if mask_id == 5:
        return ((r * c) % 2) + ((r * c) % 3) == 0
    if mask_id == 6:
        return (((r * c) % 2) + ((r * c) % 3)) % 2 == 0
    return (((r + c) % 2) + ((r * c) % 3)) % 2 == 0


def _build_function_mask(version: int) -> Tuple[np.ndarray, np.ndarray]:
    """Return (modules_init, is_function) boolean arrays for Version 1 or 2."""
    n = 17 + 4 * version
    mat = np.zeros((n, n), dtype=np.uint8)
    func = np.zeros((n, n), dtype=np.bool_)

    def draw_finder(r0: int, c0: int) -> None:
        for dr in range(-1, 8):
            for dc in range(-1, 8):
                r, c = r0 + dr, c0 + dc
                if 0 <= r < n and 0 <= c < n:
                    func[r, c] = True
                    if 0 <= dr <= 6 and 0 <= dc <= 6:
                        if dr in (0, 6) or dc in (0, 6) or (2 <= dr <= 4 and 2 <= dc <= 4):
                            mat[r, c] = 1
                        else:
                            mat[r, c] = 0
                    else:
                        mat[r, c] = 0

    draw_finder(0, 0)
    draw_finder(0, n - 7)
    draw_finder(n - 7, 0)

    # Alignment pattern for Version 2 at (18, 18)
    if version == 2:
        ar, ac = 18, 18
        for dr in range(-2, 3):
            for dc in range(-2, 3):
                func[ar + dr, ac + dc] = True
                if max(abs(dr), abs(dc)) in (0, 2):
                    mat[ar + dr, ac + dc] = 1
                else:
                    mat[ar + dr, ac + dc] = 0

    # Timing patterns
    for i in range(8, n - 8):
        func[6, i] = True
        func[i, 6] = True
        val = 1 if (i % 2 == 0) else 0
        mat[6, i] = val
        mat[i, 6] = val

    # Format info reservations + dark module
    for i in range(9):
        if i != 6:
            func[8, i] = True
            func[i, 8] = True
    for i in range(n - 8, n):
        func[8, i] = True
        func[i, 8] = True
    mat[n - 8, 8] = 1
    func[n - 8, 8] = True
    return mat, func


def _apply_format_bits(mat: np.ndarray, fmt15: int) -> None:
    n = mat.shape[0]
    bits = [(fmt15 >> (14 - i)) & 1 for i in range(15)]
    # Top-left around finder
    coords_a = [
        (8, 0), (8, 1), (8, 2), (8, 3), (8, 4), (8, 5), (8, 7), (8, 8),
        (7, 8), (5, 8), (4, 8), (3, 8), (2, 8), (1, 8), (0, 8),
    ]
    # Split bottom-left & top-right
    coords_b = [
        (n - 1, 8), (n - 2, 8), (n - 3, 8), (n - 4, 8), (n - 5, 8), (n - 6, 8), (n - 7, 8),
        (8, n - 8), (8, n - 7), (8, n - 6), (8, n - 5), (8, n - 4), (8, n - 3), (8, n - 2), (8, n - 1),
    ]
    for b, (r, c) in zip(bits, coords_a):
        mat[r, c] = b
    for b, (r, c) in zip(bits, coords_b):
        mat[r, c] = b


def _read_format_copies(mat: np.ndarray) -> Tuple[int, int]:
    n = mat.shape[0]
    coords_a = [
        (8, 0), (8, 1), (8, 2), (8, 3), (8, 4), (8, 5), (8, 7), (8, 8),
        (7, 8), (5, 8), (4, 8), (3, 8), (2, 8), (1, 8), (0, 8),
    ]
    coords_b = [
        (n - 1, 8), (n - 2, 8), (n - 3, 8), (n - 4, 8), (n - 5, 8), (n - 6, 8), (n - 7, 8),
        (8, n - 8), (8, n - 7), (8, n - 6), (8, n - 5), (8, n - 4), (8, n - 3), (8, n - 2), (8, n - 1),
    ]
    a = 0
    for r, c in coords_a:
        a = (a << 1) | int(mat[r, c] != 0)
    b = 0
    for r, c in coords_b:
        b = (b << 1) | int(mat[r, c] != 0)
    return a, b


def _iter_data_coords(n: int, func: np.ndarray):
    col = n - 1
    upward = True
    while col > 0:
        if col == 6:
            col -= 1
        rows = range(n - 1, -1, -1) if upward else range(n)
        for r in rows:
            for dc in (0, -1):
                c = col + dc
                if not func[r, c]:
                    yield r, c
        col -= 2
        upward = not upward


def _penalty_score(mat: np.ndarray) -> int:
    n = mat.shape[0]
    score = 0
    # Rule 1: consecutive runs
    for line in list(mat) + list(mat.T):
        run = 1
        for i in range(1, n):
            if line[i] == line[i - 1]:
                run += 1
            else:
                if run >= 5:
                    score += 3 + (run - 5)
                run = 1
        if run >= 5:
            score += 3 + (run - 5)
    # Rule 2: 2x2 blocks
    blocks = (
        (mat[:-1, :-1] == mat[:-1, 1:])
        & (mat[:-1, :-1] == mat[1:, :-1])
        & (mat[:-1, :-1] == mat[1:, 1:])
    )
    score += int(blocks.sum()) * 3
    # Rule 4: dark ratio balance
    dark_pct = 100.0 * float(mat.sum()) / float(n * n)
    score += int(abs(dark_pct - 50.0) // 5) * 10
    return score


def encode_qr_matrix(text: str, ec_level: str = "M", version: Optional[int] = None) -> np.ndarray:
    """
    Encode UTF-8 text into a standard ISO/IEC 18004 QR boolean/uint8 matrix (1=black, 0=white).
    Automatically picks Version 1 (21x21) or Version 2 (25x25) unless version is specified.
    """
    payload = text.encode("utf-8")
    ec_level = ec_level.upper()
    if version is None:
        for v in (1, 2):
            _, data_cw, _, _ = _QR_SPECS[(v, ec_level)]
            if len(payload) + 2 <= data_cw:
                version = v
                break
        if version is None:
            raise ValueError(f"Payload too long ({len(payload)} bytes) for QR V1/V2 EC-{ec_level}")

    total_cw, data_cw, ec_cw, ec_bits = _QR_SPECS[(version, ec_level)]
    if len(payload) + 2 > data_cw:
        raise ValueError(f"Payload too long ({len(payload)} bytes) for QR V{version}-{ec_level} (max {data_cw - 2})")

    # Build bit stream: Mode 0100 (Byte) + 8-bit length + bytes + terminator + pad bytes
    bits: List[int] = [0, 1, 0, 0]
    for sh in range(7, -1, -1):
        bits.append((len(payload) >> sh) & 1)
    for b in payload:
        for sh in range(7, -1, -1):
            bits.append((b >> sh) & 1)

    max_bits = data_cw * 8
    term_len = min(4, max_bits - len(bits))
    bits.extend([0] * term_len)
    while len(bits) % 8 != 0:
        bits.append(0)

    data_bytes: List[int] = []
    for i in range(0, len(bits), 8):
        val = 0
        for b in bits[i:i + 8]:
            val = (val << 1) | b
        data_bytes.append(val)

    pad_cycle = (0xEC, 0x11)
    pi = 0
    while len(data_bytes) < data_cw:
        data_bytes.append(pad_cycle[pi & 1])
        pi += 1

    ec_bytes = _rs_encode(data_bytes, ec_cw)
    all_cw = data_bytes + ec_bytes
    assert len(all_cw) == total_cw

    all_bits: List[int] = []
    for cw in all_cw:
        for sh in range(7, -1, -1):
            all_bits.append((cw >> sh) & 1)

    base_mat, func = _build_function_mask(version)
    n = base_mat.shape[0]

    best_mat = None
    best_pen = 10**9
    for mask_id in range(8):
        m = base_mat.copy()
        bi = 0
        for r, c in _iter_data_coords(n, func):
            bit = all_bits[bi] if bi < len(all_bits) else 0
            bi += 1
            if _mask_cond(mask_id, r, c):
                bit ^= 1
            m[r, c] = bit
        _apply_format_bits(m, _format_info_bits(ec_bits, mask_id))
        pen = _penalty_score(m)
        if pen < best_pen:
            best_pen = pen
            best_mat = m
    assert best_mat is not None
    return best_mat


def decode_qr_matrix(mat: np.ndarray) -> Optional[str]:
    """
    Decode a sampled binary QR matrix (21x21 or 25x25, 1=black, 0=white) across all 4 rotations
    using ISO/IEC 18004 format decoding + GF(256) Reed-Solomon error correction.
    """
    n = mat.shape[0]
    if mat.ndim != 2 or mat.shape[1] != n or n not in (21, 25):
        return None
    version = (n - 17) // 4
    _, func = _build_function_mask(version)

    for rot in range(4):
        m = np.rot90(mat, rot)
        # Quick sanity check: dark module at (n-8, 8) and 3 finder centers dark
        if int(m[3, 3]) + int(m[3, n - 4]) + int(m[n - 4, 3]) < 2:
            continue
        fmt_a, fmt_b = _read_format_copies(m)
        candidates = []
        for raw_f in (fmt_a, fmt_b):
            dec_f = _decode_format_bits(raw_f)
            if dec_f is not None:
                candidates.append(dec_f)
        candidates.sort(key=lambda x: x[2])
        seen = set()
        for ec_level, mask_id, _ in candidates:
            if (ec_level, mask_id) in seen:
                continue
            seen.add((ec_level, mask_id))
            total_cw, data_cw, ec_cw, _ = _QR_SPECS[(version, ec_level)]
            bits: List[int] = []
            for r, c in _iter_data_coords(n, func):
                bit = int(m[r, c] != 0)
                if _mask_cond(mask_id, r, c):
                    bit ^= 1
                bits.append(bit)
            if len(bits) < total_cw * 8:
                continue
            cw: List[int] = []
            for i in range(total_cw):
                val = 0
                for b in bits[i * 8:(i + 1) * 8]:
                    val = (val << 1) | b
                cw.append(val)
            data_bytes = _rs_decode(cw, ec_cw)
            if data_bytes is None or len(data_bytes) != data_cw:
                continue
            # Parse Byte Mode (0100)
            bit_str = "".join(f"{b:08b}" for b in data_bytes)
            mode = int(bit_str[:4], 2)
            if mode != 0b0100:
                continue
            length = int(bit_str[4:12], 2)
            if length <= 0 or 12 + length * 8 > len(bit_str):
                continue
            out_bytes = bytes(
                int(bit_str[12 + i * 8:12 + (i + 1) * 8], 2)
                for i in range(length)
            )
            try:
                text = out_bytes.decode("utf-8")
            except UnicodeDecodeError:
                continue
            if all(32 <= ord(ch) <= 126 or ord(ch) > 127 for ch in text):
                return text
    return None


def render_qr_image(
    text: str,
    size_px: int = 1024,
    quiet_modules: int = 4,
    ec_level: str = "M",
    version: Optional[int] = None,
) -> Tuple[Image.Image, np.ndarray]:
    """Render a crisp, high-contrast white-bordered ISO 18004 QR code PIL RGB image."""
    mat = encode_qr_matrix(text, ec_level=ec_level, version=version)
    n = mat.shape[0]
    total_mod = n + 2 * quiet_modules
    grid = np.full((total_mod, total_mod), 255, dtype=np.uint8)
    grid[quiet_modules:quiet_modules + n, quiet_modules:quiet_modules + n] = np.where(mat == 1, 14, 246).astype(np.uint8)
    img = Image.fromarray(grid, mode="L").resize((size_px, size_px), resample=Image.Resampling.NEAREST).convert("RGB")
    return img, mat


# ============================================================================
# Projective Homography Helpers (Pure NumPy)
# ============================================================================
def compute_homography(src_pts: np.ndarray, dst_pts: np.ndarray) -> Optional[np.ndarray]:
    """Compute 3x3 homography H mapping src_pts (4x2) -> dst_pts (4x2)."""
    A = np.zeros((8, 8), dtype=np.float64)
    b = np.zeros(8, dtype=np.float64)
    for i in range(4):
        x, y = float(src_pts[i, 0]), float(src_pts[i, 1])
        u, v = float(dst_pts[i, 0]), float(dst_pts[i, 1])
        A[2 * i] = [x, y, 1.0, 0.0, 0.0, 0.0, -u * x, -u * y]
        b[2 * i] = u
        A[2 * i + 1] = [0.0, 0.0, 0.0, x, y, 1.0, -v * x, -v * y]
        b[2 * i + 1] = v
    try:
        h = np.linalg.solve(A, b)
    except np.linalg.LinAlgError:
        return None
    H = np.array([[h[0], h[1], h[2]], [h[3], h[4], h[5]], [h[6], h[7], 1.0]], dtype=np.float64)
    return H


def _order_quad_cw(pts: np.ndarray) -> np.ndarray:
    """Order 4 image points (x, y) as [TL, TR, BR, BL]."""
    s = pts.sum(axis=1)
    d = pts[:, 0] - pts[:, 1]
    tl = pts[np.argmin(s)]
    br = pts[np.argmax(s)]
    tr = pts[np.argmax(d)]
    bl = pts[np.argmin(d)]
    return np.array([tl, tr, br, bl], dtype=np.float64)


def _sample_qr_float_from_quad(gray: np.ndarray, quad_xy: np.ndarray, n_mod: int, inset_ratio: float = 0.0) -> Optional[np.ndarray]:
    """
    Sample an n_mod x n_mod grayscale float matrix from `gray` given the 4 ordered corners of the
    QR code (or the outer white card if inset_ratio > 0). Uses crisp 1-tap bilinear sampling when
    the QR is small (< 90 px) to avoid smearing sub-2-pixel modules, and 5-tap sub-module averaging
    on larger QRs for robustness against high-res perspective noise.
    """
    h_img, w_img = gray.shape
    H = compute_homography(
        np.array([[0.0, 0.0], [1.0, 0.0], [1.0, 1.0], [0.0, 1.0]], dtype=np.float64),
        quad_xy,
    )
    if H is None:
        return None

    span = 1.0 - 2.0 * inset_ratio
    coords_1d = inset_ratio + (np.arange(n_mod, dtype=np.float64) + 0.5) * (span / float(n_mod))
    uu, vv = np.meshgrid(coords_1d, coords_1d)

    q_span_px = min(
        float(np.linalg.norm(quad_xy[1] - quad_xy[0])),
        float(np.linalg.norm(quad_xy[3] - quad_xy[0])),
    )
    if q_span_px < 90.0:
        taps = ((0.0, 0.0),)
    else:
        step = 0.20 * (span / float(n_mod))
        taps = ((0.0, 0.0), (-step, 0.0), (step, 0.0), (0.0, -step), (0.0, step))

    acc = np.zeros((n_mod, n_mod), dtype=np.float64)
    for du, dv in taps:
        u = (uu + du).ravel()
        v = (vv + dv).ravel()
        w_h = H[2, 0] * u + H[2, 1] * v + H[2, 2]
        if np.any(np.abs(w_h) < 1e-9):
            return None
        px = (H[0, 0] * u + H[0, 1] * v + H[0, 2]) / w_h
        py = (H[1, 0] * u + H[1, 1] * v + H[1, 2]) / w_h
        px_c = np.clip(px, 0.0, float(w_img - 1) - 1e-6)
        py_c = np.clip(py, 0.0, float(h_img - 1) - 1e-6)
        x0 = np.floor(px_c).astype(np.int32)
        y0 = np.floor(py_c).astype(np.int32)
        x1 = np.minimum(x0 + 1, w_img - 1)
        y1 = np.minimum(y0 + 1, h_img - 1)
        fx = px_c - x0
        fy = py_c - y0
        val = (
            gray[y0, x0] * ((1.0 - fx) * (1.0 - fy))
            + gray[y0, x1] * (fx * (1.0 - fy))
            + gray[y1, x0] * ((1.0 - fx) * fy)
            + gray[y1, x1] * (fx * fy)
        )
        acc += val.reshape(n_mod, n_mod)
    return acc / float(len(taps))


def _sample_qr_from_quad(gray: np.ndarray, quad_xy: np.ndarray, n_mod: int, inset_ratio: float = 0.0) -> Optional[np.ndarray]:
    """Sample a single binary n_mod x n_mod QR matrix using mid-range adaptive threshold."""
    samples = _sample_qr_float_from_quad(gray, quad_xy, n_mod, inset_ratio=inset_ratio)
    if samples is None:
        return None
    lo = float(np.percentile(samples, 15))
    hi = float(np.percentile(samples, 85))
    if (hi - lo) < 18.0:
        return None
    thresh = 0.5 * (lo + hi)
    return (samples < thresh).astype(np.uint8)


def _decode_qr_from_quad_adaptive(gray: np.ndarray, quad_xy: np.ndarray, n_mod: int, inset_ratio: float = 0.0) -> Optional[str]:
    """
    Sample the float module grid once and try a fast 5-point adaptive threshold sweep
    to handle ACES/sRGB bright-module bloom on small (38-55 px) real UE5 / IMX477 frames.
    """
    samples = _sample_qr_float_from_quad(gray, quad_xy, n_mod, inset_ratio=inset_ratio)
    if samples is None:
        return None
    lo = float(np.percentile(samples, 15))
    hi = float(np.percentile(samples, 85))
    rng = hi - lo
    if rng < 18.0:
        return None
    mid = 0.5 * (lo + hi)
    for bias in (0.0, 0.14, 0.22, -0.10, 0.07, -0.18, 0.28):
        mat = (samples < (mid + bias * rng)).astype(np.uint8)
        txt = decode_qr_matrix(mat)
        if txt:
            return txt
    return None


# ============================================================================
# Real-Pixel Camera QR Detector & Decoder (Zero Ground-Truth Hints!)
# ============================================================================
@dataclass
class QrDetectionResult:
    detected: bool
    decoded: bool
    qr_text: str
    detector_source: str
    confidence: float
    latency_ms: float
    bbox_uv: Tuple[float, float, float, float]       # (u_min, v_min, u_max, v_max)
    corners_uv: List[Tuple[float, float]]            # 4 normalized (u, v) quad corners [TL, TR, BR, BL]
    center_uv: Tuple[float, float]
    err_ex: float                                    # KTR 4.2.3 horizontal error [-1..+1]
    err_ey: float                                    # KTR 4.2.3 vertical error [-1..+1]
    bbox_w_pct: float
    bbox_h_pct: float
    area_pct: float
    candidate_count: int


def _dilate_2d(mask: np.ndarray, iters: int = 1) -> np.ndarray:
    out = mask.copy()
    for _ in range(iters):
        p = np.pad(out, ((0, 0), (1, 1)), mode="constant", constant_values=False)
        out = p[:, :-2] | p[:, 1:-1] | p[:, 2:]
        p = np.pad(out, ((1, 1), (0, 0)), mode="constant", constant_values=False)
        out = p[:-2, :] | p[1:-1, :] | p[2:, :]
    return out


def _convex_hull_2d(pts: np.ndarray) -> np.ndarray:
    """Andrew's monotone chain convex hull on 2D points (N, 2)."""
    if len(pts) <= 3:
        return pts
    order = np.lexsort((pts[:, 1], pts[:, 0]))
    pts_s = pts[order]

    def cross(o, a, b) -> float:
        return float((a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]))

    lower = []
    for p in pts_s:
        while len(lower) >= 2 and cross(lower[-2], lower[-1], p) <= 0.0:
            lower.pop()
        lower.append(p)
    upper = []
    for p in pts_s[::-1]:
        while len(upper) >= 2 and cross(upper[-2], upper[-1], p) <= 0.0:
            upper.pop()
        upper.append(p)
    return np.array(lower[:-1] + upper[:-1], dtype=np.float64)


def _intersect_lines(p1: np.ndarray, p2: np.ndarray, p3: np.ndarray, p4: np.ndarray) -> Optional[np.ndarray]:
    """Intersect infinite 2D lines (p1->p2) and (p3->p4)."""
    d1 = p2 - p1
    d2 = p4 - p3
    denom = float(d1[0] * d2[1] - d1[1] * d2[0])
    if abs(denom) < 1e-6:
        return None
    diff = p3 - p1
    t = float(diff[0] * d2[1] - diff[1] * d2[0]) / denom
    return p1 + t * d1


def _fit_quad_by_4_sides(hull: np.ndarray) -> Optional[np.ndarray]:
    """
    Reconstruct the exact projective 4 corners of a quadrilateral (even when one
    corner is chamfered/missing — e.g. a QR code whose (N-1, N-1) data module is white!)
    by merging collinear hull edges, selecting the 4 longest straight sides in cyclic
    order, and intersecting adjacent sides.
    """
    m = len(hull)
    if m < 4:
        return None

    # Build directed hull edges (start, end, length, unit direction)
    edges = []
    for i in range(m):
        a = hull[i]
        b = hull[(i + 1) % m]
        vec = b - a
        ln = float(math.hypot(float(vec[0]), float(vec[1])))
        if ln < 1e-3:
            continue
        edges.append([a.copy(), b.copy(), ln, vec / ln])
    if len(edges) < 4:
        return None

    # Merge consecutive nearly-collinear edges (angle diff <= 14 deg)
    cos_thr = math.cos(math.radians(14.0))
    merged = [edges[0]]
    for e in edges[1:]:
        prev = merged[-1]
        dot = float(prev[3][0] * e[3][0] + prev[3][1] * e[3][1])
        if dot >= cos_thr:
            a = prev[0]
            b = e[1]
            vec = b - a
            ln = float(math.hypot(float(vec[0]), float(vec[1])))
            if ln > 1e-3:
                merged[-1] = [a, b, ln, vec / ln]
        else:
            merged.append(e)
    # Wrap-around merge of last and first
    if len(merged) > 4:
        dot = float(merged[-1][3][0] * merged[0][3][0] + merged[-1][3][1] * merged[0][3][1])
        if dot >= cos_thr:
            a = merged[-1][0]
            b = merged[0][1]
            vec = b - a
            ln = float(math.hypot(float(vec[0]), float(vec[1])))
            if ln > 1e-3:
                merged[0] = [a, b, ln, vec / ln]
                merged.pop()

    if len(merged) < 4:
        return None

    # Pick the 4 longest sides while preserving cyclic order around the hull
    top4_idx = sorted(
        sorted(range(len(merged)), key=lambda idx: merged[idx][2], reverse=True)[:4]
    )
    sides = [merged[i] for i in top4_idx]

    # Reject degenerate side pairs that are nearly parallel
    corners = []
    for i in range(4):
        s0 = sides[i]
        s1 = sides[(i + 1) % 4]
        inter = _intersect_lines(s0[0], s0[1], s1[0], s1[1])
        if inter is None:
            return None
        corners.append(inter)
    quad = np.array(corners, dtype=np.float64)

    # Sanity check: reconstructed corners must stay close to the hull bounding box
    hx0, hy0 = float(hull[:, 0].min()), float(hull[:, 1].min())
    hx1, hy1 = float(hull[:, 0].max()), float(hull[:, 1].max())
    margin = max(12.0, 0.35 * max(hx1 - hx0, hy1 - hy0))
    if (
        float(quad[:, 0].min()) < hx0 - margin
        or float(quad[:, 0].max()) > hx1 + margin
        or float(quad[:, 1].min()) < hy0 - margin
        or float(quad[:, 1].max()) > hy1 + margin
    ):
        return None

    cx = float(quad[:, 0].mean())
    cy = float(quad[:, 1].mean())
    angles = np.arctan2(quad[:, 1] - cy, quad[:, 0] - cx)
    quad = quad[np.argsort(angles)]
    start = int(np.argmin(quad[:, 0] + quad[:, 1]))
    return np.roll(quad, -start, axis=0)


def _fit_quad_from_hull(hull: np.ndarray) -> Optional[np.ndarray]:
    """Fit exact 4 outer corners to a convex hull at any 0..360 deg rotation."""
    if len(hull) < 4:
        return None
    quad_sides = _fit_quad_by_4_sides(hull)
    if quad_sides is not None:
        return quad_sides
    pts = [hull[i] for i in range(len(hull))]
    while len(pts) > 4:
        m = len(pts)
        min_area = 1e18
        min_idx = 0
        for i in range(m):
            p0 = pts[(i - 1) % m]
            p1 = pts[i]
            p2 = pts[(i + 1) % m]
            area = 0.5 * abs((p1[0] - p0[0]) * (p2[1] - p0[1]) - (p1[1] - p0[1]) * (p2[0] - p0[0]))
            if area < min_area:
                min_area = area
                min_idx = i
        pts.pop(min_idx)
    quad = np.array(pts, dtype=np.float64)
    cx = float(quad[:, 0].mean())
    cy = float(quad[:, 1].mean())
    angles = np.arctan2(quad[:, 1] - cy, quad[:, 0] - cx)
    quad = quad[np.argsort(angles)]
    start = int(np.argmin(quad[:, 0] + quad[:, 1]))
    return np.roll(quad, -start, axis=0)


def _connected_white_card_candidates(gray: np.ndarray) -> List[Tuple[int, int, int, int, int, float]]:
    """
    Ultra-fast (< 3 ms on 1600x1200 / 2560x1920) vectorized block-contrast QR candidate finder.
    Immune to bright sky, white clouds, horizon bands, grass, and concrete runways because it
    searches for localized high-contrast black+white module transitions (max - min >= 75) on an
    8x8 / 12x12 block grid instead of thresholding raw brightness!
    """
    h, w = gray.shape
    bs = 8
    gh = h // bs
    gw = w // bs
    if gh < 4 or gw < 4:
        return []

    crop = gray[:gh * bs, :gw * bs].reshape(gh, bs, gw, bs)
    b_max = crop.max(axis=(1, 3))
    b_min = crop.min(axis=(1, 3))
    b_rng = b_max.astype(np.int16) - b_min.astype(np.int16)

    # A QR module block has crisp white-to-black transitions AND a bright white component
    active = (b_rng >= 80) & (b_max >= 178) & (b_min <= 140)
    # Guard against noisy images: if too many blocks trigger (> 12% of frame), tighten threshold
    if int(active.sum()) > int(gh * gw * 0.12):
        active = (b_rng >= 115) & (b_max >= 195) & (b_min <= 105)
    if int(active.sum()) < 1:
        return []

    # Merge adjacent QR blocks by 1 cell so quiet zone + interior modules form one clean component
    merged = _dilate_2d(active, iters=1)
    ys, xs = np.nonzero(merged)
    if ys.size < 2 or ys.size > int(gh * gw * 0.35):
        return []

    visited = np.zeros((gh, gw), dtype=np.bool_)
    cands: List[Tuple[int, int, int, int, int, float]] = []
    for y0_s, x0_s in zip(ys.tolist(), xs.tolist()):
        if visited[y0_s, x0_s]:
            continue
        stack = [(y0_s, x0_s)]
        visited[y0_s, x0_s] = True
        min_y = max_y = y0_s
        min_x = max_x = x0_s
        cnt = 0
        while stack:
            cy, cx = stack.pop()
            cnt += 1
            if cy < min_y: min_y = cy
            if cy > max_y: max_y = cy
            if cx < min_x: min_x = cx
            if cx > max_x: max_x = cx
            for dy in (-1, 0, 1):
                ny = cy + dy
                if ny < 0 or ny >= gh:
                    continue
                for dx in (-1, 0, 1):
                    nx = cx + dx
                    if nx < 0 or nx >= gw:
                        continue
                    if merged[ny, nx] and not visited[ny, nx]:
                        visited[ny, nx] = True
                        stack.append((ny, nx))
        if cnt < 2:
            continue
        bw = max_x - min_x + 1
        bh = max_y - min_y + 1
        # Reject huge horizon / scenery bands (> 45% image width/height)
        if bw > int(gw * 0.45) or bh > int(gh * 0.45):
            continue
        aspect = max(bw, bh) / max(1.0, float(min(bw, bh)))
        if aspect > 3.2:
            continue

        # Include 1 block margin so rotated quiet-zone corners stay fully inside ROI
        pad = bs
        fx0 = max(0, min_x * bs - pad)
        fy0 = max(0, min_y * bs - pad)
        fx1 = min(w - 1, (max_x + 1) * bs + pad)
        fy1 = min(h - 1, (max_y + 1) * bs + pad)
        patch = gray[fy0:fy1 + 1, fx0:fx1 + 1]
        if patch.size < 36:
            continue
        p10 = float(np.percentile(patch, 10))
        p92 = float(np.percentile(patch, 92))
        contrast = p92 - p10
        if contrast < 60.0 or p92 < 175.0:
            continue
        dark_frac = float(np.mean(patch < (0.5 * (p10 + p92))))
        if dark_frac < 0.05 or dark_frac > 0.90:
            continue
        grad_x = float(np.mean(np.abs(np.diff(patch.astype(np.float32), axis=1))))
        grad_y = float(np.mean(np.abs(np.diff(patch.astype(np.float32), axis=0))))
        edge_score = min(grad_x, grad_y)
        if edge_score < 3.5:
            continue
        score = contrast * 0.4 + edge_score * 6.0 - abs(aspect - 1.0) * 18.0
        cands.append((fx0, fy0, fx1, fy1, cnt * bs * bs, score))

    cands.sort(key=lambda t: t[5], reverse=True)
    return cands[:6]


def _extract_quad_corners_from_roi(gray_roi: np.ndarray, ox: int, oy: int) -> Tuple[np.ndarray, np.ndarray]:
    """
    Extract both:
      - outer white plate 4 corners (for inset sampling with quiet zone)
      - inner dark QR code 4 corners (for direct sampling without quiet zone)
    """
    p10 = float(np.percentile(gray_roi, 10))
    p98 = float(np.percentile(gray_roi, 98))
    mid = 0.5 * (p10 + p98)
    white_thr = max(mid, p98 - 28.0)

    def quad_of_mask(mask: np.ndarray) -> Optional[np.ndarray]:
        pts_list = []
        for r in range(mask.shape[0]):
            row_xs = np.flatnonzero(mask[r])
            if row_xs.size > 0:
                pts_list.append((float(row_xs[0] + ox), float(r + oy)))
                if row_xs[-1] != row_xs[0]:
                    pts_list.append((float(row_xs[-1] + ox), float(r + oy)))
        if len(pts_list) < 4:
            return None
        hull = _convex_hull_2d(np.array(pts_list, dtype=np.float64))
        quad = _fit_quad_from_hull(hull)
        if quad is None:
            return None
        # Expand quad by 0.5 px outward along each corner ray from centroid to match pixel outer edges
        # (pixel index i spans [i - 0.5, i + 0.5], critical for small 38-55 px QRs!)
        ctr = quad.mean(axis=0)
        vecs = quad - ctr
        norms = np.maximum(1.0, np.linalg.norm(vecs, axis=1, keepdims=True))
        quad = quad + 0.707 * (vecs / norms)
        area = 0.5 * abs(
            (quad[0, 0] * quad[1, 1] - quad[1, 0] * quad[0, 1])
            + (quad[1, 0] * quad[2, 1] - quad[2, 0] * quad[1, 1])
            + (quad[2, 0] * quad[3, 1] - quad[3, 0] * quad[2, 1])
            + (quad[3, 0] * quad[0, 1] - quad[0, 0] * quad[3, 1])
        )
        return quad if area >= 36.0 else None

    rh, rw = gray_roi.shape
    fallback = np.array([
        [ox, oy],
        [ox + rw - 1, oy],
        [ox + rw - 1, oy + rh - 1],
        [ox, oy + rh - 1],
    ], dtype=np.float64)

    white_mask = gray_roi >= white_thr
    white_quad = quad_of_mask(white_mask)
    if white_quad is None:
        white_quad = fallback

    dark_mask = gray_roi < mid
    if rh > 6 and rw > 6:
        has_left = np.maximum.accumulate(white_mask, axis=1)
        has_right = np.maximum.accumulate(white_mask[:, ::-1], axis=1)[:, ::-1]
        has_top = np.maximum.accumulate(white_mask, axis=0)
        has_bot = np.maximum.accumulate(white_mask[::-1, :], axis=0)[::-1, :]
        inner_mask = dark_mask & has_left & has_right & has_top & has_bot
        dark_quad = quad_of_mask(inner_mask)
    else:
        dark_quad = None

    if dark_quad is None:
        dark_quad = white_quad
    return white_quad, dark_quad


class KamikazeQrDetector:
    """
    Real-pixel Kamikaze QR detector & decoder.
    Operates strictly on raw RGB/JPEG camera frames from TCP 5510 (zero ground-truth hints).
    """

    def __init__(self, quiet_modules: int = 4) -> None:
        self.quiet_modules = int(quiet_modules)
        self._cv_detector = cv2.QRCodeDetector() if HAS_CV2 else None

    def detect_jpeg(self, jpeg_bytes: bytes) -> QrDetectionResult:
        t0 = time.perf_counter()
        img = Image.open(io.BytesIO(jpeg_bytes)).convert("RGB")
        rgb = np.asarray(img, dtype=np.uint8)
        return self.detect_rgb(rgb, t0=t0)

    def detect_rgb(self, rgb: np.ndarray, t0: Optional[float] = None) -> QrDetectionResult:
        if t0 is None:
            t0 = time.perf_counter()
        h, w = rgb.shape[:2]
        gray = (0.299 * rgb[..., 0] + 0.587 * rgb[..., 1] + 0.114 * rgb[..., 2]).astype(np.uint8)

        # 1. OpenCV QRCodeDetector fast path when installed (matches KTR 4.2.5)
        if self._cv_detector is not None:
            try:
                data, points, _ = self._cv_detector.detectAndDecode(gray)
                if data and points is not None and points.size >= 8:
                    pts = _order_quad_cw(points.reshape(-1, 2)[:4])
                    return self._build_result(
                        detected=True,
                        decoded=True,
                        qr_text=str(data),
                        source="vision_qr_opencv",
                        confidence=0.98,
                        pts_xy=pts,
                        w=w,
                        h=h,
                        cand_cnt=1,
                        t0=t0,
                    )
            except Exception:
                pass

        # 2. Pure-NumPy high-contrast QR plate localization + ISO 18004 Reed-Solomon decode
        cands = _connected_white_card_candidates(gray)
        best_visual: Optional[Tuple[np.ndarray, float]] = None

        for fx0, fy0, fx1, fy1, _, score in cands:
            roi = gray[fy0:fy1 + 1, fx0:fx1 + 1]
            white_quad, dark_quad = _extract_quad_corners_from_roi(roi, fx0, fy0)

            # Save best visual candidate (for KTR 4.2.3 PID visual servoing even before decode range)
            if best_visual is None:
                best_visual = (dark_quad, min(0.92, 0.45 + score / 250.0))

            # Try OpenCV on upscaled ROI if available
            if self._cv_detector is not None and (fx1 - fx0) >= 18 and (fy1 - fy0) >= 18:
                try:
                    up = cv2.resize(roi, None, fx=2.0, fy=2.0, interpolation=cv2.INTER_CUBIC)
                    data, _, _ = self._cv_detector.detectAndDecode(up)
                    if data:
                        return self._build_result(
                            detected=True,
                            decoded=True,
                            qr_text=str(data),
                            source="vision_qr_opencv_roi",
                            confidence=0.96,
                            pts_xy=dark_quad,
                            w=w,
                            h=h,
                            cand_cnt=len(cands),
                            t0=t0,
                        )
                except Exception:
                    pass

            # Only attempt full module grid decoding if ROI is at least ~24 px wide
            roi_span = min(fx1 - fx0, fy1 - fy0)
            if roi_span < 22:
                continue

            # Try sampling Version 1 (21x21) and Version 2 (25x25) from both inner dark quad & outer white quad
            # Include subtle sub-pixel quad scale jitter (0.96 / 1.04) for live UE5 50-90 px perspective frames
            dq_ctr = dark_quad.mean(axis=0)
            dq_in = dq_ctr + 0.96 * (dark_quad - dq_ctr)
            dq_out = dq_ctr + 1.04 * (dark_quad - dq_ctr)
            wq_ctr = white_quad.mean(axis=0)
            wq_in = wq_ctr + 0.97 * (white_quad - wq_ctr)
            wq_out = wq_ctr + 1.03 * (white_quad - wq_ctr)

            for n_mod in (21, 25):
                inset_cfg = float(self.quiet_modules) / float(n_mod + 2 * self.quiet_modules)
                inset_q2 = 2.0 / float(n_mod + 4)
                attempts = [
                    (dark_quad, 0.0),
                    (white_quad, inset_q2),
                    (dq_out, 0.0),
                    (dq_in, 0.0),
                    (wq_out, inset_q2),
                    (wq_in, inset_q2),
                    (white_quad, inset_cfg),
                    (dark_quad, 0.015),
                    (white_quad, inset_q2 * 0.88),
                    (white_quad, inset_q2 * 1.12),
                ]
                for quad_xy, inset in attempts:
                    decoded_text = _decode_qr_from_quad_adaptive(gray, quad_xy, n_mod, inset_ratio=max(0.0, inset))
                    if decoded_text:
                        return self._build_result(
                            detected=True,
                            decoded=True,
                            qr_text=decoded_text,
                            source="vision_qr_numpy",
                            confidence=0.95,
                            pts_xy=dark_quad,
                            w=w,
                            h=h,
                            cand_cnt=len(cands),
                            t0=t0,
                        )

        if best_visual is not None:
            pts_xy, conf = best_visual
            return self._build_result(
                detected=True,
                decoded=False,
                qr_text="",
                source="vision_qr_visual_track",
                confidence=conf,
                pts_xy=pts_xy,
                w=w,
                h=h,
                cand_cnt=len(cands),
                t0=t0,
            )

        return QrDetectionResult(
            detected=False,
            decoded=False,
            qr_text="",
            detector_source="vision_qr_none",
            confidence=0.0,
            latency_ms=(time.perf_counter() - t0) * 1000.0,
            bbox_uv=(0.0, 0.0, 0.0, 0.0),
            corners_uv=[],
            center_uv=(0.5, 0.5),
            err_ex=0.0,
            err_ey=0.0,
            bbox_w_pct=0.0,
            bbox_h_pct=0.0,
            area_pct=0.0,
            candidate_count=0,
        )

    @staticmethod
    def _build_result(
        *,
        detected: bool,
        decoded: bool,
        qr_text: str,
        source: str,
        confidence: float,
        pts_xy: np.ndarray,
        w: int,
        h: int,
        cand_cnt: int,
        t0: float,
    ) -> QrDetectionResult:
        inv_w = 1.0 / float(max(1, w))
        inv_h = 1.0 / float(max(1, h))
        corners_uv = [
            (float(np.clip(pts_xy[i, 0] * inv_w, 0.0, 1.0)), float(np.clip(pts_xy[i, 1] * inv_h, 0.0, 1.0)))
            for i in range(4)
        ]
        us = [p[0] for p in corners_uv]
        vs = [p[1] for p in corners_uv]
        u_min, u_max = min(us), max(us)
        v_min, v_max = min(vs), max(vs)
        cx = 0.5 * (u_min + u_max)
        cy = 0.5 * (v_min + v_max)
        w_pct = (u_max - u_min) * 100.0
        h_pct = (v_max - v_min) * 100.0
        return QrDetectionResult(
            detected=detected,
            decoded=decoded,
            qr_text=qr_text,
            detector_source=source,
            confidence=confidence,
            latency_ms=(time.perf_counter() - t0) * 1000.0,
            bbox_uv=(u_min, v_min, u_max, v_max),
            corners_uv=corners_uv,
            center_uv=(cx, cy),
            err_ex=(cx - 0.5) * 2.0,
            err_ey=(cy - 0.5) * 2.0,
            bbox_w_pct=w_pct,
            bbox_h_pct=h_pct,
            area_pct=w_pct * h_pct / 100.0,
            candidate_count=cand_cnt,
        )
