#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for result_links.py (no network access)."""

import io
import os
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import result_links  # noqa: E402

TEST = "Suite.NightModeEnabled-foo.rev_5"
DIGEST = "41f67ceecab418a9d7c85832dc50c4b2"
QUERY = (
    f"detail?grouping=name%3D{TEST}%26source_type%3Dandroid-render-tests"
    f"&digest={DIGEST}"
)
# Same shape as the harness output: unquoted hrefs, two Gold links, logcat.
SUMMARY = (
    '<ul><li><a target="_blank" href=https://chrome-gold.skia.org/'
    f"{QUERY}>Internal link</a></li>\n"
    '<li><a target="_blank" href=https://chrome-public-gold.skia.org/'
    f"{QUERY}>Public link</a></li>\n"
    '<li><a target="_blank" href=https://luci-logdog.appspot.com/v/?s=x'
    "&format=logcat>logcat</a></li></ul>"
)


def result(
    name,
    status="FAIL",
    summary=SUMMARY,
    build_id=None,
    test_id="id#method",
    exonerated=False,
):
    r = {
        "name": name,
        "testId": test_id,
        "status": status,
        "summaryHtml": summary,
    }
    if build_id:
        r["_build_id"] = build_id
    if exonerated:
        r["_exonerated"] = True
    return r


class ParseGoldLinkTest(unittest.TestCase):
    def test_public(self):
        self.assertEqual(
            result_links.parse_gold_link(
                f"https://chrome-public-gold.skia.org/{QUERY}"
            ),
            ("public", TEST, "android-render-tests", DIGEST),
        )

    def test_internal_with_public_substring_in_test_name(self):
        q = (
            "detail?grouping=name%3DSuite.my-public-view%26"
            f"source_type%3Dandroid-render-tests&digest={DIGEST}"
        )
        self.assertEqual(
            result_links.parse_gold_link(f"https://chrome-gold.skia.org/{q}")[
                0
            ],
            "internal",
        )

    def test_html_escaped_ampersand(self):
        url = f"https://chrome-gold.skia.org/{QUERY}".replace("&", "&amp;")
        self.assertEqual(
            result_links.parse_gold_link(url)[0:2], ("internal", TEST)
        )

    def test_not_gold(self):
        self.assertIsNone(
            result_links.parse_gold_link("https://luci-logdog.appspot.com/v/")
        )
        self.assertIsNone(
            result_links.parse_gold_link(
                "https://chrome-gold.skia.org/detail?digest=" + DIGEST
            )
        )

    def test_parse_gold_cl_and_strip(self):
        self.assertEqual(
            result_links.parse_gold_cl(
                "https://chrome-gold.skia.org/cl/gerrit/8723348"
            ),
            ("8723348", "gerrit"),
        )
        cl_url = (
            f"https://chrome-gold.skia.org/{QUERY}"
            "&changelist_id=8723348&crs=gerrit"
        )
        self.assertEqual(
            result_links.parse_gold_cl(cl_url), ("8723348", "gerrit")
        )
        self.assertEqual(
            result_links.strip_cl_query(cl_url),
            f"https://chrome-gold.skia.org/{QUERY}",
        )


class CollectTest(unittest.TestCase):
    def test_merges_results_of_same_digest(self):
        images = result_links.collect(
            [result("r1", build_id="100"), result("r2", build_id="200")]
        )
        self.assertEqual(len(images), 1)
        img = images[0]
        self.assertEqual(
            (img["test"], img["corpus"], img["digest"]),
            (TEST, "android-render-tests", DIGEST),
        )
        self.assertEqual(img["results"], ["r1", "r2"])
        self.assertEqual(img["builds"], ["100", "200"])
        self.assertEqual(sorted(img["links"]), ["internal", "public"])

    def test_skips_non_failures(self):
        self.assertEqual(
            result_links.collect([result("r1", status="PASS")]), []
        )

    def test_quoted_href(self):
        summary = SUMMARY.replace(
            "href=https://chrome-public-gold.skia.org/" + QUERY,
            f'href="https://chrome-public-gold.skia.org/{QUERY}"',
        )
        images = result_links.collect([result("r1", summary=summary)])
        self.assertIn("public", images[0]["links"])

    def test_read_head_and_tail_keeps_tail_beyond_256k(self):
        payload = b"x" * 500000 + b"\nTAIL_MARKER"
        text = result_links.read_head_and_tail(io.BytesIO(payload))
        self.assertIn("TAIL_MARKER", text)

    @mock.patch.object(result_links, "prpc_call", return_value={})
    def test_fetch_result_artifacts_scopes_to_task_invocations(self, prpc_mock):
        result_links.fetch_result_artifacts(
            ["111", "222"],
            [
                "invocations/task-chromium-swarm.appspot.com-aa1/"
                "tests/t/results/1",
                "invocations/task-chromium-swarm.appspot.com-bb2/"
                "tests/t/results/2",
            ],
        )
        req = prpc_mock.call_args[0][2]
        self.assertEqual(
            req["invocations"],
            [
                "invocations/task-chromium-swarm.appspot.com-aa1",
                "invocations/task-chromium-swarm.appspot.com-bb2",
            ],
        )
        self.assertFalse(req["predicate"]["followEdges"]["includedInvocations"])

    def test_gtest_pixeltest_snippet_artifact_fallback(self):
        r = result(
            "invocations/task-chromium-swarm.appspot.com-abc1/"
            "tests/t/results/1",
            summary='<p><text-artifact artifact-id="snippet" /></p>',
        )
        pixel_query = (
            "detail?grouping=name%3DBrowserUi.Invoke%26source_type%3D"
            f"gtest-pixeltests&digest={DIGEST}&changelist_id=999&crs=gerrit"
        )
        snippet = (
            "Untriaged or negative image: "
            f"https://chrome-gold.skia.org/{pixel_query}\n"
            "For committers not using @google.com account, triage using the "
            f"following link: https://chrome-public-gold.skia.org/{pixel_query}"
        )
        images = result_links.collect(
            [r], artifact_fetcher=lambda _names: {r["name"]: snippet}
        )
        self.assertEqual(len(images), 1)
        self.assertEqual(images[0]["corpus"], "gtest-pixeltests")
        self.assertEqual(images[0]["cl"], "999")
        self.assertEqual(sorted(images[0]["links"]), ["internal", "public"])

    def test_multi_cl_or_exonerated_clears_single_cl_pinning(self):
        r1 = result(
            "r1",
            summary=(
                f"<a href=https://chrome-gold.skia.org/{QUERY}"
                "&changelist_id=1001&crs=gerrit>i</a> "
                f"<a href=https://chrome-public-gold.skia.org/{QUERY}"
                "&changelist_id=1001&crs=gerrit>p</a>"
            ),
            exonerated=True,
        )
        r2 = result(
            "r2",
            summary=(
                f"<a href=https://chrome-gold.skia.org/{QUERY}"
                "&changelist_id=1002&crs=gerrit>i</a>"
            ),
        )
        images = result_links.collect([r1, r2])
        self.assertEqual(len(images), 1)
        img = images[0]
        self.assertNotIn("cl", img)
        self.assertTrue(img["exonerated"])
        self.assertEqual(img["cls"], ["1001", "1002"])
        for link in img["links"].values():
            self.assertNotIn("changelist_id=", link)

    def test_android_tryjob_swarming_stdout_fallback(self):
        r_gold = result(
            "invocations/task-chromium-swarm.appspot.com-7bc0bbf741462911/"
            "tests/render/results/1",
            summary=(
                "<a href=https://chrome-gold.skia.org/cl/gerrit/8723348>i</a> "
                "<a href=https://chrome-public-gold.skia.org/cl/gerrit/8723348>"
                "p</a>"
            ),
        )
        r_other = result(
            "invocations/task-chromium-swarm.appspot.com-other999/"
            "tests/unrelated/results/1",
            summary='<a href="https://luci-logdog.appspot.com/v/?s=x">log</a>',
        )
        stdout_calls = []

        def fake_stdout(host, task_id):
            stdout_calls.append((host, task_id))
            return (
                "Untriaged or negative image: https://chrome-gold.skia.org/"
                f"{QUERY}&changelist_id=8723348&crs=gerrit\n"
                "Untriaged or negative image: https://chrome-gold.skia.org/"
                "detail?grouping=name%3DOtherTest%26source_type%3D"
                "android-render-tests&digest=00000000000000000000000000000000"
            )

        images = result_links.collect(
            [r_gold, r_other],
            artifact_fetcher=lambda _names: {
                r_gold["name"]: (
                    f"Skia Gold reported failure for RenderTest {TEST}. "
                    "See RENDER_TESTS.md for how to fix this failure."
                ),
                r_other["name"]: "java.lang.AssertionError: unrelated failure",
            },
            stdout_fetcher=fake_stdout,
        )
        self.assertEqual(
            stdout_calls, [("chromium-swarm.appspot.com", "7bc0bbf741462911")]
        )
        self.assertEqual(len(images), 1)
        self.assertEqual(images[0]["test"], TEST)
        self.assertEqual(images[0]["digest"], DIGEST)
        self.assertEqual(images[0]["cl"], "8723348")
        self.assertEqual(sorted(images[0]["links"]), ["internal", "public"])

    def test_gpu_tryjob_matches_by_test_id_leaf_and_ignores_unrelated(self):
        cl_summary = (
            "<a href=https://chrome-gold.skia.org/cl/gerrit/8723348>i</a> "
            "<a href=https://chrome-public-gold.skia.org/cl/gerrit/8723348>"
            "p</a>"
        )
        r1 = result(
            "invocations/task-chromium-swarm.appspot.com-abc999/"
            "tests/t1/results/1",
            summary=cl_summary,
            test_id="ninja://chrome/test:gpu/PixelIntegrationTest.Pixel_RedBox",
        )
        r2 = result(
            "invocations/task-chromium-swarm.appspot.com-abc999/"
            "tests/t2/results/1",
            summary=cl_summary,
            test_id=(
                "ninja://chrome/test:gpu/PixelIntegrationTest.Pixel_BlueBox"
            ),
        )
        d2 = "11111111111111111111111111111111"
        stdout = (
            "Untriaged or negative image: https://chrome-gold.skia.org/detail?"
            "grouping=name%3DPixel_RedBox_v1%26source_type%3Dchrome-gpu"
            f"&digest={DIGEST}\n"
            "Untriaged or negative image: https://chrome-gold.skia.org/detail?"
            "grouping=name%3DPixel_BlueBox%26source_type%3Dchrome-gpu"
            f"&digest={d2}\n"
            "Untriaged or negative image: https://chrome-gold.skia.org/detail?"
            "grouping=name%3DIgnoredTest%26source_type%3Dchrome-gpu&"
            "digest=22222222222222222222222222222222\n"
        )
        images = result_links.collect(
            [r1, r2],
            artifact_fetcher=lambda _names: {},
            stdout_fetcher=lambda _h, _t: stdout,
        )
        self.assertEqual(
            [img["test"] for img in images],
            ["Pixel_BlueBox", "Pixel_RedBox_v1"],
        )

    def test_flaky_retry_marks_flaky_and_clears_single_cl(self):
        url_cl = (
            "https://chrome-gold.skia.org/detail?"
            "grouping=name%3DT%26source_type%3Dc"
            f"&digest={DIGEST}&changelist_id=8811241&crs=gerrit"
        )
        r_fail = result("r1", summary=url_cl, test_id="t1")
        r_fail["_build_id"] = "100"
        r_pass = result("r2", status="PASS", summary="", test_id="t1")
        r_pass["_build_id"] = "100"
        images = result_links.collect([r_fail, r_pass])
        self.assertTrue(images[0].get("flaky"))
        self.assertNotIn("cl", images[0])
        self.assertEqual(images[0]["cls"], ["8811241"])
        self.assertNotIn("changelist_id", images[0]["links"]["internal"])

    def test_multi_variant_flake_and_exoneration_do_not_bleed(self):
        d2 = "11111111111111111111111111111111"
        url_a = (
            "https://chrome-gold.skia.org/detail?"
            "grouping=name%3DT_A%26source_type%3Dc"
            f"&digest={DIGEST}&changelist_id=8811241&crs=gerrit"
        )
        url_b = (
            "https://chrome-gold.skia.org/detail?"
            "grouping=name%3DT_B%26source_type%3Dc"
            f"&digest={d2}&changelist_id=8811241&crs=gerrit"
        )
        r_a_fail = {
            **result("r1", summary=url_a, test_id="t1"),
            "_build_id": "100",
            "variantHash": "varA",
        }
        r_a_pass = {
            **result("r2", status="PASS", summary="", test_id="t1"),
            "_build_id": "100",
            "variantHash": "varA",
        }
        r_b_fail = {
            **result("r3", summary=url_b, test_id="t1"),
            "_build_id": "100",
            "variantHash": "varB",
        }
        images = {
            img["test"]: img
            for img in result_links.collect([r_a_fail, r_a_pass, r_b_fail])
        }
        self.assertTrue(images["T_A"].get("flaky"))
        self.assertNotIn("cl", images["T_A"])
        self.assertFalse(images["T_B"].get("flaky"))
        self.assertEqual(images["T_B"]["cl"], "8811241")

        # Exoneration on varA must not exonerate varB of the same testId.
        pages = [
            {
                "testExonerations": [
                    {"testId": "t1", "variantHash": "varA"},
                ]
            },
            {
                "testResults": [
                    {"testId": "t1", "variantHash": "varA", "status": "FAIL"},
                    {"testId": "t1", "variantHash": "varB", "status": "FAIL"},
                ]
            },
        ]
        with mock.patch.object(result_links, "prpc_call", side_effect=pages):
            res = result_links.query_results("100")
        by_var = {r["variantHash"]: r for r in res}
        self.assertTrue(by_var["varA"].get("_exonerated"))
        self.assertFalse(by_var["varB"].get("_exonerated"))


if __name__ == "__main__":
    unittest.main()
