#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for gold_api.py (no network access)."""

import email.message
import io
import json
import os
import sys
import tempfile
import unittest
from unittest import mock
import urllib.error

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gold_api  # noqa: E402

TEST = "Suite.NightModeDisabled-foo.rev_3"
DIGEST = "0123456789abcdef0123456789abcdef"
DIGEST2 = "fedcba9876543210fedcba9876543210"


class TriagePayloadTest(unittest.TestCase):
    def test_main_baseline(self):
        p = gold_api.triage_deltas_payload(
            [
                {
                    "grouping": gold_api.grouping(TEST, "android-render-tests"),
                    "digest": DIGEST,
                    "label_before": "untriaged",
                    "label_after": "positive",
                }
            ],
            None,
            "gerrit",
        )
        self.assertEqual(
            p,
            {
                "deltas": [
                    {
                        "grouping": {
                            "name": TEST,
                            "source_type": "android-render-tests",
                        },
                        "digest": DIGEST,
                        "label_before": "untriaged",
                        "label_after": "positive",
                    }
                ]
            },
        )

    def test_cl_baseline(self):
        p = gold_api.triage_deltas_payload(
            [
                {
                    "grouping": gold_api.grouping(TEST, "gtest-pixeltests"),
                    "digest": DIGEST,
                    "label_before": "untriaged",
                    "label_after": "negative",
                }
            ],
            1234567,
            "gerrit",
        )
        self.assertEqual(p["changelist_id"], "1234567")
        self.assertEqual(p["crs"], "gerrit")
        self.assertEqual(
            p["deltas"][0]["grouping"]["source_type"], "gtest-pixeltests"
        )


class GetDetailsTest(unittest.TestCase):
    @mock.patch.object(gold_api, "request")
    def test_main_baseline_body(self, req):
        gold_api.get_details("https://h", TEST, DIGEST, "c", False)
        body = req.call_args[0][1]
        self.assertNotIn("changelist_id", body)

    @mock.patch.object(gold_api, "request")
    def test_cl_body(self, req):
        gold_api.get_details(
            "https://h", TEST, DIGEST, "c", False, 42, "gerrit"
        )
        body = req.call_args[0][1]
        self.assertEqual(body["changelist_id"], "42")
        self.assertEqual(body["crs"], "gerrit")

    @mock.patch.object(
        gold_api,
        "request",
        return_value={"digest": {"digest": DIGEST, "status": "positive"}},
    )
    def test_details_cli_passes_cl(self, req):
        with (
            mock.patch.object(
                sys,
                "argv",
                ["gold_api.py", "details", TEST, DIGEST, "--cl", "8723348"],
            ),
            mock.patch("sys.stdout", new_callable=io.StringIO),
        ):
            gold_api.main()
        body = req.call_args[0][1]
        self.assertEqual(body["changelist_id"], "8723348")
        self.assertEqual(body["crs"], "gerrit")

    def test_summarize_details_preserves_fallback_when_empty(self):
        with mock.patch("sys.stderr", new_callable=io.StringIO) as err:
            out = gold_api.summarize_details(
                {"digest": {"digest": "", "test": "", "status": ""}},
                fallback={
                    "test": TEST,
                    "corpus": "gtest-pixeltests",
                    "digest": DIGEST,
                },
            )
        self.assertEqual(out["test"], TEST)
        self.assertEqual(out["digest"], DIGEST)
        self.assertEqual(out["corpus"], "gtest-pixeltests")
        self.assertIsNone(out["status"])
        self.assertIn(TEST, err.getvalue())

    @mock.patch("time.sleep")
    def test_request_retries_5xx_on_details_post_not_triage(self, _sleep):
        hdrs = email.message.Message()
        err502 = urllib.error.HTTPError(
            "https://h/json/v2/details",
            502,
            "Bad Gateway",
            hdrs,
            io.BytesIO(b""),
        )
        ok_resp = mock.MagicMock()
        ok_resp.__enter__.return_value.read.return_value = b'{"ok": true}'
        with mock.patch(
            "urllib.request.urlopen", side_effect=[err502, ok_resp]
        ) as uopen:
            res = gold_api.request(
                "https://h/json/v2/details", payload={"d": 1}, auth=False
            )
        self.assertEqual(res, {"ok": True})
        self.assertEqual(uopen.call_count, 2)

        triage_502 = urllib.error.HTTPError(
            "https://h/json/v3/triage",
            502,
            "Bad Gateway",
            hdrs,
            io.BytesIO(b""),
        )
        with (
            mock.patch(
                "urllib.request.urlopen", side_effect=[triage_502]
            ) as uopen2,
            self.assertRaises(SystemExit),
        ):
            gold_api.request(
                "https://h/json/v3/triage", payload={"deltas": []}, auth=False
            )
        self.assertEqual(uopen2.call_count, 1)


class BatchManifestTest(unittest.TestCase):
    def setUp(self):
        gold_api.get_auth_token.cache_clear()

    def write_manifest(self, data):
        f = tempfile.NamedTemporaryFile(mode="w", suffix=".json", delete=False)
        json.dump(data, f)
        f.close()
        self.addCleanup(os.unlink, f.name)
        return f.name

    def test_load_manifest_accepts_untriaged_or_digest_and_dedupes(self):
        path = self.write_manifest(
            [
                {"test": TEST, "untriaged": DIGEST},
                {"test": TEST, "digest": DIGEST},
                {"test": TEST, "digest": DIGEST2, "corpus": "gtest-pixeltests"},
            ]
        )
        items = gold_api.load_manifest_items(path, "android-render-tests")
        self.assertEqual(len(items), 2)
        self.assertEqual(items[0]["corpus"], "android-render-tests")
        self.assertEqual(items[1]["corpus"], "gtest-pixeltests")

    @mock.patch.object(gold_api, "get_auth_token", return_value="tok")
    @mock.patch.object(gold_api, "get_details")
    def test_batch_triage_skips_already_triaged_and_builds_multi_delta(
        self, details_mock, _tok
    ):
        def fake_details(_host, _test, digest, _corpus, _auth, _cl, _crs):
            status = "positive" if digest == DIGEST else "untriaged"
            return {"digest": {"status": status}}

        details_mock.side_effect = fake_details
        items = [
            {"test": TEST, "corpus": "android-render-tests", "digest": DIGEST},
            {
                "test": TEST,
                "corpus": "android-render-tests",
                "digest": DIGEST2,
            },
        ]
        with mock.patch("sys.stderr", new_callable=io.StringIO) as err:
            payload = gold_api.build_batch_triage_payload(
                "https://h", items, "positive", True, "99", "gerrit"
            )
        self.assertIn(f"Skipping {DIGEST}", err.getvalue())
        self.assertEqual(len(payload["deltas"]), 1)
        self.assertEqual(payload["deltas"][0]["digest"], DIGEST2)
        self.assertEqual(payload["changelist_id"], "99")

    @mock.patch.object(gold_api, "get_auth_token", return_value="tok")
    @mock.patch.object(
        gold_api, "get_details", return_value={"digest": {"status": ""}}
    )
    def test_single_triage_cli_aborts_on_empty_details_status(
        self, _details, _tok
    ):
        with (
            mock.patch.object(
                sys,
                "argv",
                ["gold_api.py", "triage", TEST, DIGEST, "positive", "--yes"],
            ),
            self.assertRaises(SystemExit),
        ):
            gold_api.main()

    def test_refuses_cl_manifest_without_matching_cl_flag(self):
        items = [
            {
                "test": TEST,
                "corpus": "android-render-tests",
                "digest": DIGEST,
                "cl": "8723348",
            }
        ]
        for bad_cl in (None, "1111111"):
            with self.assertRaises(SystemExit):
                gold_api.build_batch_triage_payload(
                    "https://h", items, "positive", False, bad_cl, "gerrit"
                )


class SendTriageTest(unittest.TestCase):
    @mock.patch.object(gold_api, "request")
    @mock.patch.object(gold_api.sys.stdin, "isatty", return_value=False)
    def test_refuses_without_tty_or_yes(self, _isatty, req):
        with self.assertRaises(SystemExit):
            gold_api.send_triage("https://h", {}, assume_yes=False)
        req.assert_not_called()

    @mock.patch.object(gold_api, "request", return_value={"status": "ok"})
    def test_ok_with_yes(self, req):
        self.assertEqual(
            gold_api.send_triage("https://h", {"deltas": []}, True)["status"],
            "ok",
        )
        self.assertTrue(req.call_args[0][0].endswith("/json/v3/triage"))

    @mock.patch.object(
        gold_api, "request", return_value={"status": "conflict", "conflict": {}}
    )
    def test_exits_on_conflict(self, _req):
        with self.assertRaises(SystemExit):
            gold_api.send_triage("https://h", {}, True)


class SummarizeTracesTest(unittest.TestCase):
    def test_reverted_culprit_sets_at_head_false(self):
        traces = {
            "digests": [
                {"digest": DIGEST, "status": "untriaged"},
                {"digest": "b" * 32, "status": "positive"},
            ],
            "traces": [
                {
                    "params": {
                        "model": "sdk_gphone64_x86_64",
                        "sdk_version": "36",
                    },
                    "data": [-1, 0, 0, 0, 1, 1],
                }
            ],
        }
        ts = gold_api.summarize_traces(traces)
        self.assertTrue(ts["on_main"])
        self.assertFalse(ts["at_head"])
        self.assertEqual(
            ts["traces"][0]["recent"],
            ["this", "this", "this", "positive", "positive"],
        )

    def test_flaky_trace_and_ignored_trace_filtering(self):
        traces = {
            "digests": [
                {"digest": DIGEST, "status": "untriaged"},
                {"digest": "b" * 32, "status": "positive"},
            ],
            "traces": [
                {
                    "params": {"model": "sdk_gphone64_x86_64", "ignore": "1"},
                    "data": [0, 0, 0],
                },
                {
                    "params": {"model": "sdk_gphone64_x86_64"},
                    "data": [0, 1, 1, 0],
                },
            ],
        }
        ts = gold_api.summarize_traces(traces)
        self.assertTrue(ts["on_main"])
        self.assertTrue(ts["at_head"])
        self.assertTrue(ts["flaky_on_main"])
        self.assertEqual(len(ts["traces"]), 1)

    def test_monotonic_progression_is_not_flaky(self):
        traces = {
            "digests": [
                {"digest": DIGEST, "status": "untriaged"},
                {"digest": "b" * 32, "status": "positive"},
                {"digest": "c" * 32, "status": "untriaged"},
            ],
            "traces": [
                {
                    "params": {"model": "sdk_gphone64_x86_64"},
                    "data": [1, 2, 0, 0],
                }
            ],
        }
        ts = gold_api.summarize_traces(traces)
        self.assertTrue(ts["on_main"])
        self.assertTrue(ts["at_head"])
        self.assertFalse(ts["flaky_on_main"])
        self.assertEqual(
            ts["traces"][0]["recent"],
            ["positive", "untriaged", "this", "this"],
        )

    def test_cl_only_trace_without_digest_zero_sets_on_main_false(self):
        traces = {
            "digests": [
                {"digest": DIGEST, "status": "untriaged"},
                {"digest": "b" * 32, "status": "positive"},
            ],
            "traces": [
                {
                    "params": {"model": "sdk_gphone64_x86_64"},
                    "data": [1, 1, 1],
                }
            ],
        }
        ts = gold_api.summarize_traces(traces)
        self.assertFalse(ts["on_main"])
        self.assertFalse(ts["at_head"])
        self.assertFalse(ts["flaky_on_main"])


class CheckDigestTest(unittest.TestCase):
    def test_valid(self):
        self.assertEqual(gold_api.check_digest(DIGEST), DIGEST)

    def test_invalid(self):
        for bad in ("", "xyz", DIGEST.upper(), DIGEST + "0", "../etc/passwd"):
            with self.assertRaises(SystemExit):
                gold_api.check_digest(bad)


if __name__ == "__main__":
    unittest.main()
