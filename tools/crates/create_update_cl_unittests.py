#!/usr/bin/env vpython3

# Copyright 2024 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import textwrap
import unittest

from create_update_cl import (
    BlockedUpdate,
    CreateCommitDescription,
    CreateCommitTitle,
    CreateCommitTitleForBreakingUpdate,
    DiffCrateIds,
    CombineInclusiveLanguageConfig,
    SortedMarkdownList,
)

from unittest.mock import MagicMock, patch
import create_update_cl


class DiffCrateIdsTests(unittest.TestCase):
    def testBasicsViaMinorUpdateDetection(self):
        before = set(
            ["multi@1.0.1", "multi@2.0.1", "deleted@3.0.1", "single@4.0.1"]
        )
        after = set(
            ["multi@1.0.1", "multi@2.0.2", "added@5.0.1", "single@4.0.2"]
        )
        diff = DiffCrateIds(before, after, only_minor_updates=True)
        self.assertEqual(diff.added_crate_ids, ["added@5.0.1"])
        self.assertEqual(diff.removed_crate_ids, ["deleted@3.0.1"])
        self.assertEqual(len(diff.updates), 2)
        self.assertEqual(diff.updates[0].old_crate_id, "multi@2.0.1")
        self.assertEqual(diff.updates[0].new_crate_id, "multi@2.0.2")
        self.assertEqual(diff.updates[1].old_crate_id, "single@4.0.1")
        self.assertEqual(diff.updates[1].new_crate_id, "single@4.0.2")

    def testMajorUpdateDetection(self):
        before = set(["foo@1.0.1"])
        after = set(["foo@2.0.2"])
        diff = DiffCrateIds(before, after, only_minor_updates=False)
        self.assertEqual(diff.added_crate_ids, [])
        self.assertEqual(diff.removed_crate_ids, [])
        self.assertEqual(len(diff.updates), 1)
        self.assertEqual(diff.updates[0].old_crate_id, "foo@1.0.1")
        self.assertEqual(diff.updates[0].new_crate_id, "foo@2.0.2")

    def testMajorUpdateWithOnlyMinorUpdateDetection(self):
        before = set(["foo@1.0.1"])
        after = set(["foo@2.0.2"])
        diff = DiffCrateIds(before, after, only_minor_updates=True)
        self.assertEqual(diff.added_crate_ids, ["foo@2.0.2"])
        self.assertEqual(diff.removed_crate_ids, ["foo@1.0.1"])
        self.assertEqual(diff.updates, [])

    def testNoChanges(self):
        before = set(["foo@1.0.1"])
        after = set(["foo@1.0.1"])
        diff = DiffCrateIds(before, after, only_minor_updates=True)
        self.assertEqual(diff.added_crate_ids, [])
        self.assertEqual(diff.removed_crate_ids, [])
        self.assertEqual(diff.updates, [])


class CommitDescriptionTests(unittest.TestCase):
    def testTitle(self):
        actual_title = CreateCommitTitle(
            "updated_crate@2.0.1", "updated_crate@2.0.2"
        )
        expected_title = (
            "Roll updated_crate: 2.0.1 => 2.0.2 in //third_party/rust."
        )
        self.assertEqual(actual_title, expected_title)

    def testBreakingUpdateTitle(self):
        before = set(["updated_foo@2.0.1", "updated_bar@3.0.1"])
        after = set(["updated_foo@3.0.2", "updated_bar@4.0.2"])
        diff = DiffCrateIds(before, after, only_minor_updates=False)
        actual_title = CreateCommitTitleForBreakingUpdate(diff)
        expected_title = (
            "Roll updated_bar: 3.0.1 => 4.0.2, updated_foo: 2.0.1 => 3.0.2"
        )
        self.assertEqual(actual_title, expected_title)

    def testBreakingUpdateTitleLong(self):
        before = set(
            ["updated_foo@2.0.1", "updated_bar@3.0.1", "updated_baz@4.0.1"]
        )
        after = set(
            ["updated_foo@3.0.2", "updated_bar@4.0.2", "updated_baz@5.0.2"]
        )
        diff = DiffCrateIds(before, after, only_minor_updates=False)
        actual_title = CreateCommitTitleForBreakingUpdate(diff)
        expected_title = (
            "Roll updated_bar: 3.0.1 => 4.0.2, updated_baz: 4.0.1 => 5.0.2,..."
        )
        self.assertEqual(actual_title, expected_title)

    def testFullDescription(self):
        before = set(["updated_crate@2.0.1", "deleted@3.0.1"])
        after = set(["updated_crate@2.0.2", "added@5.0.1"])
        diff = DiffCrateIds(before, after, only_minor_updates=True)

        actual_desc = CreateCommitDescription("Commit title.", diff)
        expected_desc = """Commit title.

This CL has been created semi-automatically.  The expected review
process and other details can be found at
//tools/crates/create_update_cl.md

Updated crates:

* updated_crate: 2.0.1 => 2.0.2;
  https://docs.rs/crate/updated_crate/2.0.2

New crates:

* added@5.0.1; https://docs.rs/crate/added/5.0.1

Removed crates:

* deleted@3.0.1; https://docs.rs/crate/deleted/3.0.1

Bug: None
"""
        self.assertEqual(actual_desc, expected_desc)


class OtherTests(unittest.TestCase):
    def testSortedMarkdownList(self):
        input = ["bbb " * 25, "aaa " * 30, "ccc " * 35]
        actual_output = SortedMarkdownList(input)
        expected_output = """* aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa
  aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa aaa
* bbb bbb bbb bbb bbb bbb bbb bbb bbb bbb bbb bbb bbb bbb bbb bbb bbb
  bbb bbb bbb bbb bbb bbb bbb bbb
* ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc
  ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc ccc
  ccc"""
        self.assertEqual(actual_output, expected_output)


class AutoUpdateTests(unittest.TestCase):
    @patch('create_update_cl.UpdateCrate')
    @patch('create_update_cl.FindDiffOfCrateUpdate')
    @patch('create_update_cl.FindUpdateableCrates')
    @patch('create_update_cl.CheckoutInitialBranch')
    @patch('create_update_cl.GetMissingCrates')
    @patch('create_update_cl.DoArgsAskForBreakingChanges')
    def testSmartChaining(
        self,
        mock_breaking,
        mock_missing,
        mock_checkout,
        mock_find_updates,
        mock_find_diff,
        mock_update_crate,
    ):
        # Setup: Three crates to update.
        # Crate 1 (size 1) - affects crate1 and shared-crate.
        # Crate 2 (size 2) - affects only crate2.
        # Crate 3 (size 3) - affects crate3 and shared-crate.
        # The sizes (1, 2, 3) ensure the processing order is C1, C2, C3.

        mock_find_updates.return_value = [
            ('crate1@1.0', 'crate1@1.1'),
            ('crate2@1.0', 'crate2@1.1'),
            ('crate3@1.0', 'crate3@1.1'),
        ]
        mock_missing.return_value = []
        mock_breaking.return_value = False

        diff1 = create_update_cl.CratesDiff(
            updates=[
                create_update_cl.UpdatedCrate('crate1@1.0', 'crate1@1.1'),
                create_update_cl.UpdatedCrate(
                    'shared-crate@1.0', 'shared-crate@1.1'
                ),
            ],
            removed_crate_ids=[],
            added_crate_ids=[],
        )

        diff2 = create_update_cl.CratesDiff(
            updates=[create_update_cl.UpdatedCrate('crate2@1.0', 'crate2@1.1')],
            removed_crate_ids=[],
            added_crate_ids=['d_a', 'd_b', 'd_c'],
        )  # diff2 size is 4.

        diff3 = create_update_cl.CratesDiff(
            updates=[
                create_update_cl.UpdatedCrate('crate3@1.0', 'crate3@1.1'),
                create_update_cl.UpdatedCrate(
                    'shared-crate@1.0', 'shared-crate@1.1'
                ),
            ],
            removed_crate_ids=[],
            added_crate_ids=['d1', 'd2', 'd3', 'd4', 'd5'],
        )  # diff3 size is 7.

        diffs = {
            'crate1@1.0': diff1,
            'crate2@1.0': diff2,
            'crate3@1.0': diff3,
        }

        # Ensure sizes are 2, 2, 4. Let's adjust diff1 to have size 1.
        diff1.updates = [
            create_update_cl.UpdatedCrate('crate1@1.0', 'crate1@1.1')
        ]
        # Wait, if diff1 doesn't have shared-crate, Crate 3 won't chain.
        # Let's use added_crate_ids to control size instead.
        diff1.updates = [
            create_update_cl.UpdatedCrate('crate1@1.0', 'crate1@1.1'),
            create_update_cl.UpdatedCrate(
                'shared-crate@1.0', 'shared-crate@1.1'
            ),
        ]
        # diff1 size is 2.
        diff2.updates = [
            create_update_cl.UpdatedCrate('crate2@1.0', 'crate2@1.1')
        ]
        diff2.added_crate_ids = ['d_a', 'd_b', 'd_c']  # diff2 size is 4.
        diff3.updates = [
            create_update_cl.UpdatedCrate('crate3@1.0', 'crate3@1.1'),
            create_update_cl.UpdatedCrate(
                'shared-crate@1.0', 'shared-crate@1.1'
            ),
        ]
        diff3.added_crate_ids = [
            'd1',
            'd2',
            'd3',
            'd4',
            'd5',
        ]  # diff3 size is 7.
        # Sizes: C1=2, C2=4, C3=7. Order will be C1, C2, C3.

        mock_find_diff.side_effect = lambda old_id, new_id, minor: diffs[old_id]

        def update_crate_side_effect(
            args, old_id, new_id, upstream, branch_num
        ):
            return f"branch-for-{old_id}", diffs[old_id]

        mock_update_crate.side_effect = update_crate_side_effect

        args = MagicMock()
        args.upstream_branch = 'origin/main'
        args.chained = False
        args.remaining_args = []
        args.skip = []
        args.upload = False

        create_update_cl.AutoUpdate(args)

        # 1. Crate 1 (C1) is processed first. Upstream should be origin/main.
        self.assertEqual(
            mock_update_crate.call_args_list[0][0][3], 'origin/main'
        )
        # 2. Crate 2 (C2) is processed second. Upstream should be origin/main
        # (no overlap).
        self.assertEqual(
            mock_update_crate.call_args_list[1][0][3], 'origin/main'
        )
        # 3. Crate 3 (C3) is processed third. It overlaps with C1 via
        # 'shared-crate@1.0'.
        # Upstream should be branch-for-crate1@1.0.
        self.assertEqual(
            mock_update_crate.call_args_list[2][0][3], 'branch-for-crate1@1.0'
        )


class CombineInclusiveLanguageConfigTests(unittest.TestCase):
    def testBasics(self):
        current = textwrap.dedent("""\
            .
            base
            third_party/rust/crate1
            third_party/rust/crate2
            third_party/other
        """)
        new = textwrap.dedent("""\
            .
            base
            third_party/rust/crate2
            third_party/rust/crate3
            third_party/other/new
            another_dir
        """)
        expected = textwrap.dedent("""\
            .
            base
            third_party/rust/crate2
            third_party/rust/crate3
            third_party/other
        """)
        actual = CombineInclusiveLanguageConfig(current.strip(), new.strip())
        self.assertEqual(actual.strip(), expected.strip())

    def testNoRustInCurrent(self):
        current = textwrap.dedent("""\
            .
            base
            third_party/other
            third_party/web_tests
        """)
        new = textwrap.dedent("""\
            .
            base
            third_party/rust/crate1
        """)
        expected = textwrap.dedent("""\
            .
            base
            third_party/other
            third_party/rust/crate1
            third_party/web_tests
        """)
        actual = CombineInclusiveLanguageConfig(current.strip(), new.strip())
        self.assertEqual(actual.strip(), expected.strip())

    def testNoRustInNew(self):
        current = textwrap.dedent("""\
            .
            base
            third_party/rust/crate1
            third_party/other
        """)
        new = textwrap.dedent("""\
            .
            base
            third_party/other
        """)
        expected = textwrap.dedent("""\
            .
            base
            third_party/other
        """)
        actual = CombineInclusiveLanguageConfig(current.strip(), new.strip())
        self.assertEqual(actual.strip(), expected.strip())

    def testPreservesNonRustOrder(self):
        # non-rust lines are 'Z' and 'A'. Alphabetically 'A' should come first,
        # but we expect the original order 'Z', 'A' to be preserved.
        current = textwrap.dedent("""\
            Z
            third_party/rust/crate1
            A
        """)
        new = textwrap.dedent("""\
            Z
            third_party/rust/crate2
            A
        """)
        expected = textwrap.dedent("""\
            Z
            third_party/rust/crate2
            A
        """)
        actual = CombineInclusiveLanguageConfig(current.strip(), new.strip())
        self.assertEqual(actual.strip(), expected.strip())

    def testAssertsContiguousRustBlock(self):
        current = textwrap.dedent("""\
            .
            base
            third_party/rust/crate1
            third_party/other  # Non-rust line in the middle of rust block
            third_party/rust/crate2
        """)
        new = textwrap.dedent("""\
            .
            base
            third_party/rust/crate2
            third_party/rust/crate3
        """)
        with self.assertRaises(AssertionError) as context:
            CombineInclusiveLanguageConfig(current.strip(), new.strip())
        self.assertEqual(
            str(context.exception),
            "The Rust block in inclusive language config is not contiguous",
        )


class BlockedUpdatesTests(unittest.TestCase):
    @patch('create_update_cl.UpdateCrate')
    @patch('create_update_cl.FindDiffOfCrateUpdate')
    @patch('create_update_cl.FindUpdateableCrates')
    @patch('create_update_cl.CheckoutInitialBranch')
    @patch('create_update_cl.GetMissingCrates')
    @patch('create_update_cl.DoArgsAskForBreakingChanges')
    @patch('create_update_cl.LoadBlockedUpdates')
    def testAutoUpdateSkipsBlockedUpdates(
        self,
        mock_blocked,
        mock_breaking,
        mock_missing,
        mock_checkout,
        mock_find_updates,
        mock_find_diff,
        mock_update_crate,
    ):
        mock_blocked.return_value = {
            'blocked_crate': [
                BlockedUpdate(
                    crate_name='blocked_crate',
                    to_spec='1.1.0',
                    bug='https://crbug.com/555',
                )
            ],
            'blocked_dep': [
                BlockedUpdate(
                    crate_name='blocked_dep',
                    to_spec='2.1.0',
                    bug='https://crbug.com/666',
                )
            ],
        }
        mock_breaking.return_value = False
        mock_missing.return_value = []
        mock_find_updates.return_value = [
            ('blocked_crate@1.0.0', 'blocked_crate@1.1.0'),
            ('pulls_blocked@1.0.0', 'pulls_blocked@1.1.0'),
            ('ok_crate@1.0.0', 'ok_crate@1.1.0'),
        ]
        pulls_diff = create_update_cl.CratesDiff(
            updates=[
                create_update_cl.UpdatedCrate(
                    'pulls_blocked@1.0.0', 'pulls_blocked@1.1.0'
                ),
                create_update_cl.UpdatedCrate(
                    'blocked_dep@2.0.0', 'blocked_dep@2.1.0'
                ),
            ],
            removed_crate_ids=[],
            added_crate_ids=[],
        )
        ok_diff = create_update_cl.CratesDiff(
            updates=[
                create_update_cl.UpdatedCrate(
                    'ok_crate@1.0.0', 'ok_crate@1.1.0'
                )
            ],
            removed_crate_ids=[],
            added_crate_ids=[],
        )
        mock_find_diff.side_effect = [pulls_diff, ok_diff]
        mock_update_crate.return_value = ('branch-ok', ok_diff)

        args = MagicMock()
        args.upstream_branch = 'origin/main'
        args.chained = False
        args.remaining_args = []
        args.skip = []
        args.upload = False

        create_update_cl.AutoUpdate(args)
        self.assertEqual(
            [c[0][0] for c in mock_find_diff.call_args_list],
            ['pulls_blocked@1.0.0', 'ok_crate@1.0.0'],
        )
        self.assertEqual(mock_update_crate.call_count, 1)
        self.assertEqual(mock_update_crate.call_args[0][1], 'ok_crate@1.0.0')


if __name__ == '__main__':
    unittest.main()
