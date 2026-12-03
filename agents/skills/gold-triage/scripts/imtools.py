# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Shared helpers for the gold-triage scripts (ImageMagick 6/7, diffs)."""

import os
import re
import shutil
import subprocess
import sys

_MAGICK = shutil.which("magick")


def im(tool, *args):
    """Returns argv for an ImageMagick tool, preferring IM7 `magick`.

    tool is one of "convert", "identify", "compare".
    """
    if _MAGICK:
        if tool == "convert":
            return [_MAGICK, *args]
        return [_MAGICK, tool, *args]
    found = shutil.which(tool)
    if not found:
        sys.exit(f"ImageMagick ({tool!r} or 'magick') not found on PATH")
    return [found, *args]


def run(argv, check=True):
    """Runs argv; returns (stdout, stderr).

    `compare` exits 1 when images differ, so 1 is only accepted for compare.
    """
    p = subprocess.run(argv, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    is_compare = any(
        os.path.splitext(os.path.basename(a))[0].lower() == "compare"
        for a in argv[:2]
    )
    ok = (0, 1) if is_compare else (0,)
    if check and p.returncode not in ok:
        raise subprocess.CalledProcessError(
            p.returncode, argv, p.stdout, p.stderr
        )
    return p.stdout.decode().strip(), p.stderr.decode().strip()


def dims(path):
    if not os.path.isfile(path):
        raise FileNotFoundError(path)
    out, err = run(im("identify", "-format", "%w %h", path + "[0]"))
    try:
        w, h = out.split()
    except ValueError:
        raise ValueError(f"cannot read image size of {path}: {err}")
    return int(w), int(h)


def parse_geometry(geom):
    """Parses WxH+X+Y into (w, h, x, y) ints, or None."""
    m = re.match(r"^(\d+)x(\d+)\+(-?\d+)\+(-?\d+)$", geom or "")
    if not m:
        return None
    rw, rh, rx, ry = (int(v) for v in m.groups())
    if rw == 0 or rh == 0:
        return None
    return rw, rh, rx, ry


def bbox(path):
    """Bounding box (WxH+X+Y) of non-transparent pixels.

    Opaque images (most CI screenshots) return the full canvas, as does an
    image that is completely transparent.
    """
    try:
        w, h = dims(path)
        out, _ = run(im("identify", "-format", "%[opaque]", path))
        if out.strip().lower() == "true":
            return f"{w}x{h}+0+0"
        # Add a 1 px black border around the extracted alpha mask so `%@`
        # always trims against transparent (black) corners even when opaque
        # UI touches the top corners.
        out, _ = run(
            im(
                "convert",
                path,
                "-alpha",
                "extract",
                "-bordercolor",
                "black",
                "-border",
                "1",
                "-format",
                "%@",
                "info:",
            )
        )
        parsed = parse_geometry(out)
        if not parsed:
            return f"{w}x{h}+0+0"
        rw, rh, rx, ry = parsed
        return f"{rw}x{rh}+{rx - 1}+{ry - 1}"
    except subprocess.CalledProcessError:
        return "n/a"


def font_args():
    """Label font args, only if DejaVu-Sans-Bold is available."""
    try:
        out, _ = run(im("convert", "-list", "font"))
        if "DejaVu-Sans-Bold" in out:
            return ["-font", "DejaVu-Sans-Bold"]
    except (subprocess.CalledProcessError, FileNotFoundError):
        pass
    return []


def pad_top(src, w, h, dst):
    """Pads src to w x h, anchored top-center, with transparent RGBA pixels."""
    run(
        im(
            "convert",
            src,
            "-alpha",
            "set",
            "-background",
            "none",
            "-gravity",
            "North",
            "-extent",
            f"{w}x{h}",
            f"PNG32:{dst}",
        )
    )


def ae(a, b, out="null:"):
    """Returns ImageMagick's AE pixel count (differing pixels, 1% fuzz)."""
    _, err = run(
        im(
            "compare",
            "-alpha",
            "set",
            "-metric",
            "AE",
            "-fuzz",
            "1%",
            a,
            b,
            out,
        )
    )
    return err.split()[0] if err else "0"


def zoom_region(region, w, h, margin=20, target=600, max_zoom=8):
    """Returns (crop geometry, zoom factor) for a changed region.

    The crop is the region plus a margin, clipped to the w x h canvas; the
    zoom makes the crop about `target` px wide, between 1x and max_zoom.
    """
    rw, rh, rx, ry = region
    x0, y0 = max(0, rx - margin), max(0, ry - margin)
    x1, y1 = min(w, rx + rw + margin), min(h, ry + rh + margin)
    cw, ch = x1 - x0, y1 - y0
    return f"{cw}x{ch}+{x0}+{y0}", max(1, min(max_zoom, target // cw))


def exact_diff(pos_pad, unt_pad, workdir, prefix=""):
    """Finds every pixel that differs in RGB or alpha (no fuzz).

    The 1% fuzz diff hides small color or shadow alpha changes (e.g.
    anti-aliasing), even though Gold sees a different digest. Returns a dict
    with: count (pixels whose RGBA differs at all), max_delta (largest channel
    difference, 0-255), region (WxH+X+Y of the changed pixels, or None),
    overlay (the untriaged image dimmed, changed pixels in red and the region
    boxed in yellow), and zoom (crop geometry and factor, plus zoomed
    pos/unt/mask crops of the region), or None for the images when nothing
    changed.
    """
    w, h = dims(unt_pad)
    diff_gray = os.path.join(workdir, f"{prefix}exact_gray.png")
    mask = os.path.join(workdir, f"{prefix}exact_mask.png")
    run(
        im(
            "convert",
            pos_pad,
            unt_pad,
            "-background",
            "black",
            "-alpha",
            "background",
            "-alpha",
            "set",
            "-channel",
            "RGBA",
            "-compose",
            "difference",
            "-composite",
            "-separate",
            "+channel",
            "-evaluate-sequence",
            "max",
            diff_gray,
        )
    )
    out, _ = run(
        im("convert", diff_gray, "-format", "%[fx:round(maxima*255)]", "info:")
    )
    max_delta = int(float(out or 0))
    run(im("convert", diff_gray, "-threshold", "0", mask))
    out, _ = run(
        im("convert", mask, "-format", "%[fx:round(mean*w*h)]", "info:")
    )
    count = int(float(out or 0))
    result = {
        "count": count,
        "max_delta": max_delta,
        "region": None,
        "overlay": None,
        "zoom": None,
    }
    if not count:
        return result
    # Trim needs a uniform border; a 1 px black border guarantees one.
    out, _ = run(
        im(
            "convert",
            mask,
            "-bordercolor",
            "black",
            "-border",
            "1",
            "-format",
            "%@",
            "info:",
        )
    )
    region = parse_geometry(out)
    if region:
        rw, rh, rx, ry = region
        region = (rw, rh, rx - 1, ry - 1)  # Undo the border offset.
    else:
        region = (w, h, 0, 0)
    rw, rh, rx, ry = region
    result["region"] = f"{rw}x{rh}+{rx}+{ry}"

    red_mask = [
        "(",
        mask,
        "-colorspace",
        "sRGB",
        "-type",
        "TrueColor",
        "-fill",
        "red",
        "-opaque",
        "white",
        "-transparent",
        "black",
        ")",
    ]
    overlay = os.path.join(workdir, f"{prefix}exact_overlay.png")
    run(
        im(
            "convert",
            unt_pad,
            "-background",
            "#1e293b",
            "-flatten",
            "-fill",
            "black",
            "-colorize",
            "70%",
            "(",
            mask,
            # Thicken single changed pixels so they survive downscaling.
            "-morphology",
            "Dilate",
            "Disk:3",
            "-colorspace",
            "sRGB",
            "-type",
            "TrueColor",
            "-fill",
            "red",
            "-opaque",
            "white",
            "-transparent",
            "black",
            ")",
            "-composite",
            "-fill",
            "none",
            "-stroke",
            "yellow",
            "-strokewidth",
            "3",
            "-draw",
            f"rectangle {max(0, rx - 6)},{max(0, ry - 6)} "
            f"{min(w - 1, rx + rw + 5)},{min(h - 1, ry + rh + 5)}",
            overlay,
        )
    )
    result["overlay"] = overlay

    crop, factor = zoom_region(region, w, h)
    zoom = {"crop": crop, "factor": factor}
    for name, src in (("pos", pos_pad), ("unt", unt_pad)):
        dst = os.path.join(workdir, f"{prefix}zoom_{name}.png")
        run(
            im(
                "convert",
                src,
                "-crop",
                crop,
                "+repage",
                "-scale",
                f"{factor * 100}%",
                dst,
            )
        )
        zoom[name] = dst
    dst = os.path.join(workdir, f"{prefix}zoom_mask.png")
    run(
        im(
            "convert",
            "-size",
            f"{w}x{h}",
            "xc:black",
            *red_mask,
            "-composite",
            "-crop",
            crop,
            "+repage",
            "-scale",
            f"{factor * 100}%",
            dst,
        )
    )
    zoom["mask"] = dst
    result["zoom"] = zoom
    return result


def diff_metrics(pos, unt, workdir, prefix="", diff_out=None):
    """Compares two images; writes padded copies and a diff into workdir.

    Returns a dict with: size (WxH of the padded canvas), top_ae (AE of the
    top-aligned images), content_ae (AE of the images cropped to their
    non-transparent bboxes, or None if the bbox sizes differ or are unknown),
    pos_pad, unt_pad and diff (paths), and exact (see exact_diff()).
    """
    w1, h1 = dims(pos)
    w2, h2 = dims(unt)
    w, h = max(w1, w2), max(h1, h2)
    pos_pad = os.path.join(workdir, f"{prefix}pos_pad.png")
    unt_pad = os.path.join(workdir, f"{prefix}unt_pad.png")
    if (w1, h1) == (w2, h2):
        # Same size: compare the originals directly.
        shutil.copyfile(pos, pos_pad)
        shutil.copyfile(unt, unt_pad)
    else:
        pad_top(pos, w, h, pos_pad)
        pad_top(unt, w, h, unt_pad)
    diff = diff_out or os.path.join(workdir, f"{prefix}diff.png")
    top_ae = ae(pos_pad, unt_pad, diff)

    content_ae = None
    b1, b2 = bbox(pos), bbox(unt)
    full = f"{w}x{h}+0+0"
    if (w1, h1) == (w2, h2) and b1 == b2 == full:
        content_ae = top_ae  # No transparent margins: same comparison.
    elif "n/a" not in (b1, b2) and b1.split("+")[0] == b2.split("+")[0]:
        c1 = os.path.join(workdir, f"{prefix}c1.png")
        c2 = os.path.join(workdir, f"{prefix}c2.png")
        try:
            run(im("convert", pos, "-crop", b1, "+repage", c1))
            run(im("convert", unt, "-crop", b2, "+repage", c2))
            content_ae = ae(c1, c2)
        except subprocess.CalledProcessError:
            content_ae = None
    return {
        "size": f"{w}x{h}",
        "top_ae": top_ae,
        "content_ae": content_ae,
        "pos_pad": pos_pad,
        "unt_pad": unt_pad,
        "diff": diff,
        "pos_bbox": b1,
        "unt_bbox": b2,
        "exact": exact_diff(pos_pad, unt_pad, workdir, prefix),
    }
