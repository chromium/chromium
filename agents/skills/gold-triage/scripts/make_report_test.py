#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for make_report.py."""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_report  # noqa: E402


def sample_entry(
    same_dims=True, positive="1" * 32, content_ae="0", ae="0", **extra
):
    return {
        "test": "Suite.Test.rev_1",
        "untriaged": "0" * 32,
        "positive": positive,
        "corpus": "android-render-tests",
        "untriaged_label": "untriaged",
        "positive_label": "positive",
        "unt_url": "https://example.com/u?a=1&b=2",
        "pos_url": "https://example.com/p?a=1&b=2",
        "pos_dims": "100x80" if positive else "-",
        "unt_dims": "100x80" if same_dims else "100x90",
        "pos_bbox": "100x80+0+0",
        "unt_bbox": "100x80+0+0",
        "ae": ae if positive else "-",
        "content_ae": content_ae if positive else "-",
        "exact": {"count": 0, "max_delta": 0, "region": None, "zoom": None},
        "max_h": 80 if same_dims else 90,
        "same_dims": same_dims,
        "pos_b64": "data:image/png;base64,POS_ORIG",
        "unt_b64": "data:image/png;base64,UNT_ORIG",
        "diff_b64": "data:image/png;base64,DIFF",
        "pos_pad_b64": "" if same_dims else "data:image/png;base64,POS_PAD",
        "unt_pad_b64": "" if same_dims else "data:image/png;base64,UNT_PAD",
        "overlay_b64": "",
        "zoom_b64": {},
        **extra,
    }


class MakeReportTest(unittest.TestCase):
    def test_same_dims_embeds_each_png_once_and_wraps_flick_in_col(self):
        html_out = make_report.render([sample_entry(same_dims=True)], "Title")
        self.assertEqual(html_out.count("POS_ORIG"), 1)
        self.assertEqual(html_out.count("UNT_ORIG"), 1)
        self.assertIn("data-same=1", html_out)
        # .flick must sit inside .col so setScale() scales its <img> children.
        self.assertIn(
            "<div class='imgs flk' style='display:none'>"
            "<div class='col u'><div class=lbl>UNTRIAGED</div>"
            "<div class=flick",
            html_out,
        )
        self.assertIn("href='https://example.com/u?a=1&amp;b=2'", html_out)

    def test_different_dims_embeds_padded_flicker_images(self):
        html_out = make_report.render([sample_entry(same_dims=False)], "Title")
        self.assertEqual(html_out.count("POS_ORIG"), 1)
        self.assertEqual(html_out.count("UNT_ORIG"), 1)
        self.assertEqual(html_out.count("POS_PAD"), 1)
        self.assertEqual(html_out.count("UNT_PAD"), 1)
        self.assertNotIn("data-same=1", html_out)

    def test_no_positive_embeds_untriaged_once_and_omits_px_suffix(self):
        html_out = make_report.render([sample_entry(positive=None)], "Title")
        self.assertEqual(html_out.count("UNT_ORIG"), 1)
        self.assertIn("class=reuse-u", html_out)
        self.assertNotIn("- px", html_out)

    def test_metadata_formats_im7_ae_and_missing_content_ae(self):
        entry = sample_entry(ae="1.28219e+06 (0.618)", content_ae=None)
        html_out = make_report.render([entry], "Title")
        self.assertIn(
            "<span>Diff (top-aligned)</span><span>1,282,190 px</span>",
            html_out,
        )
        self.assertIn(
            "<span>Diff (content-aligned)</span><span>bbox sizes differ</span>",
            html_out,
        )

    def test_detail_url_includes_cl_when_given(self):
        url = make_report.detail_url("Suite.Test", "c", "a" * 32, cl=8723348)
        self.assertIn("changelist_id=8723348&crs=gerrit", url)

    def test_flaky_and_not_at_head_render_warnings(self):
        entry = sample_entry(flaky=True, at_head=False)
        html_out = make_report.render([entry], "Title")
        self.assertIn("FLAKY: test also passed on retry", html_out)
        self.assertIn("NOT AT HEAD: main-branch trace moved", html_out)


if __name__ == "__main__":
    unittest.main()
