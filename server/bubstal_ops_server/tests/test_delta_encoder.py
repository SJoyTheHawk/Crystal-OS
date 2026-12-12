from __future__ import annotations

from PIL import Image, ImageDraw

from app.frame_pipeline import (
    FRAME_DELTA_RECTS,
    FRAME_FULL,
    ResolutionFrameCache,
    clamp_stream_dimensions,
    cluster_dirty_blocks,
    compute_dirty_macroblocks,
    decode_delta_packet,
    decode_jpeg_to_rgb,
    encode_baseline_jpeg,
    is_baseline_sof0_420,
    or_masks,
)


def test_dimension_clamping_and_16px_alignment() -> None:
    assert clamp_stream_dimensions(720, 448) == (720, 448)
    assert clamp_stream_dimensions(800, 480) == (800, 480)
    assert clamp_stream_dimensions(1024, 600) == (1024, 592)
    assert clamp_stream_dimensions(100, 100) == (320, 240)
    assert clamp_stream_dimensions(1920, 1080) == (1280, 800)


def test_baseline_sof0_420_guarantee() -> None:
    img = Image.new("RGB", (720, 448), (40, 80, 120))
    jpeg = encode_baseline_jpeg(img, quality=45)
    assert is_baseline_sof0_420(jpeg)


def test_idle_suppression_and_small_dirty_rect_delta() -> None:
    cache = ResolutionFrameCache(720, 448)
    base = Image.new("RGB", (720, 448), (240, 244, 248))
    d = ImageDraw.Draw(base)
    d.rectangle((20, 20, 300, 100), fill=(30, 50, 90))

    # First frame produces dirty mask covering whole screen -> FULL keyframe.
    mask1 = cache.update(base)
    pkt1 = cache.encode_for_mask(mask1, seq=1, base_seq=0, quality=45, force_full=True)
    assert pkt1 is not None
    dec1 = decode_delta_packet(pkt1)
    assert dec1.frame_type == FRAME_FULL
    assert dec1.seq == 1
    assert dec1.base_seq == 0
    assert len(dec1.rects) == 1
    assert (dec1.rects[0].x, dec1.rects[0].y, dec1.rects[0].w, dec1.rects[0].h) == (0, 0, 720, 448)
    assert is_baseline_sof0_420(dec1.rects[0].jpeg)

    # Identical frame -> 0 dirty blocks -> None (0 KB/s idle!).
    mask2 = cache.update(base.copy())
    assert sum(mask2) == 0
    assert cache.encode_for_mask(mask2, seq=2, base_seq=1, quality=45) is None

    # Small blinking caret change -> small 16px-aligned DELTA_RECTS packet.
    updated = base.copy()
    du = ImageDraw.Draw(updated)
    du.rectangle((400, 200, 424, 230), fill=(220, 38, 38))
    mask3 = cache.update(updated)
    assert 0 < sum(mask3) < 12
    pkt3 = cache.encode_for_mask(mask3, seq=2, base_seq=1, quality=45)
    assert pkt3 is not None
    dec3 = decode_delta_packet(pkt3)
    assert dec3.frame_type == FRAME_DELTA_RECTS
    assert dec3.seq == 2
    assert dec3.base_seq == 1
    assert len(dec3.rects) == 1
    r = dec3.rects[0]
    assert r.x % 16 == 0 and r.y % 16 == 0 and r.w % 16 == 0 and r.h % 16 == 0
    assert r.x <= 400 and r.x + r.w >= 424
    assert r.y <= 200 and r.y + r.h >= 230
    assert is_baseline_sof0_420(r.jpeg)
    assert len(pkt3) < len(pkt1) / 3


def test_rect_clustering_cap_and_full_fallback() -> None:
    # 20 scattered single macroblocks -> clustered down to <= 8 rects.
    cols, rows = 45, 28
    mask = bytearray(cols * rows)
    for idx in range(20):
        gx = (idx * 2) % cols
        gy = (idx * 3) % rows
        mask[gy * cols + gx] = 1
    rects = cluster_dirty_blocks(mask, cols, rows, max_rects=8)
    assert 1 <= len(rects) <= 8
    for r in rects:
        assert r.x % 16 == 0 and r.y % 16 == 0 and r.w % 16 == 0 and r.h % 16 == 0
        assert r.w >= 48 and r.h > 0
        assert r.x + r.w <= 720 and r.y + r.h <= 448

    # >55% dirty ratio triggers FULL keyframe fallback.
    cache = ResolutionFrameCache(720, 448)
    img1 = Image.new("RGB", (720, 448), (10, 10, 10))
    cache.update(img1)
    img2 = Image.new("RGB", (720, 448), (220, 220, 220))
    mask_all = cache.update(img2)
    pkt = cache.encode_for_mask(mask_all, seq=2, base_seq=1, quality=45, full_fallback_ratio=0.55)
    assert pkt is not None
    dec = decode_delta_packet(pkt)
    assert dec.frame_type == FRAME_FULL


def test_mask_accumulation_and_composite_fidelity() -> None:
    cache = ResolutionFrameCache(720, 448)
    f0 = Image.new("RGB", (720, 448), (255, 255, 255))
    cache.update(f0)
    pkt0 = decode_delta_packet(cache.encode_full(seq=1, quality=75))
    canvas = decode_jpeg_to_rgb(pkt0.rects[0].jpeg)

    # Simulate client missing tick 1->2 and receiving merged mask at tick 3.
    f1 = f0.copy()
    ImageDraw.Draw(f1).rectangle((32, 32, 79, 79), fill=(0, 128, 255))
    m1 = cache.update(f1)

    f2 = f1.copy()
    ImageDraw.Draw(f2).rectangle((512, 320, 575, 383), fill=(255, 64, 0))
    m2 = cache.update(f2)

    accum = bytearray(len(m1))
    or_masks(accum, m1)
    or_masks(accum, m2)

    pkt = decode_delta_packet(cache.encode_for_mask(accum, seq=2, base_seq=1, quality=80))
    assert pkt.frame_type == FRAME_DELTA_RECTS
    assert len(pkt.rects) == 2
    for r in pkt.rects:
        patch = decode_jpeg_to_rgb(r.jpeg)
        canvas.paste(patch, (r.x, r.y))

    # Residual difference against f2 should be virtually zero across the whole image.
    residual = compute_dirty_macroblocks(canvas, f2, pixel_diff_threshold=24, min_changed_pixels=8)
    assert sum(residual) == 0
