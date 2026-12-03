#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Compare a positive and an untriaged Gold image.

Prints dimensions, non-transparent bounding boxes, top-aligned AE,
content-aligned AE (each image cropped to its bbox, when bbox sizes match),
and the exact diff: how many pixels changed at all, by how much, and where.

  compare_pair.py pos.png unt.png
  compare_pair.py pos.png unt.png --diff-out diff.png --composite cmp.png
"""

import argparse
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from imtools import diff_metrics, dims, font_args, im, run  # noqa: E402


def label(text, color, w, dst):
    run(
        im(
            "convert",
            "-size",
            f"{w}x60",
            "-background",
            "#1e293b",
            "-fill",
            color,
            "-gravity",
            "center",
            *font_args(),
            "-pointsize",
            "28",
            f"label:{text}",
            dst,
        )
    )


def main():
    p = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawTextHelpFormatter
    )
    p.add_argument("positive")
    p.add_argument("untriaged")
    p.add_argument("--diff-out", help="Write the top-aligned diff here")
    p.add_argument(
        "--composite", help="Write a [positive | untriaged | diff] PNG here"
    )
    p.add_argument("--width", type=int, default=1620)
    a = p.parse_args()

    with tempfile.TemporaryDirectory(prefix="gold-cmp-") as t:
        w1, h1 = dims(a.positive)
        w2, h2 = dims(a.untriaged)
        m = diff_metrics(a.positive, a.untriaged, t, diff_out=a.diff_out)
        print(f"Positive:  {w1}x{h1}  bbox {m['pos_bbox']}")
        print(f"Untriaged: {w2}x{h2}  bbox {m['unt_bbox']}")
        print(f"Top-aligned AE ({m['size']}, fuzz 1%): {m['top_ae']}")
        if m["content_ae"] is not None:
            print(f"Content-aligned AE: {m['content_ae']}")
        else:
            print("Content-aligned AE: skipped (bbox sizes differ or unknown)")
        ex = m["exact"]
        print(
            f"Exact diff (no fuzz): {ex['count']} px, max channel delta "
            f"{ex['max_delta']}/255, region {ex['region']}"
        )
        W = max(w1, w2)
        pp, up, diff = m["pos_pad"], m["unt_pad"], m["diff"]

        if a.composite:
            cols = []
            for name, src, text, color in (
                ("1", pp, "Positive", "#38bdf8"),
                ("2", up, "Untriaged", "#facc15"),
                ("3", diff, "Diff", "#f87171"),
            ):
                lbl = os.path.join(t, f"l{name}.png")
                col = os.path.join(t, f"c{name}.png")
                label(text, color, W, lbl)
                run(im("convert", lbl, src, "-append", col))
                cols.append(col)
            run(
                im(
                    "convert",
                    *cols,
                    "+append",
                    "-resize",
                    f"{a.width}x",
                    a.composite,
                )
            )
            print(f"Composite: {a.composite}")


if __name__ == "__main__":
    main()
