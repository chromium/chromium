#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for imtools.py."""

import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import imtools  # noqa: E402

# Avoid matching Windows' built-in C:\Windows\System32\convert.exe (NTFS tool).
HAVE_IM = bool(
    shutil.which("magick")
    or (
        sys.platform != "win32"
        and shutil.which("convert")
        and shutil.which("identify")
        and shutil.which("compare")
    )
)


class ParseGeometryTest(unittest.TestCase):
    def test_valid(self):
        self.assertEqual(
            imtools.parse_geometry("54x40+1761+297"), (54, 40, 1761, 297)
        )

    def test_invalid(self):
        for bad in ("", None, "0x0", "0x0+0+0", "54x40", "garbage"):
            self.assertIsNone(imtools.parse_geometry(bad))


class ZoomRegionTest(unittest.TestCase):
    def test_small_region_is_zoomed_and_clipped(self):
        # 54x40 at the right edge of a 1920x1080 canvas.
        crop, factor = imtools.zoom_region((54, 40, 1861, 297), 1920, 1080)
        self.assertEqual(crop, "79x80+1841+277")
        self.assertEqual(factor, 7)

    def test_zoom_is_capped(self):
        _, factor = imtools.zoom_region((1, 1, 500, 500), 1920, 1080)
        self.assertEqual(factor, 8)

    def test_large_region_is_not_shrunk(self):
        crop, factor = imtools.zoom_region((1920, 1080, 0, 0), 1920, 1080)
        self.assertEqual(crop, "1920x1080+0+0")
        self.assertEqual(factor, 1)


class RunTest(unittest.TestCase):
    def test_im6_compare_exit_code_1_is_accepted(self):
        fake = subprocess.CompletedProcess(
            ["/usr/bin/compare", "a.png", "b.png"],
            returncode=1,
            stdout=b"",
            stderr=b"42",
        )
        with (
            mock.patch.object(imtools, "_MAGICK", None),
            mock.patch.object(
                shutil, "which", side_effect=lambda t: f"/usr/bin/{t}"
            ),
            mock.patch.object(subprocess, "run", return_value=fake),
        ):
            argv = imtools.im("compare", "a.png", "b.png")
            self.assertEqual(argv[0], "/usr/bin/compare")
            self.assertEqual(imtools.run(argv), ("", "42"))

    def test_non_compare_exit_code_1_raises(self):
        fake = subprocess.CompletedProcess(
            ["/usr/bin/convert", "a.png", "b.png"],
            returncode=1,
            stdout=b"",
            stderr=b"error",
        )
        with mock.patch.object(subprocess, "run", return_value=fake):
            with self.assertRaises(subprocess.CalledProcessError):
                imtools.run(["/usr/bin/convert", "a.png", "b.png"])


@unittest.skipUnless(HAVE_IM, "ImageMagick not installed")
class ExactDiffTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="imtools-test-")
        self.addCleanup(shutil.rmtree, self.dir)

    def image(self, name, *draw, size="100x80", bg="#202020"):
        path = os.path.join(self.dir, name)
        imtools.run(
            imtools.im("convert", "-size", size, f"xc:{bg}", *draw, path)
        )
        return path

    def test_identical(self):
        a = self.image("a.png")
        ex = imtools.exact_diff(a, a, self.dir)
        self.assertEqual((ex["count"], ex["max_delta"]), (0, 0))
        self.assertIsNone(ex["region"])
        self.assertIsNone(ex["zoom"])

    def test_change_below_fuzz_is_found(self):
        a = self.image("a.png")
        # 3x2 pixels at (10, 20), 1/255 brighter: invisible at 1% fuzz.
        b = self.image(
            "b.png", "-fill", "#212020", "-draw", "rectangle 10,20 12,21"
        )
        self.assertEqual(imtools.ae(a, b), "0")
        ex = imtools.exact_diff(a, b, self.dir)
        self.assertEqual(ex["count"], 6)
        self.assertEqual(ex["max_delta"], 1)
        self.assertEqual(ex["region"], "3x2+10+20")
        for key in ("pos", "unt", "mask"):
            self.assertTrue(os.path.isfile(ex["zoom"][key]))
        self.assertTrue(os.path.isfile(ex["overlay"]))

    def test_alpha_only_change_is_found(self):
        a = self.image("a_none.png", bg="none")
        b = self.image(
            "b_shadow.png",
            "-fill",
            "rgba(0,0,0,0.5)",
            "-draw",
            "rectangle 10,10 29,29",
            bg="none",
        )
        ex = imtools.exact_diff(a, b, self.dir)
        self.assertEqual(ex["count"], 400)
        self.assertGreaterEqual(ex["max_delta"], 127)
        self.assertEqual(ex["region"], "20x20+10+10")

    def test_height_mismatch_on_black_pixels_is_detected(self):
        short_black = self.image("b80.png", size="100x80", bg="#000000")
        tall_black = self.image("b100.png", size="100x100", bg="#000000")
        m = imtools.diff_metrics(short_black, tall_black, self.dir)
        self.assertNotEqual(m["top_ae"], "0")
        self.assertEqual(m["exact"]["count"], 2000)
        self.assertEqual(m["exact"]["max_delta"], 255)
        self.assertEqual(m["exact"]["region"], "100x20+0+80")

    def test_bbox_with_top_anchored_opaque_content(self):
        toolbar = os.path.join(self.dir, "toolbar.png")
        imtools.run(
            imtools.im(
                "convert",
                "-size",
                "100x60",
                "xc:white",
                "-background",
                "none",
                "-gravity",
                "North",
                "-extent",
                "100x80",
                toolbar,
            )
        )
        self.assertEqual(imtools.bbox(toolbar), "100x60+0+0")


if __name__ == "__main__":
    unittest.main()
