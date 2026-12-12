from __future__ import annotations

from dataclasses import dataclass
import io
import struct
from typing import Iterable, Sequence

from PIL import Image, ImageChops

DELTA_MAGIC = b"BS"
DELTA_VERSION = 1

FRAME_FULL = 0x01
FRAME_DELTA_RECTS = 0x02
FRAME_NOOP_SYNC = 0x03

FLAG_KEYFRAME_ACK_REQ = 0x0001

DELTA_HEADER_STRUCT = struct.Struct("<2sBBIIHH")  # 16 bytes
DELTA_RECT_STRUCT = struct.Struct("<HHHHI")       # 12 bytes

DEFAULT_MAX_RECTS = 8
DEFAULT_FULL_FALLBACK_RATIO = 0.55


@dataclass(frozen=True)
class Rect:
    x: int
    y: int
    w: int
    h: int

    @property
    def area(self) -> int:
        return self.w * self.h

    def union(self, other: Rect) -> Rect:
        x0 = min(self.x, other.x)
        y0 = min(self.y, other.y)
        x1 = max(self.x + self.w, other.x + other.w)
        y1 = max(self.y + self.h, other.y + other.h)
        return Rect(x0, y0, x1 - x0, y1 - y0)

    def intersects_or_touches(self, other: Rect) -> bool:
        return not (
            self.x + self.w < other.x
            or other.x + other.w < self.x
            or self.y + self.h < other.y
            or other.y + other.h < self.y
        )


@dataclass(frozen=True)
class EncodedRect:
    x: int
    y: int
    w: int
    h: int
    jpeg: bytes


@dataclass(frozen=True)
class DecodedDeltaPacket:
    frame_type: int
    seq: int
    base_seq: int
    flags: int
    rects: tuple[EncodedRect, ...]


def clamp_stream_dimensions(w: int, h: int) -> tuple[int, int]:
    cw = max(320, min(1280, int(w)))
    ch = max(240, min(800, int(h)))
    return (cw // 16) * 16, (ch // 16) * 16


def clamp_quality(q: int) -> int:
    return max(20, min(85, int(q)))


def is_baseline_sof0_420(jpeg_bytes: bytes) -> bool:
    """Verify Baseline DCT (SOF0 = 0xFFC0) and 4:2:0 subsampling markers."""
    if len(jpeg_bytes) < 4 or jpeg_bytes[:2] != b"\xff\xd8" or jpeg_bytes[-2:] != b"\xff\xd9":
        return False
    idx = 2
    n = len(jpeg_bytes)
    while idx + 3 < n:
        if jpeg_bytes[idx] != 0xFF:
            return False
        while idx < n and jpeg_bytes[idx] == 0xFF:
            idx += 1
        if idx >= n:
            return False
        marker = jpeg_bytes[idx]
        idx += 1
        if marker in (0xD8, 0xD9, 0x00) or (0xD0 <= marker <= 0xD7):
            continue
        if marker == 0xDA:  # Start of Scan (reached without SOF0)
            return False
        if idx + 2 > n:
            return False
        seg_len = (jpeg_bytes[idx] << 8) | jpeg_bytes[idx + 1]
        if seg_len < 2 or idx + seg_len > n:
            return False
        if marker == 0xC0:  # SOF0 Baseline
            if seg_len < 8:
                return False
            num_components = jpeg_bytes[idx + 7]
            if num_components == 3 and seg_len >= 8 + 3 * 3:
                # Component 1 (Y) sampling factor: high nibble H, low nibble V
                y_samp = jpeg_bytes[idx + 9]
                cb_samp = jpeg_bytes[idx + 12]
                cr_samp = jpeg_bytes[idx + 15]
                return y_samp == 0x22 and cb_samp == 0x11 and cr_samp == 0x11
            return True
        if marker in (0xC1, 0xC2, 0xC3):  # Extended / Progressive / Lossless
            return False
        idx += seg_len
    return False


def encode_baseline_jpeg(img: Image.Image, quality: int = 45) -> bytes:
    """Encode an RGB Pillow Image as Baseline SOF0 4:2:0 non-progressive JPEG."""
    if img.mode != "RGB":
        img = img.convert("RGB")
    buf = io.BytesIO()
    img.save(
        buf,
        format="JPEG",
        quality=clamp_quality(quality),
        subsampling=2,  # 4:2:0
        optimize=False,
        progressive=False,
    )
    return buf.getvalue()


def decode_jpeg_to_rgb(jpeg_bytes: bytes) -> Image.Image:
    with Image.open(io.BytesIO(jpeg_bytes)) as im:
        return im.convert("RGB")


def encode_delta_packet(
    frame_type: int,
    seq: int,
    base_seq: int,
    rects: Sequence[EncodedRect],
    flags: int = 0,
) -> bytes:
    header = DELTA_HEADER_STRUCT.pack(
        DELTA_MAGIC,
        DELTA_VERSION,
        frame_type,
        seq,
        base_seq,
        len(rects),
        flags,
    )
    parts = [header]
    for r in rects:
        parts.append(DELTA_RECT_STRUCT.pack(r.x, r.y, r.w, r.h, len(r.jpeg)))
        parts.append(r.jpeg)
    return b"".join(parts)


def decode_delta_packet(data: bytes) -> DecodedDeltaPacket:
    if len(data) < DELTA_HEADER_STRUCT.size:
        raise ValueError("Packet shorter than delta_v1 header")
    magic, version, frame_type, seq, base_seq, rect_count, flags = DELTA_HEADER_STRUCT.unpack_from(data, 0)
    if magic != DELTA_MAGIC:
        raise ValueError(f"Bad magic: {magic!r}")
    if version != DELTA_VERSION:
        raise ValueError(f"Unsupported version: {version}")
    offset = DELTA_HEADER_STRUCT.size
    rects: list[EncodedRect] = []
    for _ in range(rect_count):
        if offset + DELTA_RECT_STRUCT.size > len(data):
            raise ValueError("Truncated rect header")
        x, y, w, h, jpeg_len = DELTA_RECT_STRUCT.unpack_from(data, offset)
        offset += DELTA_RECT_STRUCT.size
        if offset + jpeg_len > len(data):
            raise ValueError("Truncated rect payload")
        rects.append(EncodedRect(x=x, y=y, w=w, h=h, jpeg=data[offset : offset + jpeg_len]))
        offset += jpeg_len
    if offset != len(data):
        raise ValueError("Trailing bytes in packet")
    return DecodedDeltaPacket(
        frame_type=frame_type,
        seq=seq,
        base_seq=base_seq,
        flags=flags,
        rects=tuple(rects),
    )


def compute_dirty_macroblocks(
    prev_img: Image.Image,
    curr_img: Image.Image,
    pixel_diff_threshold: int = 8,
    min_changed_pixels: int = 4,
) -> bytearray:
    """Compute 16x16 macroblock dirty mask (row-major bytearray of 0/1) between two same-size RGB images."""
    w, h = curr_img.size
    if prev_img.size != (w, h):
        raise ValueError(f"Image size mismatch: {prev_img.size} vs {curr_img.size}")
    if (w % 16) != 0 or (h % 16) != 0:
        raise ValueError(f"Dimensions must be multiples of 16, got {w}x{h}")

    cols = w // 16
    rows = h // 16
    diff_rgb = ImageChops.difference(curr_img, prev_img)
    # Convert to luminance / max channel signal and threshold to binary {0, 255}.
    diff_l = diff_rgb.convert("L")
    thresh = max(0, min(255, int(pixel_diff_threshold)))
    lut = [255 if i > thresh else 0 for i in range(256)]
    mask_img = diff_l.point(lut)
    # BOX resampling over 16x16 blocks yields round(changed_pixels * 255 / 256).
    block_img = mask_img.resize((cols, rows), Image.Resampling.BOX)
    raw = block_img.tobytes()

    min_count = max(1, int(min_changed_pixels))
    # Ensure threshold matches (k * 255) // 256 rounding.
    min_box_val = max(1, (min_count * 255) // 256)
    return bytearray(1 if b >= min_box_val else 0 for b in raw)


def cluster_dirty_blocks(
    dirty_mask: Sequence[int] | bytearray,
    cols: int,
    rows: int,
    max_rects: int = DEFAULT_MAX_RECTS,
) -> list[Rect]:
    """Merge dirty 16x16 macroblocks into <= max_rects 16px-aligned pixel Rects."""
    if len(dirty_mask) != cols * rows:
        raise ValueError("dirty_mask size mismatch")

    # 1. Extract horizontal runs in grid coordinates [gx0, gy0, gw, gh].
    grid_rects: list[Rect] = []
    for gy in range(rows):
        row_off = gy * cols
        gx = 0
        while gx < cols:
            if dirty_mask[row_off + gx]:
                start = gx
                while gx < cols and dirty_mask[row_off + gx]:
                    gx += 1
                grid_rects.append(Rect(start, gy, gx - start, 1))
            else:
                gx += 1

    if not grid_rects:
        return []

    # 2. Merge vertically adjacent runs with identical horizontal spans.
    merged_vert: list[Rect] = []
    active: dict[tuple[int, int], Rect] = {}
    for r in grid_rects:
        key = (r.x, r.w)
        prev = active.get(key)
        if prev is not None and prev.y + prev.h == r.y:
            active[key] = Rect(prev.x, prev.y, prev.w, prev.h + r.h)
        else:
            if prev is not None:
                merged_vert.append(prev)
            active[key] = r
    merged_vert.extend(active.values())

    # ESP32-P4 HW JPEG decoder uses DMA2D block width hb=48 for YUV420->RGB565.
    # Ensure every rect is at least 3 macroblocks (48 px) wide so HW decode never stalls.
    if cols >= 3:
        min_padded: list[Rect] = []
        for r in merged_vert:
            if r.w < 3:
                nx = min(r.x, cols - 3)
                min_padded.append(Rect(nx, r.y, 3, r.h))
            else:
                min_padded.append(r)
        merged_vert = min_padded

    # 3. Coalesce overlapping/touching grid rects when doing so adds negligible wasted
    #    area (<= 2 grid blocks: saves a ~600B JPEG header and extra HW decode pass),
    #    then greedily merge minimal-waste pairs until len <= max_rects.
    rects = merged_vert
    changed = True
    while changed and len(rects) > 1:
        changed = False
        i = 0
        while i < len(rects):
            j = i + 1
            while j < len(rects):
                if rects[i].intersects_or_touches(rects[j]):
                    u = rects[i].union(rects[j])
                    if u.area <= rects[i].area + rects[j].area + 2:
                        rects[i] = u
                        rects.pop(j)
                        changed = True
                        continue
                j += 1
            i += 1

    cap = max(1, int(max_rects))
    while len(rects) > cap:
        best_i = 0
        best_j = 1
        best_waste = None
        for i in range(len(rects)):
            ri = rects[i]
            for j in range(i + 1, len(rects)):
                rj = rects[j]
                u = ri.union(rj)
                waste = u.area - ri.area - rj.area
                if best_waste is None or waste < best_waste:
                    best_waste = waste
                    best_i, best_j = i, j
        merged = rects[best_i].union(rects[best_j])
        rects[best_i] = merged
        rects.pop(best_j)

    return [Rect(r.x * 16, r.y * 16, r.w * 16, r.h * 16) for r in rects]


def or_masks(dst: bytearray, src: Sequence[int] | bytearray) -> None:
    if len(dst) != len(src):
        raise ValueError("Mask length mismatch")
    for idx, val in enumerate(src):
        if val:
            dst[idx] = 1


def dirty_ratio(mask: Sequence[int] | bytearray) -> float:
    if not mask:
        return 0.0
    return sum(1 for v in mask if v) / float(len(mask))


class ResolutionFrameCache:
    """Maintains resized frames and inter-frame dirty masks per (w, h) resolution."""

    def __init__(
        self,
        width: int,
        height: int,
        pixel_diff_threshold: int = 8,
        min_changed_pixels: int = 4,
    ) -> None:
        self.width, self.height = clamp_stream_dimensions(width, height)
        self.cols = self.width // 16
        self.rows = self.height // 16
        self.pixel_diff_threshold = pixel_diff_threshold
        self.min_changed_pixels = min_changed_pixels
        self.curr_img: Image.Image | None = None
        self.prev_img: Image.Image | None = None
        self.last_dirty_mask: bytearray = bytearray(self.cols * self.rows)

    def update(self, source_img: Image.Image) -> bytearray:
        resized = (
            source_img
            if source_img.size == (self.width, self.height) and source_img.mode == "RGB"
            else source_img.convert("RGB").resize((self.width, self.height), Image.Resampling.BILINEAR)
        )
        self.prev_img = self.curr_img
        self.curr_img = resized
        if self.prev_img is None:
            self.last_dirty_mask = bytearray([1] * (self.cols * self.rows))
        else:
            self.last_dirty_mask = compute_dirty_macroblocks(
                self.prev_img,
                self.curr_img,
                pixel_diff_threshold=self.pixel_diff_threshold,
                min_changed_pixels=self.min_changed_pixels,
            )
        return self.last_dirty_mask

    def encode_full(self, seq: int, quality: int, flags: int = 0) -> bytes:
        assert self.curr_img is not None
        jpeg = encode_baseline_jpeg(self.curr_img, quality=quality)
        return encode_delta_packet(
            frame_type=FRAME_FULL,
            seq=seq,
            base_seq=0,
            rects=(EncodedRect(0, 0, self.width, self.height, jpeg),),
            flags=flags,
        )

    def encode_raw_full(self, quality: int) -> bytes:
        assert self.curr_img is not None
        return encode_baseline_jpeg(self.curr_img, quality=quality)

    def encode_for_mask(
        self,
        dirty_mask: bytearray,
        seq: int,
        base_seq: int,
        quality: int,
        force_full: bool = False,
        max_rects: int = DEFAULT_MAX_RECTS,
        full_fallback_ratio: float = DEFAULT_FULL_FALLBACK_RATIO,
    ) -> bytes | None:
        """Build FULL or DELTA_RECTS packet for a viewer's accumulated dirty_mask, or None if idle."""
        if self.curr_img is None:
            return None
        if force_full or base_seq == 0:
            return self.encode_full(seq=seq, quality=quality, flags=FLAG_KEYFRAME_ACK_REQ)

        ratio = dirty_ratio(dirty_mask)
        if ratio <= 0.0:
            return None
        if ratio > full_fallback_ratio:
            return self.encode_full(seq=seq, quality=quality, flags=FLAG_KEYFRAME_ACK_REQ)

        rects = cluster_dirty_blocks(dirty_mask, self.cols, self.rows, max_rects=max_rects)
        if not rects:
            return None

        encoded_rects: list[EncodedRect] = []
        for r in rects:
            crop = self.curr_img.crop((r.x, r.y, r.x + r.w, r.y + r.h))
            jpeg = encode_baseline_jpeg(crop, quality=quality)
            encoded_rects.append(EncodedRect(r.x, r.y, r.w, r.h, jpeg))

        return encode_delta_packet(
            frame_type=FRAME_DELTA_RECTS,
            seq=seq,
            base_seq=base_seq,
            rects=encoded_rects,
            flags=0,
        )
