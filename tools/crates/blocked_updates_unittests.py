#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import tempfile
import textwrap
import unittest

import blocked_updates
from blocked_updates import (
    BlockedUpdate,
    FindBlockedUpdate,
    LoadBlockedUpdates,
    _VersionSpecMatches,
)


class BlockedUpdatesTests(unittest.TestCase):
    def testVersionSpecMatchesEpoch(self):
        self.assertTrue(_VersionSpecMatches('v9', 'zip@9.0.0'))
        self.assertTrue(_VersionSpecMatches('v9', 'zip@9.9.0'))
        self.assertFalse(_VersionSpecMatches('v9', 'zip@8.6.0'))
        self.assertFalse(_VersionSpecMatches('v9', 'zip@10.0.0'))
        self.assertTrue(_VersionSpecMatches('v0_14', 'foo@0.14.0'))
        self.assertTrue(_VersionSpecMatches('v0_14', 'foo@0.14.9'))
        self.assertFalse(_VersionSpecMatches('v0_14', 'foo@0.15.0'))
        self.assertTrue(_VersionSpecMatches('v0_0_3', 'bar@0.0.3'))
        self.assertFalse(_VersionSpecMatches('v0_0_3', 'bar@0.0.4'))
        self.assertTrue(_VersionSpecMatches('v0_0_0', 'bar@0.0.0'))

    def testVersionSpecMatchesExactAndWildcard(self):
        self.assertTrue(_VersionSpecMatches('9.9.0', 'zip@9.9.0'))
        self.assertFalse(_VersionSpecMatches('9.9.0', 'zip@9.9.1'))
        self.assertTrue(_VersionSpecMatches('1.0.0-alpha.1', 'c@1.0.0-alpha.1'))
        self.assertFalse(_VersionSpecMatches('1.0.0-alpha.1', 'c@1.0.0'))
        self.assertTrue(_VersionSpecMatches('*', 'zip@9.9.0'))
        self.assertTrue(_VersionSpecMatches('*', 'bar@0.0.1'))

    def testInvalidVersionSpecRaises(self):
        for bad in (
            '',
            'not-a-version',
            '^9',
            '=9.9.0',
            '9.9',
            'v0',
            'v0_0',
            'v01',
            'v0_01',
            '9.*',
            '1.0.0-a..b',
            '1.0.0-.',
        ):
            with self.subTest(bad=bad):
                with self.assertRaises(ValueError):
                    _VersionSpecMatches(bad, 'zip@1.0.0')

    def testLoadAndFindBlockedUpdates(self):
        cfg = textwrap.dedent("""\
            [[blocked_updates.zip]]
            from = "v8"
            to = "v9"
            bug = "https://crbug.com/111"

            [[blocked_updates.zip]]
            to = "8.7.0"
            bug = "https://crbug.com/222"

            [[blocked_updates.foo-bar]]
            to = "v2"
            bug = "https://crbug.com/333"
        """)
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, 'create_update_cl.toml')
            with open(path, 'w', encoding='utf-8') as f:
                f.write(cfg)
            loaded = LoadBlockedUpdates(path)
        self.assertEqual(len(loaded['zip']), 2)
        self.assertEqual(
            FindBlockedUpdate('zip@8.6.0', 'zip@9.9.0', loaded),
            BlockedUpdate(
                crate_name='zip',
                to_spec='v9',
                bug='https://crbug.com/111',
                from_spec='v8',
            ),
        )
        # Same-epoch 9.x minor update does not match `from = "v8"`.
        self.assertIsNone(FindBlockedUpdate('zip@9.0.0', 'zip@9.9.0', loaded))
        # Second entry matches without `from`.
        self.assertEqual(
            FindBlockedUpdate('zip@8.6.0', 'zip@8.7.0', loaded).bug,
            'https://crbug.com/222',
        )
        # Unblocked minor patch passes through.
        self.assertIsNone(FindBlockedUpdate('zip@8.6.0', 'zip@8.6.1', loaded))
        # Hyphenated crate name works.
        self.assertEqual(
            FindBlockedUpdate('foo-bar@1.5.0', 'foo-bar@2.1.0', loaded).bug,
            'https://crbug.com/333',
        )
        with self.assertRaises(AssertionError):
            FindBlockedUpdate('zip@8.6.0', 'foo-bar@9.9.0', loaded)

    def testLoadMissingConfigReturnsEmpty(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(
                LoadBlockedUpdates(os.path.join(tmp, 'missing.toml')), {}
            )

    def testLoadInvalidEntriesRaise(self):
        for bad_cfg in (
            '[[blocked_updates.zip]]\nto = "v9"\n',  # missing bug
            '[[blocked_updates.zip]]\nbug = "https://crbug.com/1"\n',  # no to
            '[[blocked_updates.zip]]\nto = "bad"\nbug = "https://crbug.com/1"\n',
            # Unknown top-level key typo.
            '[[blocked_update.zip]]\nto = "v9"\nbug = "https://crbug.com/1"\n',
            # Unknown entry key typo (`form` instead of `from`).
            (
                '[[blocked_updates.zip]]\n'
                'form = "v8"\n'
                'to = "v9"\n'
                'bug = "https://crbug.com/1"\n'
            ),
            # Falsy non-dict blocked_updates values.
            'blocked_updates = []\n',
            'blocked_updates = ""\n',
        ):
            with self.subTest(bad_cfg=bad_cfg):
                with tempfile.TemporaryDirectory() as tmp:
                    path = os.path.join(tmp, 'create_update_cl.toml')
                    with open(path, 'w', encoding='utf-8') as f:
                        f.write(bad_cfg)
                    with self.assertRaises(ValueError):
                        LoadBlockedUpdates(path)

    def testRepoConfigParsesCleanly(self):
        self.assertTrue(os.path.exists(blocked_updates.CREATE_UPDATE_CL_CONFIG))
        self.assertIsInstance(LoadBlockedUpdates(), dict)


if __name__ == '__main__':
    unittest.main()
