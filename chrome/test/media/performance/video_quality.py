# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Frame-aligned PSNR and SSIM between a screen capture and its reference.

The capture shows the whole screen (or TV) and starts before playback, so a
plain frame-by-frame comparison lines up unrelated images. Instead, this
pairs frames by the barcode each one carries, using the stats files the
video analyzer writes, finds where the video sits in the capture by
matching it against the reference, and compares only those pairs.
"""

import logging
import os
import re
import subprocess
import tempfile

# Frame pairs compared per clip, spread evenly across playback.
DEFAULT_SAMPLES = 60
# Barcodes skipped at each end: the first and last frames stay on screen
# while playback starts and stops.
_EDGE_BARCODES = 3
# Average change between sampled frames above which a pixel counts as
# motion when estimating the video area.
_MOTION_LIMIT = 6
# Placement search: frames compared per candidate, at this size, stepping
# the vertical position coarsely first.
_MATCH_FRAMES = 8
_COARSE_SIZE = '480:270'
# Fine steps compare at the capture's own resolution, where a 2-pixel shift
# matters; scaling up to the reference first would blur the difference.
_NATIVE = None
_COARSE_STEPS = (32, 16, 8)
_FINE_STEPS = (4, 2, 1)
_MAX_PASSES = 8
# Motion box heights this close to the reference aspect are trusted as is.
_ASPECT_SLACK = 4
_FFMPEG_TIMEOUT_SECS = 300


def _read_stats(path):
    """Maps barcode -> list of frame indices from an analyzer stats file.

    Each line is `<barcode>\\t<count>\\t<comma-separated frame indices>\\t...`.
    """
    frames = {}
    with open(path, encoding='utf-8') as f:
        for line in f:
            fields = line.rstrip('\n').split('\t')
            if len(fields) < 3 or not fields[0].strip().isdigit():
                continue
            indices = [int(i) for i in fields[2].split(',') if i.strip()]
            if indices:
                frames[int(fields[0])] = indices
    return frames


def _spread(items, count):
    """Returns up to `count` items evenly spaced across `items`."""
    if len(items) <= count:
        return list(items)
    return [items[i * len(items) // count] for i in range(count)]


def aligned_frame_pairs(stats_dir, samples=DEFAULT_SAMPLES):
    """Returns sorted (recorded_index, reference_index) pairs.

    Skips barcodes near the start and end, and barcodes the capture held on
    screen for an unusual number of frames (pauses and freezes), so each
    pair compares a normal playback frame.
    """
    test = _read_stats(os.path.join(stats_dir, 'test_stats_file.txt'))
    ref = _read_stats(os.path.join(stats_dir, 'ref_stats_file.txt'))
    common = sorted(set(test) & set(ref))
    common = common[_EDGE_BARCODES:-_EDGE_BARCODES]
    if not common:
        return []
    counts = sorted(len(test[b]) for b in common)
    typical = counts[len(counts) // 2]
    steady = [b for b in common if len(test[b]) <= typical + 1]
    if not steady:
        return []
    chosen = _spread(steady, samples)
    # Middle copy of each barcode on screen avoids frames caught mid-switch.
    return [(test[b][len(test[b]) // 2], ref[b][0]) for b in chosen]


def _run_ffmpeg(args):
    result = subprocess.run(
        ['ffmpeg', '-hide_banner', '-nostdin', *args],
        capture_output=True,
        text=True,
        timeout=_FFMPEG_TIMEOUT_SECS,
        check=False,
    )
    if result.returncode != 0:
        raise RuntimeError(
            f'ffmpeg failed (rc={result.returncode}): {result.stderr[-2000:]}'
        )
    return result.stderr


def _extract_frames(video_path, indices, pattern):
    """Writes the frames at `indices` (ascending) to numbered PNG files."""
    select = '+'.join(f'eq(n\\,{i})' for i in indices)
    _run_ffmpeg(
        [
            '-i',
            video_path,
            '-vf',
            f'select={select}',
            '-fps_mode',
            'passthrough',
            pattern,
        ]
    )


def _motion_box(frames_pattern, frame_count):
    """Returns (w, h, x, y) of the area that changes across sampled frames.

    Averages the difference between consecutive frames, so still areas
    (browser UI, letterbox bars) go black, then finds the bright box with
    cropdetect. The width is reliable. The height is not: static parts of
    the video (a white band above the barcode) drop out, and a heavily
    compressed white page can flicker enough to count as motion.
    """
    stderr = _run_ffmpeg(
        [
            '-i',
            frames_pattern,
            '-vf',
            'tblend=all_mode=difference,'
            f'tmix=frames={max(1, frame_count - 1)},'
            f'cropdetect=limit={_MOTION_LIMIT}:round=2:reset=1',
            '-f',
            'null',
            '-',
        ]
    )
    crops = re.findall(r'crop=(\d+):(\d+):(\d+):(\d+)', stderr)
    if not crops:
        return None
    # The last line averages over every frame pair.
    return tuple(int(v) for v in crops[-1])


def _gray_clip(frames_pattern, frame_count, path):
    """Saves match frames, spread over the clip, as raw grayscale.

    Spreading them out avoids judging placement on a run of flat scenes.
    """
    picks = _spread(range(frame_count), _MATCH_FRAMES)
    select = '+'.join(f'eq(n\\,{i})' for i in picks)
    _run_ffmpeg(
        [
            '-i',
            frames_pattern,
            '-vf',
            f'select={select}',
            '-fps_mode',
            'passthrough',
            '-pix_fmt',
            'gray',
            '-c:v',
            'rawvideo',
            path,
        ]
    )


def _match_psnr(rec_clip, ref_clip, box, size):
    """Returns PSNR of `box` cropped from `rec_clip` against `ref_clip`.

    Compares at `size`, or at the box's own size when `size` is None.
    """
    w, h, x, y = box
    rec_scale = f',scale={size}:flags=area' if size else ''
    stderr = _run_ffmpeg(
        [
            '-i',
            rec_clip,
            '-i',
            ref_clip,
            '-lavfi',
            f'[0:v]crop={w}:{h}:{x}:{y}{rec_scale}[r];'
            f'[1:v]scale={size or f"{w}:{h}"}:flags=area[o];[r][o]psnr',
            '-f',
            'null',
            '-',
        ]
    )
    match = re.search(r'average:(\d+(?:\.\d+)?|inf)', stderr)
    if not match:
        return 0.0
    return 100.0 if match.group(1) == 'inf' else float(match.group(1))


def _locate_video(rec_pattern, ref_pattern, frame_count, ref_size, frame_size):
    """Returns the `w:h:x:y` box of the video in the capture.

    Starts from the motion box, which can be off in any direction (static
    bands inside the video, low-motion scenes, a flickering page), then
    moves its edges coarse-to-fine while that improves the match against
    the reference frames: first in large steps on blurred frames with the
    reference aspect locked, then by single pixels at full resolution.
    """
    motion = _motion_box(rec_pattern, frame_count)
    if not motion:
        return None
    mw, mh, mx, my = motion
    ref_w, ref_h = ref_size
    cap_w, cap_h = frame_size

    def fit(w, x, y):
        # Shrink the box, if needed, so it fits the capture at the
        # reference aspect.
        w = min(w, cap_w, 2 * int(cap_h * ref_w / ref_h / 2))
        h = min(cap_h, 2 * round(w * ref_h / ref_w / 2))
        x = min(max(0, x), cap_w - w)
        y = min(max(0, y), cap_h - h)
        return (w, h, x, y)

    tmp = os.path.dirname(rec_pattern)
    rec_clip = os.path.join(tmp, 'rec_match.nut')
    ref_clip = os.path.join(tmp, 'ref_match.nut')
    _gray_clip(rec_pattern, frame_count, rec_clip)
    _gray_clip(ref_pattern, frame_count, ref_clip)

    h = fit(mw, mx, my)[1]
    scores = {}

    def score(box, size):
        if (box, size) not in scores:
            scores[box, size] = _match_psnr(rec_clip, ref_clip, box, size)
        return scores[box, size]

    def valid(box):
        w, h, x, y = box
        return (
            w >= 16
            and h >= 16
            and x >= 0
            and y >= 0
            and x + w <= cap_w
            and y + h <= cap_h
        )

    def descend(best, steps, size, lock_aspect):
        """Moves one edge at a time while that improves the match."""
        for step in steps:
            for _ in range(_MAX_PASSES):
                start = best
                for i in (0, 2, 3) if lock_aspect else (0, 1, 2, 3):
                    for delta in (-step, step):
                        cand = list(best)
                        cand[i] += delta
                        if lock_aspect:
                            cand = list(fit(cand[0], cand[2], cand[3]))
                        cand = tuple(cand)
                        if valid(cand) and score(cand, size) > score(
                            best, size
                        ):
                            best = cand
                if best == start:
                    break
        return best

    # Start from the motion box. Keep its shape if it is already close to
    # the reference aspect (the displayed picture is rarely exactly that
    # aspect); otherwise try sizing it from its width and from its height,
    # since low-motion scenes can shrink either one.
    if abs(mh - h) <= _ASPECT_SLACK:
        best = (mw, mh, mx, my)
    else:
        starts = [fit(mw, mx, my)]
        by_height = 2 * round(mh * ref_w / ref_h / 2)
        if 16 <= by_height <= cap_w:
            starts.append(fit(by_height, mx, my))
        starts = [b for b in starts if valid(b)]
        if not starts:
            return None
        best = max(starts, key=lambda b: score(b, _COARSE_SIZE))
    # Coarse, blurred steps keep the search out of local maxima while the
    # motion box can be far off (low-motion clips, flickering pages).
    best = descend(best, _COARSE_STEPS, _COARSE_SIZE, lock_aspect=True)
    best = descend(best, _FINE_STEPS, _NATIVE, lock_aspect=False)
    return '{}:{}:{}:{}'.format(*best)


def _frame_size(png_path):
    stderr = _run_ffmpeg(['-i', png_path, '-f', 'null', '-'])
    match = re.search(r', (\d{2,5})x(\d{2,5})[, ]', stderr)
    if not match:
        raise RuntimeError(f'Could not read the frame size of {png_path}.')
    return int(match.group(1)), int(match.group(2))


def measure(recorded_path, original_path, stats_dir, samples=DEFAULT_SAMPLES):
    """Returns {'psnr': float, 'ssim': float, 'frames': int, 'crop': str}.

    Returns None if the stats files give no usable frame pairs.

    Raises:
        RuntimeError: ffmpeg failed or the video area was not found.
    """
    pairs = aligned_frame_pairs(stats_dir, samples)
    if not pairs:
        logging.warning('No barcode-aligned frame pairs in %s.', stats_dir)
        return None
    with tempfile.TemporaryDirectory(prefix='aligned_quality_') as tmp:
        rec_pattern = os.path.join(tmp, 'rec_%04d.png')
        ref_pattern = os.path.join(tmp, 'ref_%04d.png')
        _extract_frames(recorded_path, [p[0] for p in pairs], rec_pattern)
        _extract_frames(original_path, [p[1] for p in pairs], ref_pattern)
        width, height = _frame_size(ref_pattern % 1)
        crop = _locate_video(
            rec_pattern,
            ref_pattern,
            len(pairs),
            (width, height),
            _frame_size(rec_pattern % 1),
        )
        if not crop:
            raise RuntimeError('Could not find the video area in the capture.')
        stderr = _run_ffmpeg(
            [
                '-i',
                rec_pattern,
                '-i',
                ref_pattern,
                '-lavfi',
                f'[0:v]crop={crop},scale={width}:{height}:flags=bicubic,'
                'format=yuv420p,split[r1][r2];'
                '[1:v]format=yuv420p,split[o1][o2];'
                '[r1][o1]psnr;[r2][o2]ssim',
                '-f',
                'null',
                '-',
            ]
        )
    psnr = re.search(r'PSNR .*average:(\d+(?:\.\d+)?|inf)', stderr)
    ssim = re.search(r'SSIM .*All:(\d+(?:\.\d+)?)', stderr)
    if not psnr or not ssim:
        raise RuntimeError(f'Could not parse PSNR/SSIM: {stderr[-2000:]}')
    return {
        'psnr': 100.0 if psnr.group(1) == 'inf' else float(psnr.group(1)),
        'ssim': float(ssim.group(1)),
        'frames': len(pairs),
        'crop': crop,
    }
