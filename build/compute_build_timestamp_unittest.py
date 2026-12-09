#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for compute_build_timestamp.py."""

import contextlib
import datetime
import doctest
import io
import unittest

import compute_build_timestamp


class ComputeBuildTimestampTest(unittest.TestCase):
    def test_get_first_sunday_of_month(self):
        self.assertEqual(
            compute_build_timestamp.GetFirstSundayOfMonth(2016, 2), 7
        )
        self.assertEqual(
            compute_build_timestamp.GetFirstSundayOfMonth(2016, 3), 6
        )
        self.assertEqual(
            compute_build_timestamp.GetFirstSundayOfMonth(2000, 1), 2
        )

    def test_get_unofficial_build_date(self):
        self.assertEqual(
            compute_build_timestamp.GetUnofficialBuildDate(
                datetime.datetime(2016, 2, 6, 1, 2, 3)
            ),
            datetime.datetime(2016, 1, 3, 5, 0),
        )
        self.assertEqual(
            compute_build_timestamp.GetUnofficialBuildDate(
                datetime.datetime(2016, 2, 7, 5)
            ),
            datetime.datetime(2016, 2, 7, 5, 0),
        )
        self.assertEqual(
            compute_build_timestamp.GetUnofficialBuildDate(
                datetime.datetime(2016, 2, 8, 5)
            ),
            datetime.datetime(2016, 2, 7, 5, 0),
        )

    def test_doctests(self):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            results = doctest.testmod(compute_build_timestamp)
        self.assertGreater(results.attempted, 0)
        self.assertEqual(results.failed, 0, output.getvalue())


if __name__ == '__main__':
    unittest.main()
