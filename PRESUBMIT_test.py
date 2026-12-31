#!/usr/bin/env vpython3
# Copyright 2012 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

# Pylint directives to disable warnings in cider.
# pylint: disable=bad-indentation

from __future__ import annotations

import dataclasses
import enum
import os
import os.path
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest
from unittest import mock

_CHECKDEPS_PATH = os.path.join(
    os.path.dirname(__file__), 'buildtools', 'checkdeps'
)
sys.path.insert(0, _CHECKDEPS_PATH)
try:
    import checkdeps
    from rules import Rule
finally:
    sys.path.pop(0)

import PRESUBMIT  # noqa: E402

from PRESUBMIT_test_mocks import MockFile, MockAffectedFile  # noqa: E402
from PRESUBMIT_test_mocks import MockInputApi, MockOutputApi, MockChange  # noqa: E402, F401

_TEST_DATA_DIR = 'base/test/data/presubmit'


class VersionControlConflictsTest(unittest.TestCase):
    def testTypicalConflict(self):
        lines = [
            '<<<<<<< HEAD',
            '  base::ScopedTempDir temp_dir_;',
            '=======',
            '  ScopedTempDir temp_dir_;',
            '>>>>>>> master',  # nocheck
        ]
        errors = PRESUBMIT._CheckForVersionControlConflictsInFile(
            MockInputApi(), MockFile('some/path/foo_platform.cc', lines)
        )
        self.assertEqual(3, len(errors))
        self.assertIn('1', errors[0])
        self.assertIn('3', errors[1])
        self.assertIn('5', errors[2])

    def testIgnoresReadmes(self):
        lines = [
            'A First Level Header',
            '====================',
            '',
            'A Second Level Header',
            '---------------------',
        ]
        errors = PRESUBMIT._CheckForVersionControlConflictsInFile(
            MockInputApi(), MockFile('some/polymer/README.md', lines)
        )
        self.assertEqual(0, len(errors))

    def testIgnoresVendoredCrates(self):
        lines = [
            '<<<<<<< HEAD',
            'pub fn foo() {}',
            '=======',
            'pub fn bar() {}',
            '>>>>>>> main',
        ]
        vendored_paths = [
            'third_party/rust/chromium_crates_io/vendor/serde-1.0/src/lib.rs',
            'third_party\\rust\\chromium_crates_io\\vendor\\syn\\src\\lib.rs',
        ]
        mock_input_api = MockInputApi()
        mock_input_api.files = [MockFile(p, lines) for p in vendored_paths]
        results = PRESUBMIT.CheckForVersionControlConflicts(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testChecksFirstPartyAndMixedChanges(self):
        lines = [
            '<<<<<<< HEAD',
            'conflict line',
            '=======',
            'resolved line',
            '>>>>>>> main',
        ]
        mixed_files = [
            MockFile('chrome/browser/ui/foo.cc', lines),
            MockFile(
                'third_party/rust/chromium_crates_io/vendor/serde/src/lib.rs',
                lines,
            ),
            # Edge case: a crate named "vendor" must not be bypassed.
            MockFile('third_party/rust/vendor/v1/BUILD.gn', lines),
            MockFile('third_party/rust/chromium_crates_io/Cargo.toml', lines),
        ]
        mock_input_api = MockInputApi()
        mock_input_api.files = mixed_files
        results = PRESUBMIT.CheckForVersionControlConflicts(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        # 3 conflict markers in each of the 3 first-party files = 9 errors.
        self.assertEqual(9, len(results[0].items))
        reported_paths = ' '.join(results[0].items)
        self.assertIn('chrome/browser/ui/foo.cc', reported_paths)
        self.assertIn('third_party/rust/vendor/v1/BUILD.gn', reported_paths)
        self.assertIn(
            'third_party/rust/chromium_crates_io/Cargo.toml', reported_paths
        )
        self.assertNotIn('serde', reported_paths)


class CheckCommonVendoredBypassTest(unittest.TestCase):
    def testVendoredCratesPathMatching(self):
        self.assertTrue(
            PRESUBMIT._IsVendoredCratesFile(
                MockFile(
                    'third_party/rust/chromium_crates_io/vendor/foo.rs', []
                )
            )
        )
        self.assertTrue(
            PRESUBMIT._IsVendoredCratesFile(
                MockFile('third_party/rust/chromium_crates_io/vendor', [])
            )
        )
        self.assertTrue(
            PRESUBMIT._IsVendoredCratesFile(
                MockFile(
                    'third_party\\rust\\chromium_crates_io\\vendor\\foo.rs', []
                )
            )
        )
        self.assertTrue(
            PRESUBMIT._IsVendoredCratesFile(
                MockFile('third_party/rust/other_store/vendor/bar.rs', [])
            )
        )
        # Crate named "vendor" is first-party code and must not match.
        self.assertFalse(
            PRESUBMIT._IsVendoredCratesFile(
                MockFile('third_party/rust/vendor/v1/BUILD.gn', [])
            )
        )
        self.assertFalse(
            PRESUBMIT._IsVendoredCratesFile(
                MockFile('third_party/rust/chromium_crates_io/Cargo.toml', [])
            )
        )
        self.assertFalse(
            PRESUBMIT._IsVendoredCratesFile(
                MockFile('chrome/browser/ui/foo.cc', [])
            )
        )

    def testCheckPatchFormattedBypassesVendoredCrates(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('chrome/browser/ui/foo.cc', ['int x = 1;']),
            MockFile(
                'third_party/rust/chromium_crates_io/vendor/serde/src/lib.rs',
                ['pub fn foo() {}'],
            ),
        ]
        mock_input_api.canned_checks.CheckPatchFormatted = mock.Mock(
            return_value=[]
        )

        PRESUBMIT.CheckPatchFormatted(mock_input_api, MockOutputApi())

        mock_input_api.canned_checks.CheckPatchFormatted.assert_called_once()
        call_args, call_kwargs = (
            mock_input_api.canned_checks.CheckPatchFormatted.call_args
        )
        self.assertIs(call_args[0], mock_input_api)
        file_filter = call_kwargs.get('file_filter')
        self.assertIsNotNone(file_filter)
        self.assertTrue(file_filter(MockFile('chrome/browser/ui/foo.cc', [])))
        serde_path = (
            'third_party/rust/chromium_crates_io/vendor/serde/src/lib.rs'
        )
        self.assertFalse(file_filter(MockFile(serde_path, [])))

    def testFunctionalCheckInclusiveLanguageBypass(self):
        try:
            import presubmit_canned_checks
        except ImportError:
            raise unittest.SkipTest('presubmit_canned_checks not available')

        mock_input_api = MockInputApi()
        mock_input_api.ReadFile = mock.Mock(return_value='')
        mock_input_api.files = [
            MockFile(
                'third_party/rust/chromium_crates_io/vendor/serde/src/lib.rs',
                ['let branch = "master";'],  # nocheck
            ),
        ]
        results = presubmit_canned_checks.CheckInclusiveLanguage(
            mock_input_api,
            MockOutputApi(),
            excluded_directories_relative_path=['exempt.txt'],
            non_inclusive_terms=PRESUBMIT._NON_INCLUSIVE_TERMS,
            source_file_filter=lambda f: not PRESUBMIT._IsVendoredCratesFile(f),
        )
        self.assertEqual(0, len(results))

        mock_input_api.files = [
            MockFile(
                'chrome/browser/ui/foo.cc',
                ['const char* kBranch = "master";'],  # nocheck
            ),
        ]
        results_fp = presubmit_canned_checks.CheckInclusiveLanguage(
            mock_input_api,
            MockOutputApi(),
            excluded_directories_relative_path=['exempt.txt'],
            non_inclusive_terms=PRESUBMIT._NON_INCLUSIVE_TERMS,
            source_file_filter=lambda f: not PRESUBMIT._IsVendoredCratesFile(f),
        )
        self.assertEqual(1, len(results_fp))

    def testCheckCommonBypassesVendoredCrates(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('chrome/browser/ui/foo.cc', ['int x = 1;']),
            MockFile(
                'third_party/rust/chromium_crates_io/vendor/serde/src/lib.rs',
                ['pub fn foo() {}'],
            ),
        ]
        mock_input_api.canned_checks.PanProjectChecks = mock.Mock(
            return_value=[]
        )
        mock_input_api.canned_checks.CheckInclusiveLanguage = mock.Mock(
            return_value=[]
        )
        mock_input_api.canned_checks.CheckChangeHasNoTabs = mock.Mock(
            return_value=[]
        )
        mock_input_api.canned_checks.CheckOwnersDirMetadataExclusive = (
            mock.Mock(return_value=[])
        )
        mock_input_api.canned_checks.CheckNoNewMetadataInOwners = mock.Mock(
            return_value=[]
        )
        mock_input_api.canned_checks.CheckNewDEPSHooksHasRequiredReviewers = (
            mock.Mock(return_value=[])
        )
        mock_input_api.canned_checks.CheckValidHostsInDEPSOnUpload = mock.Mock(
            return_value=[]
        )

        PRESUBMIT.CheckCommon(mock_input_api, MockOutputApi())

        mock_input_api.canned_checks.PanProjectChecks.assert_called_once()
        call_args, call_kwargs = (
            mock_input_api.canned_checks.PanProjectChecks.call_args
        )
        self.assertIs(call_args[0], mock_input_api)
        excluded_paths = call_kwargs.get('excluded_paths')
        self.assertIn(PRESUBMIT._VENDORED_CRATES_PATH_RE, excluded_paths)
        (
            mock_input_api.canned_checks.CheckInclusiveLanguage.assert_called_once()
        )
        call_args, call_kwargs = (
            mock_input_api.canned_checks.CheckInclusiveLanguage.call_args
        )
        self.assertIs(call_args[0], mock_input_api)
        source_file_filter = call_kwargs.get('source_file_filter')
        self.assertIsNotNone(source_file_filter)
        self.assertTrue(
            source_file_filter(MockFile('chrome/browser/ui/foo.cc', []))
        )
        serde_path = (
            'third_party/rust/chromium_crates_io/vendor/serde/src/lib.rs'
        )
        self.assertFalse(source_file_filter(MockFile(serde_path, [])))

    def testCheckGoogleSupportAnswerUrlBypassesVendoredCrates(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'third_party/rust/chromium_crates_io/vendor/serde/src/lib.rs',
                ['support.google.com/chrome/answer/123'],
            ),
            MockFile(
                'chrome/browser/ui/foo.cc',
                ['support.google.com/chrome/answer/123'],
            ),
        ]
        results = PRESUBMIT.CheckGoogleSupportAnswerUrlOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertIn('chrome/browser/ui/foo.cc', results[0].items[0])

    def testCheckTodoBugReferencesBypassesVendoredCrates(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'third_party/rust/chromium_crates_io/vendor/serde/src/lib.rs',
                ['// TODO(123): fix'],
            ),
            MockFile(
                'third_party/rust/other_store/vendor/foo/src/lib.rs',
                ['// TODO(456): fix'],
            ),
            MockFile('chrome/browser/ui/foo.cc', ['// TODO(789): fix']),
        ]
        results = PRESUBMIT.CheckTodoBugReferences(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertIn('chrome/browser/ui/foo.cc', results[0].items[0])


class BadExtensionsTest(unittest.TestCase):
    def testBadRejFile(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('some/path/foo.cc', ''),
            MockFile('some/path/foo.cc.rej', ''),
            MockFile('some/path2/bar.h.rej', ''),
        ]

        results = PRESUBMIT.CheckPatchFiles(mock_input_api, MockOutputApi())
        self.assertEqual(1, len(results))
        self.assertEqual(2, len(results[0].items))
        self.assertIn('foo.cc.rej', results[0].items[0])
        self.assertIn('bar.h.rej', results[0].items[1])

    def testBadOrigFile(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('other/path/qux.h.orig', ''),
            MockFile('other/path/qux.h', ''),
            MockFile('other/path/qux.cc', ''),
        ]

        results = PRESUBMIT.CheckPatchFiles(mock_input_api, MockOutputApi())
        self.assertEqual(1, len(results))
        self.assertEqual(1, len(results[0].items))
        self.assertIn('qux.h.orig', results[0].items[0])

    def testGoodFiles(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('other/path/qux.h', ''),
            MockFile('other/path/qux.cc', ''),
        ]
        results = PRESUBMIT.CheckPatchFiles(mock_input_api, MockOutputApi())
        self.assertEqual(0, len(results))


class CheckBuildConfigMacrosWithoutIncludeTest(unittest.TestCase):
    def testGoodFiles(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            # The build-config macros are allowed to be used in build_config.h
            # without including itself.
            MockFile(
                'build/build_config.h',
                ['// comment', '#if defined(COMPILER_GCC)'],
            ),
            MockFile(
                'other/path/foo.cc',
                [
                    '#include "build/build_config.h"',
                    '#if defined(COMPILER_GCC)',
                ],
            ),
            MockFile(
                'other/path/foo.h',
                [
                    '#include "build/build_config.h"',
                    '#if defined(COMPILER_GCC)',
                ],
            ),
            # Primary header includes build_config.h.
            MockFile('other/path/bar.h', ['#include "build/build_config.h"']),
            MockFile(
                'other/path/bar.cc', ['// comment', '#if defined(COMPILER_GCC)']
            ),
            # Third-party libraries (except Blink) are excluded.
            MockFile(
                'third_party/foo/foo.h',
                ['// comment', '#if defined(COMPILER_GCC)'],
            ),
            MockFile(
                'third_party/foo/foo.cc',
                ['// comment', '#if defined(COMPILER_GCC)'],
            ),
            MockFile(
                'ios/third_party/foo/foo.h',
                ['// comment', '#if defined(COMPILER_GCC)'],
            ),
            MockFile(
                'ios/third_party/foo/foo.cc',
                ['// comment', '#if defined(COMPILER_GCC)'],
            ),
            # Non-C++ files are not checked.
            MockFile(
                'other/path/not_checked.txt',
                ['// comment', '#if defined(COMPILER_GCC)'],
            ),
        ]
        results = PRESUBMIT.CheckBuildConfigMacrosWithoutInclude(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testBadFiles(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'other/path/foo.h', ['// comment', '#if defined(COMPILER_GCC)']
            ),
            MockFile(
                'other/path/foo.cc', ['// comment', '#if defined(COMPILER_GCC)']
            ),
            # Blink is not excluded, despite being in third-party.
            MockFile(
                'third_party/blink/foo.h',
                ['// comment', '#if defined(COMPILER_GCC)'],
            ),
            MockFile(
                'third_party/blink/foo.cc',
                ['// comment', '#if defined(COMPILER_GCC)'],
            ),
        ]
        results = PRESUBMIT.CheckBuildConfigMacrosWithoutInclude(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertIn('other/path/foo.h:1 COMPILER_GCC', results[0].message)
        self.assertIn('other/path/foo.cc:1 COMPILER_GCC', results[0].message)
        self.assertIn(
            'third_party/blink/foo.h:1 COMPILER_GCC', results[0].message
        )
        self.assertIn(
            'third_party/blink/foo.cc:1 COMPILER_GCC', results[0].message
        )


class CheckForSuperfluousStlIncludesInHeadersTest(unittest.TestCase):
    def testGoodFiles(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            # The check is not smart enough to figure out which definitions correspond
            # to which header.
            MockFile('other/path/foo.h', ['#include <string>', 'std::vector']),
            # The check is not smart enough to do IWYU.
            MockFile(
                'other/path/bar.h', ['#include "base/check.h"', 'std::vector']
            ),
            MockFile(
                'other/path/qux.h', ['#include "base/stl_util.h"', 'foobar']
            ),
            MockFile('other/path/baz.h', ['#include "set/vector.h"', 'bazzab']),
            # Third-party libraries (except Blink) are excluded.
            MockFile(
                'third_party/foo/foo.h',
                ['#include <vector>', 'no_std_namespace'],
            ),
            MockFile(
                'ios/third_party/foo/foo.h',
                ['#include <vector>', 'no_std_namespace'],
            ),
            # The check is only for header files.
            MockFile(
                'other/path/not_checked.cc', ['#include <vector>', 'bazbaz']
            ),
        ]
        results = PRESUBMIT.CheckForSuperfluousStlIncludesInHeaders(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testBadFiles(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('other/path/foo.h', ['#include <vector>', 'vector']),
            MockFile(
                'other/path/bar.h',
                ['#include <limits>', '#include <set>', 'no_std_namespace'],
            ),
            # Blink is not excluded, despite being in third-party.
            MockFile(
                'third_party/blink/foo.h',
                ['#include <vector>', 'no_std_namespace'],
            ),
        ]
        results = PRESUBMIT.CheckForSuperfluousStlIncludesInHeaders(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertIn('foo.h: Includes STL', results[0].message)
        self.assertIn('bar.h: Includes STL', results[0].message)
        self.assertIn(
            'third_party/blink/foo.h: Includes STL', results[0].message
        )


class CheckSingletonInHeadersTest(unittest.TestCase):
    def testSingletonInArbitraryHeader(self):
        diff_singleton_h = [
            'base::subtle::AtomicWord '
            'base::Singleton<Type, Traits, DifferentiatingType>::'
        ]
        diff_foo_h = [
            '// base::Singleton<Foo> in comment.',
            'friend class base::Singleton<Foo>',
        ]
        diff_foo2_h = ['  //Foo* bar = base::Singleton<Foo>::get();']
        diff_bad_h = ['Foo* foo = base::Singleton<Foo>::get();']
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('base/memory/singleton.h', diff_singleton_h),
            MockAffectedFile('foo.h', diff_foo_h),
            MockAffectedFile('foo2.h', diff_foo2_h),
            MockAffectedFile('bad.h', diff_bad_h),
        ]
        warnings = PRESUBMIT.CheckSingletonInHeaders(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))
        self.assertEqual(1, len(warnings[0].items))
        self.assertEqual('error', warnings[0].type)
        self.assertIn('Found base::Singleton<T>', warnings[0].message)

    def testSingletonInCC(self):
        diff_cc = ['Foo* foo = base::Singleton<Foo>::get();']
        mock_input_api = MockInputApi()
        mock_input_api.files = [MockAffectedFile('some/path/foo.cc', diff_cc)]
        warnings = PRESUBMIT.CheckSingletonInHeaders(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))


class DeprecatedOSMacroNamesTest(unittest.TestCase):
    def testDeprecatedOSMacroNames(self):
        lines = [
            '#if defined(OS_WIN)',
            ' #elif defined(OS_WINDOW)',
            ' # if defined(OS_MAC) || defined(OS_CHROME)',
        ]
        errors = PRESUBMIT._CheckForDeprecatedOSMacrosInFile(
            MockInputApi(), MockFile('some/path/foo_platform.cc', lines)
        )
        self.assertEqual(len(lines) + 1, len(errors))
        self.assertIn(':1: defined(OS_WIN) -> BUILDFLAG(IS_WIN)', errors[0])


class InvalidIfDefinedMacroNamesTest(unittest.TestCase):
    def testInvalidIfDefinedMacroNames(self):
        lines = [
            '#if defined(TARGET_IPHONE_SIMULATOR)',
            '#if !defined(TARGET_IPHONE_SIMULATOR)',
            '#elif defined(TARGET_IPHONE_SIMULATOR)',
            '#ifdef TARGET_IPHONE_SIMULATOR',
            '#elifdef TARGET_IPHONE_SIMULATOR',
            ' # ifdef TARGET_IPHONE_SIMULATOR',
            '# if defined(VALID) || defined(TARGET_IPHONE_SIMULATOR)',
            '# else  // defined(TARGET_IPHONE_SIMULATOR)',
            '#endif  // defined(TARGET_IPHONE_SIMULATOR)',
        ]
        errors = PRESUBMIT._CheckForInvalidIfDefinedMacrosInFile(
            MockInputApi(), MockFile('some/path/source.mm', lines)
        )
        self.assertEqual(len(lines), len(errors))

    def testValidIfDefinedMacroNames(self):
        lines = [
            '#if defined(FOO)',
            '#ifdef BAR',
            '#if TARGET_IPHONE_SIMULATOR',
        ]
        errors = PRESUBMIT._CheckForInvalidIfDefinedMacrosInFile(
            MockInputApi(), MockFile('some/path/source.cc', lines)
        )
        self.assertEqual(0, len(errors))


class CheckNoUNIT_TESTInSourceFilesTest(unittest.TestCase):
    def testUnitTestMacros(self):
        lines = [
            '#if defined(UNIT_TEST)',
            '#if defined UNIT_TEST',
            '#if !defined(UNIT_TEST)',
            '#elif defined(UNIT_TEST)',
            '#ifdef UNIT_TEST',
            ' # ifdef UNIT_TEST',
            '#ifndef UNIT_TEST',
            '# if defined(VALID) || defined(UNIT_TEST)',
            '# if defined(UNIT_TEST) && defined(VALID)',
            '# else  // defined(UNIT_TEST)',
            '#endif  // defined(UNIT_TEST)',
        ]
        errors = PRESUBMIT._CheckNoUNIT_TESTInFile(
            MockInputApi(), MockFile('some/path/source.cc', lines)
        )
        self.assertEqual(len(lines), len(errors))

    def testNotUnitTestMacros(self):
        lines = [
            '// Comment about "#if defined(UNIT_TEST)"',
            '/* Comment about #if defined(UNIT_TEST)" */',
            '#ifndef UNIT_TEST_H',
            '#define UNIT_TEST_H',
            '#ifndef TEST_UNIT_TEST',
            '#define TEST_UNIT_TEST',
            '#if defined(_UNIT_TEST)',
            '#if defined(UNIT_TEST_)',
            '#ifdef _UNIT_TEST',
            '#ifdef UNIT_TEST_',
            '#ifndef _UNIT_TEST',
            '#ifndef UNIT_TEST_',
        ]
        errors = PRESUBMIT._CheckNoUNIT_TESTInFile(
            MockInputApi(), MockFile('some/path/source.cc', lines)
        )
        self.assertEqual(0, len(errors))


class CheckNoOzonePlatformMacrosInTestsTest(unittest.TestCase):
    def testWarning(self):
        test_files = [
            MockFile(
                'chrome/browser/foo_unittest.cc',
                [
                    '#if BUILDFLAG(SUPPORTS_OZONE_WAYLAND)',
                    '#endif',
                ],
            ),
            MockFile(
                'chrome/browser/bar_browsertest.cc',
                [
                    '#if BUILDFLAG(SUPPORTS_OZONE_X11)',
                    '#endif',
                ],
            ),
            MockFile(
                'content/test/baz_test.cc',
                [
                    'BUILDFLAG(SUPPORTS_OZONE_WAYLAND)',
                ],
            ),
        ]
        input_api = MockInputApi()
        input_api.InitFiles(test_files)
        warnings = PRESUBMIT.CheckNoOzonePlatformMacrosInTests(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))
        self.assertEqual('warning', warnings[0].type)
        self.assertEqual(3, len(warnings[0].items))
        self.assertIn(
            f'{os.path.normpath("chrome/browser/foo_unittest.cc")}:1',
            warnings[0].items[0],
        )
        self.assertIn(
            f'{os.path.normpath("chrome/browser/bar_browsertest.cc")}:1',
            warnings[0].items[1],
        )
        self.assertIn(
            f'{os.path.normpath("content/test/baz_test.cc")}:1',
            warnings[0].items[2],
        )

    def testNoWarning(self):
        non_test_files = [
            MockFile(
                'chrome/browser/foo.cc',
                [
                    '#if BUILDFLAG(SUPPORTS_OZONE_WAYLAND)',
                    '#endif',
                ],
            ),
            MockFile(
                'ui/ozone/platform/wayland/wayland_window.cc',
                [
                    'SUPPORTS_OZONE_WAYLAND',
                ],
            ),
            MockFile(
                'chrome/browser/baz_unittest.cc',
                [
                    'SUPPORTS_OZONE_WAYLAND',
                ],
            ),
        ]
        input_api = MockInputApi()
        input_api.InitFiles(non_test_files)
        warnings = PRESUBMIT.CheckNoOzonePlatformMacrosInTests(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testCleanTest(self):
        clean_test_files = [
            MockFile(
                'chrome/browser/foo_unittest.cc',
                [
                    '#if BUILDFLAG(IS_CHROMEOS)',
                    '#endif',
                ],
            ),
        ]
        input_api = MockInputApi()
        input_api.InitFiles(clean_test_files)
        warnings = PRESUBMIT.CheckNoOzonePlatformMacrosInTests(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))


class CheckEachPerfettoTestDataFileHasDepsEntry(unittest.TestCase):
    def testNewSha256FileNoDEPS(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('base/tracing/test/data_sha256/new.pftrace.sha256', []),
        ]
        results = PRESUBMIT.CheckEachPerfettoTestDataFileHasDepsEntry(
            input_api, MockOutputApi()
        )
        self.assertEqual(
            (
                'You must update the DEPS file when you update a .sha256 file '
                'in base/tracing/test/data_sha256'
            ),
            results[0].message,
        )

    def testNewSha256FileSuccess(self):
        input_api = MockInputApi()
        new_deps = """deps = {
                    'src/base/tracing/test/data': {
                      'bucket': 'perfetto',
                      'objects': [
                        {
                          'object_name': 'test_data/new.pftrace-a1b2c3f4',
                          'sha256sum': 'a1b2c3f4',
                          'size_bytes': 1,
                          'generation': 1,
                          'output_file': 'new.pftrace'
                        },
                      ],
                      'dep_type': 'gcs'
                    },
                  }""".splitlines()
        input_api.files = [
            MockFile(
                'base/tracing/test/data_sha256/new.pftrace.sha256', ['a1b2c3f4']
            ),
            MockFile(
                'DEPS', new_deps, ["deps={'src/base/tracing/test/data':{}}"]
            ),
        ]
        results = PRESUBMIT.CheckEachPerfettoTestDataFileHasDepsEntry(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testNewSha256FileWrongSha256(self):
        input_api = MockInputApi()
        new_deps = """deps = {
                    'src/base/tracing/test/data': {
                      'bucket': 'perfetto',
                      'objects': [
                        {
                          'object_name': 'test_data/new.pftrace-a1b2c3f4',
                          'sha256sum': 'wrong_hash',
                          'size_bytes': 1,
                          'generation': 1,
                          'output_file': 'new.pftrace'
                        },
                      ],
                      'dep_type': 'gcs'
                    },
                  }""".splitlines()
        f = MockFile(
            'base/tracing/test/data_sha256/new.pftrace.sha256', ['a1b2c3f4']
        )
        input_api.files = [
            f,
            MockFile(
                'DEPS', new_deps, ["deps={'src/base/tracing/test/data':{}}"]
            ),
        ]
        results = PRESUBMIT.CheckEachPerfettoTestDataFileHasDepsEntry(
            input_api, MockOutputApi()
        )
        self.assertEqual(
            (
                'No corresponding DEPS entry found for %s. '
                'Run `base/tracing/test/test_data.py get_deps --filepath %s` '
                'to generate the DEPS entry.' % (f.LocalPath(), f.LocalPath())
            ),
            results[0].message,
        )

    def testDeleteSha256File(self):
        input_api = MockInputApi()
        old_deps = """deps = {
                    'src/base/tracing/test/data': {
                      'bucket': 'perfetto',
                      'objects': [
                        {
                          'object_name': 'test_data/new.pftrace-a1b2c3f4',
                          'sha256sum': 'a1b2c3f4',
                          'size_bytes': 1,
                          'generation': 1,
                          'output_file': 'new.pftrace'
                        },
                      ],
                      'dep_type': 'gcs'
                    },
                  }""".splitlines()
        f = MockFile(
            'base/tracing/test/data_sha256/new.pftrace.sha256',
            [],
            ['a1b2c3f4'],
            action='D',
        )
        input_api.files = [
            f,
            MockFile('DEPS', old_deps, old_deps),
        ]
        results = PRESUBMIT.CheckEachPerfettoTestDataFileHasDepsEntry(
            input_api, MockOutputApi()
        )
        self.assertEqual(
            (
                'You deleted %s so you must also remove the corresponding DEPS entry.'
                % f.LocalPath()
            ),
            results[0].message,
        )

    def testDeleteSha256Success(self):
        input_api = MockInputApi()
        new_deps = """deps = {
                    'src/base/tracing/test/data': {
                      'bucket': 'perfetto',
                      'objects': [],
                      'dep_type': 'gcs'
                    },
                  }""".splitlines()
        old_deps = """deps = {
                    'src/base/tracing/test/data': {
                      'bucket': 'perfetto',
                      'objects': [
                        {
                          'object_name': 'test_data/new.pftrace-a1b2c3f4',
                          'sha256sum': 'a1b2c3f4',
                          'size_bytes': 1,
                          'generation': 1,
                          'output_file': 'new.pftrace'
                        },
                      ],
                      'dep_type': 'gcs'
                    },
                  }""".splitlines()
        f = MockFile(
            'base/tracing/test/data_sha256/new.pftrace.sha256',
            [],
            ['a1b2c3f4'],
            action='D',
        )
        input_api.files = [
            f,
            MockFile('DEPS', new_deps, old_deps),
        ]
        results = PRESUBMIT.CheckEachPerfettoTestDataFileHasDepsEntry(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class CheckAddedDepsHaveTestApprovalsTest(unittest.TestCase):
    def setUp(self):
        self.input_api = input_api = MockInputApi()
        input_api.environ = {}
        input_api.owners_client = self.FakeOwnersClient()
        input_api.gerrit = self.fakeGerrit()
        input_api.change.issue = 123
        self.mockOwnersAndReviewers('owner', set(['reviewer']))
        self.mockListSubmodules([])

    def calculate(
        self,
        old_include_rules,
        old_specific_include_rules,
        new_include_rules,
        new_specific_include_rules,
    ):
        return PRESUBMIT._CalculateAddedDeps(
            os.path,
            'include_rules = %r\nspecific_include_rules = %r'
            % (old_include_rules, old_specific_include_rules),
            'include_rules = %r\nspecific_include_rules = %r'
            % (new_include_rules, new_specific_include_rules),
        )

    def testCalculateAddedDeps(self):
        old_include_rules = [
            '+base',
            '-chrome',
            '+content',
            '-grit',
            '-grit/",',
            '+jni/fooblat.h',
            '!sandbox',
        ]
        old_specific_include_rules = {
            r'compositor\.*': {
                '+cc',
            },
        }

        new_include_rules = [
            '-ash',
            '+base',
            '+chrome',
            '+components',
            '+content',
            '+grit',
            '+grit/generated_resources.h",',
            '+grit/",',
            '+jni/fooblat.h',
            '+policy',
            '+' + os.path.join('third_party', 'WebKit'),
        ]
        new_specific_include_rules = {
            r'compositor\.*': {
                '+cc',
            },
            r'widget\.*': {
                '+gpu',
            },
        }

        expected = set(
            [
                os.path.join('chrome', 'DEPS'),
                os.path.join('gpu', 'DEPS'),
                os.path.join('components', 'DEPS'),
                os.path.join('policy', 'DEPS'),
                os.path.join('third_party', 'WebKit', 'DEPS'),
            ]
        )
        self.assertEqual(
            expected,
            self.calculate(
                old_include_rules,
                old_specific_include_rules,
                new_include_rules,
                new_specific_include_rules,
            ),
        )

    def testCalculateAddedDepsIgnoresPermutations(self):
        old_include_rules = [
            '+base',
            '+chrome',
        ]
        new_include_rules = [
            '+chrome',
            '+base',
        ]
        self.assertEqual(
            set(), self.calculate(old_include_rules, {}, new_include_rules, {})
        )

    def testFindAddedDepsThatRequireReview(self):
        caring = ['new_usages_require_review = True']
        self.input_api.InitFiles(
            [
                MockAffectedFile('cares/DEPS', caring),
                MockAffectedFile('cares/inherits/DEPS', []),
                MockAffectedFile('willynilly/DEPS', []),
                MockAffectedFile('willynilly/butactually/DEPS', caring),
            ]
        )

        expected = {
            'cares': True,
            'cares/sub/sub': True,
            'cares/inherits': True,
            'cares/inherits/sub': True,
            'willynilly': False,
            'willynilly/butactually': True,
            'willynilly/butactually/sub': True,
        }
        results = PRESUBMIT._FindAddedDepsThatRequireReview(
            self.input_api, set(expected)
        )
        actual = {k: k in results for k in expected}
        self.assertEqual(expected, actual)

    class FakeOwnersClient(object):
        APPROVED = 'APPROVED'
        PENDING = 'PENDING'
        returns = {}

        def ListOwners(self, *args, **kwargs):
            return self.returns.get(self.ListOwners.__name__, '')

        def mockListOwners(self, owners):
            self.returns[self.ListOwners.__name__] = owners

        def GetFilesApprovalStatus(self, *args, **kwargs):
            return self.returns.get(self.GetFilesApprovalStatus.__name__, {})

        def mockGetFilesApprovalStatus(self, status):
            self.returns[self.GetFilesApprovalStatus.__name__] = status

        def SuggestOwners(self, *args, **kwargs):
            return ['eng1', 'eng2', 'eng3']

    class fakeGerrit(object):
        def IsOwnersOverrideApproved(self, issue):
            return False

    def mockOwnersAndReviewers(self, owner, reviewers):

        def mock(*args, **kwargs):
            return [owner, reviewers]

        self.input_api.canned_checks.GetCodereviewOwnerAndReviewers = mock

    def mockListSubmodules(self, paths):

        def mock(*args, **kwargs):
            return paths

        self.input_api.ListSubmodules = mock

    def testApprovedAdditionalDep(self):
        self.input_api.InitFiles(
            [
                MockAffectedFile(
                    'pdf/DEPS', ['include_rules=["+v8/123", "+foo/bar"]']
                ),
                MockAffectedFile('v8/DEPS', ['new_usages_require_review=True']),
                # Check that we ignore "DEPS" directories. Note there are real cases
                # of directories named "deps/" and, especially for case-insensitive file
                # systems we should prevent these from being considered.
                MockAffectedFile(
                    'foo/bar/DEPS/boofar', ['boofar file contents']
                ),
            ]
        )

        # mark the additional dep as approved.
        os_path = self.input_api.os_path
        self.input_api.owners_client.mockGetFilesApprovalStatus(
            {os_path.join('v8/123', 'DEPS'): self.FakeOwnersClient.APPROVED}
        )
        results = PRESUBMIT.CheckAddedDepsHaveTargetApprovals(
            self.input_api, MockOutputApi()
        )
        # Then, the check should pass.
        self.assertEqual([], results)

    def testUnapprovedAdditionalDep(self):
        self.input_api.InitFiles(
            [
                MockAffectedFile('pdf/DEPS', ['include_rules=["+v8/123"]']),
                MockAffectedFile('v8/DEPS', ['new_usages_require_review=True']),
            ]
        )

        # pending.
        os_path = self.input_api.os_path
        self.input_api.owners_client.mockGetFilesApprovalStatus(
            {os_path.join('v8/123', 'DEPS'): self.FakeOwnersClient.PENDING}
        )
        results = PRESUBMIT.CheckAddedDepsHaveTargetApprovals(
            self.input_api, MockOutputApi()
        )
        # the check should fail
        self.assertIn('You need LGTM', results[0].message)
        self.assertIn('+v8/123', results[0].message)

        # unless the added dep is from a submodule.
        self.mockListSubmodules(['v8'])
        results = PRESUBMIT.CheckAddedDepsHaveTargetApprovals(
            self.input_api, MockOutputApi()
        )
        self.assertEqual([], results)


class JSONParsingTest(unittest.TestCase):
    def testSuccess(self):
        input_api = MockInputApi()
        filename = 'valid_json.json'
        contents = [
            '// This is a comment.',
            '{',
            '  "key1": ["value1", "value2"],',
            '  "key2": 3  // This is an inline comment.',
            '}',
        ]
        input_api.files = [MockFile(filename, contents)]
        original_sys_path = list(sys.path)
        self.assertIsNone(PRESUBMIT._GetJSONParseError(input_api, filename))
        self.assertEqual(original_sys_path, sys.path)

    def testFailure(self):
        input_api = MockInputApi()
        test_data = [
            ('invalid_json_1.json', ['{ x }'], ['Expecting property name']),
            (
                'invalid_json_2.json',
                ['// Hello world!', '{ "hello": "world }'],
                ['Unterminated string starting at:'],
            ),
            (
                'invalid_json_3.json',
                ['{ "a": "b", "c": "d", }'],
                # Different errors depending on Python version.
                [
                    'Illegal trailing comma before end of object',
                    'Expecting property name',
                ],
            ),
            (
                'invalid_json_4.json',
                ['{ "a": "b" "c": "d" }'],
                ["Expecting ',' delimiter:"],
            ),
        ]

        input_api.files = [
            MockFile(filename, contents)
            for (filename, contents, _) in test_data
        ]

        for filename, _, expected_errors in test_data:
            actual_error = PRESUBMIT._GetJSONParseError(input_api, filename)
            self.assertTrue(
                any(e in str(actual_error) for e in expected_errors),
                f'{filename}: "{expected_errors}" not found in "{actual_error}"',
            )

    def testNoEatComments(self):
        input_api = MockInputApi()
        file_with_comments = 'file_with_comments.json'
        contents_with_comments = [
            '// This is a comment.',
            '{',
            '  "key1": ["value1", "value2"],',
            '  "key2": 3  // This is an inline comment.',
            '}',
        ]
        file_without_comments = 'file_without_comments.json'
        contents_without_comments = [
            '{',
            '  "key1": ["value1", "value2"],',
            '  "key2": 3',
            '}',
        ]
        input_api.files = [
            MockFile(file_with_comments, contents_with_comments),
            MockFile(file_without_comments, contents_without_comments),
        ]

        self.assertIsNotNone(
            str(
                PRESUBMIT._GetJSONParseError(
                    input_api, file_with_comments, eat_comments=False
                )
            )
        )
        self.assertIsNone(
            PRESUBMIT._GetJSONParseError(
                input_api, file_without_comments, eat_comments=False
            )
        )


class IDLParsingTest(unittest.TestCase):
    def setUp(self):
        self._temp_dir = tempfile.TemporaryDirectory()

    def tearDown(self):
        self._temp_dir.cleanup()

    def _WriteTempFile(self, filename, contents):
        full_path = os.path.join(self._temp_dir.name, filename)
        os.makedirs(os.path.dirname(full_path), exist_ok=True)
        with open(full_path, 'w', encoding='utf-8', newline='') as f:
            f.write('\n'.join(contents))
        return full_path

    def _RunIDLParse(self, input_api, filename):
        output_api = MockOutputApi()
        results = input_api.RunTests(
            [
                PRESUBMIT._GetIDLParseCommand(
                    input_api, output_api, {filename: filename}
                )
            ]
        )
        return results[0].message if results else None

    def testSuccess(self):
        input_api = MockInputApi()
        filename = 'valid_idl_basics.idl'
        contents = [
            '// Tests a valid IDL file.',
            'namespace idl_basics {',
            '  enum EnumType {',
            '    name1,',
            '    name2',
            '  };',
            '',
            '  dictionary MyType1 {',
            '    DOMString a;',
            '  };',
            '',
            '  callback Callback1 = void();',
            '  callback Callback2 = void(long x);',
            '  callback Callback3 = void(MyType1 arg);',
            '  callback Callback4 = void(EnumType type);',
            '',
            '  interface Functions {',
            '    static void function1();',
            '    static void function2(long x);',
            '    static void function3(MyType1 arg);',
            '    static void function4(Callback1 cb);',
            '    static void function5(Callback2 cb);',
            '    static void function6(Callback3 cb);',
            '    static void function7(Callback4 cb);',
            '  };',
            '',
            '  interface Events {',
            '    static void onFoo1();',
            '    static void onFoo2(long x);',
            '    static void onFoo2(MyType1 arg);',
            '    static void onFoo3(EnumType type);',
            '  };',
            '};',
        ]
        full_path = self._WriteTempFile(filename, contents)
        self.assertIsNone(self._RunIDLParse(input_api, full_path))

    def testFailure(self):
        input_api = MockInputApi()
        test_data = [
            (
                'invalid_idl_1.idl',
                [
                    '//',
                    'namespace test {',
                    '  dictionary {',
                    '    DOMString s;',
                    '  };',
                    '};',
                ],
                'Unexpected "{" after keyword "dictionary".',
            ),
            # TODO(yoz): Disabled because it causes the IDL parser to hang.
            # See crbug.com/363830.
            # ('invalid_idl_2.idl',
            #  (['namespace test {',
            #    '  dictionary MissingSemicolon {',
            #    '    DOMString a',
            #    '    DOMString b;',
            #    '  };',
            #    '};'],
            #   'Unexpected symbol DOMString after symbol a.'),
            (
                'invalid_idl_3.idl',
                [
                    '//',
                    'namespace test {',
                    '  enum MissingComma {',
                    '    name1',
                    '    name2',
                    '  };',
                    '};',
                ],
                'Unexpected symbol name2 after symbol name1.',
            ),
            (
                'invalid_idl_4.idl',
                [
                    '//',
                    'namespace test {',
                    '  enum TrailingComma {',
                    '    name1,',
                    '    name2,',
                    '  };',
                    '};',
                ],
                'Trailing comma in block.',
            ),
            (
                'invalid_idl_5.idl',
                [
                    '//',
                    'namespace test {',
                    '  callback Callback1 = void(;',
                    '};',
                ],
                'Unexpected ";" after "(".',
            ),
            (
                'invalid_idl_6.idl',
                [
                    '//',
                    'namespace test {',
                    '  callback Callback1 = void(long );',
                    '};',
                ],
                'Unexpected ")" after symbol long.',
            ),
            (
                'invalid_idl_7.idl',
                [
                    '//',
                    'namespace test {',
                    '  interace Events {',
                    '    static void onFoo1();',
                    '  };',
                    '};',
                ],
                'Unexpected symbol Events after symbol interace.',
            ),
            (
                'invalid_idl_8.idl',
                [
                    '//',
                    'namespace test {',
                    '  interface NotEvent {',
                    '    static void onFoo1();',
                    '  };',
                    '};',
                ],
                'Did not process Interface Interface(NotEvent)',
            ),
            (
                'invalid_idl_9.idl',
                [
                    '//',
                    'namespace test {',
                    '  interface {',
                    '    static void function1();',
                    '  };',
                    '};',
                ],
                'Interface missing name.',
            ),
            (
                'invalid_idl_non_ascii.idl',
                ['// Non-ascii \xa0 char', 'namespace test {};'],
                'UnicodeEncodeError',
            ),
        ]

        file_map = {}
        for filename, contents, _ in test_data:
            full_path = self._WriteTempFile(filename, contents)
            file_map[full_path] = filename

        output_api = MockOutputApi()
        results = input_api.RunTests(
            [PRESUBMIT._GetIDLParseCommand(input_api, output_api, file_map)]
        )
        self.assertEqual(len(test_data), len(results))
        for i, (_, _, expected_error) in enumerate(test_data):
            self.assertIn(expected_error, results[i].message)

    def testCheckIDLParseErrors(self):
        input_api = MockInputApi()
        output_api = MockOutputApi()
        valid_path = 'extensions/common/api/valid.idl'
        invalid_path = 'extensions/common/api/invalid.idl'
        valid_contents = [
            '// Valid comment.',
            'namespace valid_ns {',
            '  dictionary MyDict { DOMString a; };',
            '};',
        ]
        invalid_contents = [
            '// Invalid comment.',
            'namespace invalid_ns {',
            '  dictionary { DOMString s; };',
            '};',
        ]
        self._WriteTempFile(valid_path, valid_contents)
        self._WriteTempFile(invalid_path, invalid_contents)
        input_api.files = [
            MockAffectedFile(
                valid_path, valid_contents, local_root=self._temp_dir.name
            ),
            MockAffectedFile(
                invalid_path, invalid_contents, local_root=self._temp_dir.name
            ),
        ]
        results = PRESUBMIT.CheckIDLParseErrors(input_api, output_api)
        self.assertEqual(1, len(results))
        self.assertIn(invalid_path, results[0].message)
        self.assertIn(
            'Unexpected "{" after keyword "dictionary".', results[0].message
        )

    def testParseOutputMultiline(self):
        input_api = MockInputApi()
        output_api = MockOutputApi()
        file_map = {
            '/abs/path/foo.idl': 'extensions/common/api/foo.idl',
            '/abs/path/bar.idl': 'extensions/common/api/bar.idl',
        }
        cmd = PRESUBMIT._GetIDLParseCommand(input_api, output_api, file_map)
        self.assertEqual(
            'idl_schema: extensions/common/api/foo.idl, extensions/common/api/bar.idl',
            cmd.name,
        )
        stderr = (
            'idl_schema warning: global initialization\n'
            '/abs/path/foo.idl: Syntax error on line 12\n'
            '  unexpected token "interface"\n'
            '/abs/path/bar.idl: Missing semicolon\n'
            '  expected ";" before "}"\n'
        )
        errors = cmd.output_parser(1, '', stderr)
        self.assertEqual(5, len(errors))
        self.assertEqual(
            'idl_schema (unknown file): '
            'idl_schema warning: global initialization',
            errors[0].message,
        )
        self.assertEqual(
            'extensions/common/api/foo.idl could not be parsed: '
            'Syntax error on line 12',
            errors[1].message,
        )
        self.assertEqual(
            'extensions/common/api/foo.idl: unexpected token "interface"',
            errors[2].message,
        )
        self.assertEqual(
            'extensions/common/api/bar.idl could not be parsed: '
            'Missing semicolon',
            errors[3].message,
        )
        self.assertEqual(
            'extensions/common/api/bar.idl: expected ";" before "}"',
            errors[4].message,
        )

    def testParseOutputFailureFallback(self):
        input_api = MockInputApi()
        output_api = MockOutputApi()
        cmd = PRESUBMIT._GetIDLParseCommand(
            input_api, output_api, {'/path/foo.idl': 'foo.idl'}
        )
        self.assertEqual('idl_schema: foo.idl', cmd.name)
        errors = cmd.output_parser(2, 'diagnostic stdout', '')
        self.assertEqual(1, len(errors))
        self.assertIn('idl_schema failed with exit code 2', errors[0].message)
        self.assertIn('stdout: diagnostic stdout', errors[0].message)


class UserMetricsActionTest(unittest.TestCase):
    def testUserMetricsActionInActions(self):
        input_api = MockInputApi()
        file_with_user_action = 'file_with_user_action.cc'
        contents_with_user_action = ['base::UserMetricsAction("AboutChrome")']

        input_api.files = [
            MockFile(file_with_user_action, contents_with_user_action)
        ]

        self.assertEqual(
            [], PRESUBMIT.CheckUserActionUpdate(input_api, MockOutputApi())
        )

    def testUserMetricsActionNotAddedToActions(self):
        input_api = MockInputApi()
        file_with_user_action = 'file_with_user_action.cc'
        contents_with_user_action = [
            'base::UserMetricsAction("NotInActionsXml")'
        ]

        input_api.files = [
            MockFile(file_with_user_action, contents_with_user_action)
        ]

        output = PRESUBMIT.CheckUserActionUpdate(input_api, MockOutputApi())
        self.assertEqual(
            (
                'File %s line %d: %s is missing in '
                'tools/metrics/actions/actions.xml. Please run '
                'tools/metrics/actions/extract_actions.py to update.'
                % (file_with_user_action, 1, 'NotInActionsXml')
            ),
            output[0].message,
        )

    def testUserMetricsActionInTestFile(self):
        input_api = MockInputApi()
        file_with_user_action = 'file_with_user_action_unittest.cc'
        contents_with_user_action = [
            'base::UserMetricsAction("NotInActionsXml")'
        ]

        input_api.files = [
            MockFile(file_with_user_action, contents_with_user_action)
        ]

        self.assertEqual(
            [], PRESUBMIT.CheckUserActionUpdate(input_api, MockOutputApi())
        )


class PydepsNeedsUpdatingTest(unittest.TestCase):
    def setUp(self):
        mock_all_pydeps = ['A.pydeps', 'B.pydeps', 'D.pydeps']
        self.old_ALL_PYDEPS_FILES = PRESUBMIT._ALL_PYDEPS_FILES
        PRESUBMIT._ALL_PYDEPS_FILES = mock_all_pydeps
        self.mock_input_api = MockInputApi()
        self.mock_input_api.platform = 'linux'
        self.mock_output_api = MockOutputApi()

    def tearDown(self):
        PRESUBMIT._ALL_PYDEPS_FILES = self.old_ALL_PYDEPS_FILES

    def _RunCheck(self):
        return PRESUBMIT.CheckPydepsNeedsUpdating(
            self.mock_input_api, self.mock_output_api
        )

    def testAddedPydep(self):
        self.mock_input_api.InitFiles(
            [
                MockAffectedFile('new.pydeps', [], action='A'),
            ]
        )

        results = self._RunCheck()
        self.assertEqual(1, len(results))
        self.assertIn('PYDEPS_FILES', str(results[0]))

    def testPydepNotInSrc(self):
        self.mock_input_api.InitFiles(
            [
                MockAffectedFile('new.pydeps', [], action='A'),
            ]
        )
        self.mock_input_api.os_path.exists = lambda x: False
        results = self._RunCheck()
        self.assertEqual(0, len(results))

    def testRemovedPydep(self):
        self.mock_input_api.InitFiles(
            [
                MockAffectedFile(
                    PRESUBMIT._ALL_PYDEPS_FILES[0], [], action='D'
                ),
            ]
        )
        results = self._RunCheck()
        self.assertEqual(1, len(results))
        self.assertIn('PYDEPS_FILES', str(results[0]))


class IncludeGuardTest(unittest.TestCase):
    def testIncludeGuardChecks(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'content/browser/thing/foo.h',
                [
                    '// Comment',
                    '#ifndef CONTENT_BROWSER_THING_FOO_H_',
                    '#define CONTENT_BROWSER_THING_FOO_H_',
                    'struct McBoatFace;',
                    '#endif  // CONTENT_BROWSER_THING_FOO_H_',
                ],
            ),
            MockAffectedFile(
                'content/browser/thing/bar.h',
                [
                    '#ifndef CONTENT_BROWSER_THING_BAR_H_',
                    '#define CONTENT_BROWSER_THING_BAR_H_',
                    'namespace content {',
                    '#endif  // CONTENT_BROWSER_THING_BAR_H_',
                    '}  // namespace content',
                ],
            ),
            MockAffectedFile(
                'content/browser/test1.h',
                [
                    'namespace content {',
                    '}  // namespace content',
                ],
            ),
            MockAffectedFile(
                'content\\browser\\win.h',
                [
                    '#ifndef CONTENT_BROWSER_WIN_H_',
                    '#define CONTENT_BROWSER_WIN_H_',
                    'struct McBoatFace;',
                    '#endif  // CONTENT_BROWSER_WIN_H_',
                ],
            ),
            MockAffectedFile(
                'content/browser/test2.h',
                [
                    '// Comment',
                    '#ifndef CONTENT_BROWSER_TEST2_H_',
                    'struct McBoatFace;',
                    '#endif  // CONTENT_BROWSER_TEST2_H_',
                ],
            ),
            MockAffectedFile(
                'content/browser/internal.h',
                [
                    '// Comment',
                    '#ifndef CONTENT_BROWSER_INTERNAL_H_',
                    '#define CONTENT_BROWSER_INTERNAL_H_',
                    '// Comment',
                    '#ifndef INTERNAL_CONTENT_BROWSER_INTERNAL_H_',
                    '#define INTERNAL_CONTENT_BROWSER_INTERNAL_H_',
                    'namespace internal {',
                    '}  // namespace internal',
                    '#endif  // INTERNAL_CONTENT_BROWSER_THING_BAR_H_',
                    'namespace content {',
                    '}  // namespace content',
                    '#endif  // CONTENT_BROWSER_THING_BAR_H_',
                ],
            ),
            MockAffectedFile(
                'content/browser/thing/foo.cc',
                [
                    '// This is a non-header.',
                ],
            ),
            MockAffectedFile(
                'content/browser/disabled.h',
                [
                    '// no-include-guard-because-multiply-included',
                    'struct McBoatFace;',
                ],
            ),
            # New files don't allow misspelled include guards.
            MockAffectedFile(
                'content/browser/spleling.h',
                [
                    '#ifndef CONTENT_BROWSER_SPLLEING_H_',
                    '#define CONTENT_BROWSER_SPLLEING_H_',
                    'struct McBoatFace;',
                    '#endif  // CONTENT_BROWSER_SPLLEING_H_',
                ],
            ),
            # New files don't allow + in include guards.
            MockAffectedFile(
                'content/browser/foo+bar.h',
                [
                    '#ifndef CONTENT_BROWSER_FOO+BAR_H_',
                    '#define CONTENT_BROWSER_FOO+BAR_H_',
                    'struct McBoatFace;',
                    '#endif  // CONTENT_BROWSER_FOO+BAR_H_',
                ],
            ),
            # Old files allow misspelled include guards (for now).
            MockAffectedFile(
                'chrome/old.h',
                [
                    '// New contents',
                    '#ifndef CHROME_ODL_H_',
                    '#define CHROME_ODL_H_',
                    '#endif  // CHROME_ODL_H_',
                ],
                [
                    '// Old contents',
                    '#ifndef CHROME_ODL_H_',
                    '#define CHROME_ODL_H_',
                    '#endif  // CHROME_ODL_H_',
                ],
                action='M',
            ),
            # Using a Blink style include guard outside Blink is wrong.
            MockAffectedFile(
                'content/NotInBlink.h',
                [
                    '#ifndef NotInBlink_h',
                    '#define NotInBlink_h',
                    'struct McBoatFace;',
                    '#endif  // NotInBlink_h',
                ],
            ),
            # Using a Blink style include guard in Blink is no longer ok.
            MockAffectedFile(
                'third_party/blink/InBlink.h',
                [
                    '#ifndef InBlink_h',
                    '#define InBlink_h',
                    'struct McBoatFace;',
                    '#endif  // InBlink_h',
                ],
            ),
            # Using a bad include guard in Blink is not ok.
            MockAffectedFile(
                'third_party/blink/AlsoInBlink.h',
                [
                    '#ifndef WrongInBlink_h',
                    '#define WrongInBlink_h',
                    'struct McBoatFace;',
                    '#endif  // WrongInBlink_h',
                ],
            ),
            # Using a bad include guard in Blink is not supposed to be accepted even
            # if it's an old file. However the current presubmit has accepted this
            # for a while.
            MockAffectedFile(
                'third_party/blink/StillInBlink.h',
                [
                    '// New contents',
                    '#ifndef AcceptedInBlink_h',
                    '#define AcceptedInBlink_h',
                    'struct McBoatFace;',
                    '#endif  // AcceptedInBlink_h',
                ],
                [
                    '// Old contents',
                    '#ifndef AcceptedInBlink_h',
                    '#define AcceptedInBlink_h',
                    'struct McBoatFace;',
                    '#endif  // AcceptedInBlink_h',
                ],
                action='M',
            ),
            # Using a non-Chromium include guard in third_party
            # (outside blink) is accepted.
            MockAffectedFile(
                'third_party/foo/some_file.h',
                [
                    '#ifndef REQUIRED_RPCNDR_H_',
                    '#define REQUIRED_RPCNDR_H_',
                    'struct SomeFileFoo;',
                    '#endif  // REQUIRED_RPCNDR_H_',
                ],
            ),
            # Not having proper include guard in *_message_generator.h
            # for old IPC messages is allowed.
            MockAffectedFile(
                'content/common/content_message_generator.h',
                [
                    '#undef CONTENT_COMMON_FOO_MESSAGES_H_',
                    '#include "content/common/foo_messages.h"',
                    '#ifndef CONTENT_COMMON_FOO_MESSAGES_H_',
                    '#error "Failed to include content/common/foo_messages.h"',
                    '#endif',
                ],
            ),
            MockAffectedFile(
                'chrome/renderer/thing/qux.h',
                [
                    '// Comment',
                    '#ifndef CHROME_RENDERER_THING_QUX_H_',
                    '#define CHROME_RENDERER_THING_QUX_H_',
                    'struct Boaty;',
                    '#endif',
                ],
            ),
        ]
        msgs = PRESUBMIT.CheckForIncludeGuards(mock_input_api, mock_output_api)
        expected_fail_count = 10
        self.assertEqual(
            expected_fail_count,
            len(msgs),
            'Expected %d items, found %d: %s'
            % (expected_fail_count, len(msgs), msgs),
        )
        self.assertEqual(msgs[0].items, ['content/browser/thing/bar.h'])
        self.assertEqual(
            msgs[0].message,
            'Include guard CONTENT_BROWSER_THING_BAR_H_ '
            'not covering the whole file',
        )

        self.assertIn('content/browser/test1.h', msgs[1].message)
        self.assertIn(
            'Recommended name: CONTENT_BROWSER_TEST1_H_', msgs[1].message
        )

        self.assertEqual(msgs[2].items, ['content/browser/test2.h:3'])
        self.assertEqual(
            msgs[2].message,
            'Missing "#define CONTENT_BROWSER_TEST2_H_" for include guard',
        )

        self.assertIn('content/browser/internal.h', msgs[3].message)
        self.assertIn(
            'Recommended #endif comment: // CONTENT_BROWSER_INTERNAL_H_',
            msgs[3].message,
        )

        self.assertEqual(msgs[4].items, ['content/browser/spleling.h:1'])
        self.assertEqual(
            msgs[4].message,
            'Header using the wrong include guard name '
            'CONTENT_BROWSER_SPLLEING_H_',
        )

        self.assertIn('content/browser/foo+bar.h', msgs[5].message)
        self.assertIn(
            'Recommended name: CONTENT_BROWSER_FOO_BAR_H_', msgs[5].message
        )

        self.assertEqual(msgs[6].items, ['content/NotInBlink.h:1'])
        self.assertEqual(
            msgs[6].message,
            'Header using the wrong include guard name NotInBlink_h',
        )

        self.assertEqual(msgs[7].items, ['third_party/blink/InBlink.h:1'])
        self.assertEqual(
            msgs[7].message,
            'Header using the wrong include guard name InBlink_h',
        )

        self.assertEqual(msgs[8].items, ['third_party/blink/AlsoInBlink.h:1'])
        self.assertEqual(
            msgs[8].message,
            'Header using the wrong include guard name WrongInBlink_h',
        )

        self.assertIn('chrome/renderer/thing/qux.h', msgs[9].message)
        self.assertIn(
            'Recommended #endif comment: // CHROME_RENDERER_THING_QUX_H_',
            msgs[9].message,
        )


class AccessibilityRelnotesFieldTest(unittest.TestCase):
    def testRelnotesPresent(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('ui/accessibility/foo.bar', [''])
        ]
        mock_input_api.change.DescriptionText = lambda: 'Commit description'
        mock_input_api.change.footers['AX-Relnotes'] = [
            'Important user facing change'
        ]

        msgs = PRESUBMIT.CheckAccessibilityRelnotesField(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            0,
            len(msgs),
            'Expected %d messages, found %d: %s' % (0, len(msgs), msgs),
        )

    def testRelnotesMissingFromAccessibilityChange(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('some/file', ['']),
            MockAffectedFile('ui/accessibility/foo.bar', ['']),
            MockAffectedFile('some/other/file', ['']),
        ]
        mock_input_api.change.DescriptionText = lambda: 'Commit description'

        msgs = PRESUBMIT.CheckAccessibilityRelnotesField(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            1,
            len(msgs),
            'Expected %d messages, found %d: %s' % (1, len(msgs), msgs),
        )
        self.assertIn("Missing 'AX-Relnotes:' field", msgs[0].message)

    # The relnotes footer is not required for changes which do not touch any
    # accessibility directories.
    def testIgnoresNonAccessibilityCode(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('some/file', ['']),
            MockAffectedFile('some/other/file', ['']),
        ]
        mock_input_api.change.DescriptionText = lambda: 'Commit description'

        msgs = PRESUBMIT.CheckAccessibilityRelnotesField(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            0,
            len(msgs),
            'Expected %d messages, found %d: %s' % (0, len(msgs), msgs),
        )

    # Test that our presubmit correctly raises an error for a set of known paths.
    def testExpectedPaths(self):
        filesToTest = [
            'chrome/browser/accessibility/foo.py',
            'chrome/browser/ash/arc/accessibility/foo.cc',
            'chrome/browser/ui/views/accessibility/foo.h',
            'chrome/browser/extensions/api/automation/foo.h',
            'chrome/browser/extensions/api/automation_internal/foo.cc',
            'chrome/renderer/extensions/accessibility_foo.h',
            'chrome/tests/data/accessibility/foo.html',
            'content/browser/accessibility/foo.cc',
            'content/renderer/accessibility/foo.h',
            'content/tests/data/accessibility/foo.cc',
            'extensions/renderer/api/automation/foo.h',
            'ui/accessibility/foo/bar/baz.cc',
            'ui/views/accessibility/foo/bar/baz.h',
        ]

        for testFile in filesToTest:
            mock_input_api = MockInputApi()
            mock_output_api = MockOutputApi()

            mock_input_api.files = [MockAffectedFile(testFile, [''])]
            mock_input_api.change.DescriptionText = lambda: 'Commit description'

            msgs = PRESUBMIT.CheckAccessibilityRelnotesField(
                mock_input_api, mock_output_api
            )
            self.assertEqual(
                1,
                len(msgs),
                'Expected %d messages, found %d: %s, for file %s'
                % (1, len(msgs), msgs, testFile),
            )
            self.assertIn("Missing 'AX-Relnotes:' field", msgs[0].message)

    # Test that AX-Relnotes field can appear in the commit description (as long
    # as it appears at the beginning of a line).
    def testRelnotesInCommitDescription(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('ui/accessibility/foo.bar', ['']),
        ]
        mock_input_api.change.DescriptionText = lambda: (
            'Description:\n'
            + 'AX-Relnotes: solves all accessibility issues forever'
        )

        msgs = PRESUBMIT.CheckAccessibilityRelnotesField(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            0,
            len(msgs),
            'Expected %d messages, found %d: %s' % (0, len(msgs), msgs),
        )

    # Test that we don't match AX-Relnotes if it appears in the middle of a line.
    def testRelnotesMustAppearAtBeginningOfLine(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('ui/accessibility/foo.bar', ['']),
        ]
        mock_input_api.change.DescriptionText = lambda: (
            'Description:\n'
            + 'This change has no AX-Relnotes: we should print a warning'
        )

        msgs = PRESUBMIT.CheckAccessibilityRelnotesField(
            mock_input_api, mock_output_api
        )
        self.assertIn("Missing 'AX-Relnotes:' field", msgs[0].message)

    # Tests that the AX-Relnotes field can be lowercase and use a '=' in place
    # of a ':'.
    def testRelnotesLowercaseWithEqualSign(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('ui/accessibility/foo.bar', ['']),
        ]
        mock_input_api.change.DescriptionText = lambda: (
            'Description:\n'
            + 'ax-relnotes= this is a valid format for accessibility relnotes'
        )

        msgs = PRESUBMIT.CheckAccessibilityRelnotesField(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            0,
            len(msgs),
            'Expected %d messages, found %d: %s' % (0, len(msgs), msgs),
        )


class AccessibilityAriaElementAttributeGettersTest(unittest.TestCase):
    # Test warning is surfaced for various possible uses of bad methods.
    def testMatchingLines(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'third_party/blink/renderer/core/accessibility/ax_object.h',
                [
                    '->getAttribute(html_names::kAriaCheckedAttr)',
                    'node->hasAttribute(html_names::kRoleAttr)',
                    '->FastHasAttribute(html_names::kAriaLabelAttr)',
                    '        .FastGetAttribute(html_names::kAriaCurrentAttr);',
                ],
                action='M',
            ),
            MockFile(
                'third_party/blink/renderer/core/accessibility/ax_table.cc',
                [
                    'bool result = node->hasAttribute(html_names::kFooAttr);',
                    'foo->getAttribute(html_names::kAriaInvalidValueAttr)',
                    'foo->GetAriaCurrentState(html_names::kAriaCurrentStateAttr)',
                ],
                action='M',
            ),
        ]

        results = PRESUBMIT.CheckAccessibilityAriaElementAttributeGetters(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual(5, len(results[0].items))
        self.assertIn('ax_object.h:1', results[0].items[0])
        self.assertIn('ax_object.h:2', results[0].items[1])
        self.assertIn('ax_object.h:3', results[0].items[2])
        self.assertIn('ax_object.h:4', results[0].items[3])
        self.assertIn('ax_table.cc:2', results[0].items[4])
        self.assertIn(
            'Please use ARIA-specific attribute access', results[0].message
        )

    # Test no warnings for files that are not accessibility related.
    def testNonMatchingFiles(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'content/browser/foobar/foo.cc',
                ['->getAttribute(html_names::kAriaCheckedAttr)'],
                action='M',
            ),
            MockFile(
                'third_party/blink/renderer/core/foo.cc',
                ['node->hasAttribute(html_names::kRoleAttr)'],
                action='M',
            ),
        ]
        results = PRESUBMIT.CheckAccessibilityAriaElementAttributeGetters(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    # Test no warning when methods are used with different attribute params.
    def testNoBadParam(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'third_party/blink/renderer/core/accessibility/ax_object.h',
                [
                    '->getAttribute(html_names::kCheckedAttr)',
                    '->hasAttribute(html_names::kIdAttr)',
                ],
                action='M',
            )
        ]

        results = PRESUBMIT.CheckAccessibilityAriaElementAttributeGetters(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    # Test no warning when attribute params are used for different methods.
    def testNoMethod(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'third_party/blink/renderer/core/accessibility/ax_object.cc',
                [
                    'foo(html_names::kAriaCheckedAttr)',
                    'bar(html_names::kRoleAttr)',
                ],
                action='M',
            )
        ]

        results = PRESUBMIT.CheckAccessibilityAriaElementAttributeGetters(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class AndroidDeprecatedTestAnnotationTest(unittest.TestCase):
    def testCheckAndroidTestAnnotationUsage(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('LalaLand.java', ['random stuff']),
            MockAffectedFile(
                'CorrectUsage.java',
                [
                    'import androidx.test.filters.LargeTest;',
                    'import androidx.test.filters.MediumTest;',
                    'import androidx.test.filters.SmallTest;',
                ],
            ),
            MockAffectedFile(
                'UsedDeprecatedLargeTestAnnotation.java',
                [
                    'import android.test.suitebuilder.annotation.LargeTest;',
                ],
            ),
            MockAffectedFile(
                'UsedDeprecatedMediumTestAnnotation.java',
                [
                    'import android.test.suitebuilder.annotation.MediumTest;',
                ],
            ),
            MockAffectedFile(
                'UsedDeprecatedSmallTestAnnotation.java',
                [
                    'import android.test.suitebuilder.annotation.SmallTest;',
                ],
            ),
            MockAffectedFile(
                'UsedDeprecatedSmokeAnnotation.java',
                [
                    'import android.test.suitebuilder.annotation.Smoke;',
                ],
            ),
        ]
        msgs = PRESUBMIT._CheckAndroidTestAnnotationUsage(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            1,
            len(msgs),
            'Expected %d items, found %d: %s' % (1, len(msgs), msgs),
        )
        self.assertEqual(
            4,
            len(msgs[0].items),
            'Expected %d items, found %d: %s'
            % (4, len(msgs[0].items), msgs[0].items),
        )
        self.assertIn('UsedDeprecatedLargeTestAnnotation.java:1', msgs[0].items)
        self.assertIn(
            'UsedDeprecatedMediumTestAnnotation.java:1', msgs[0].items
        )
        self.assertIn('UsedDeprecatedSmallTestAnnotation.java:1', msgs[0].items)
        self.assertIn('UsedDeprecatedSmokeAnnotation.java:1', msgs[0].items)


class AndroidBannedImportTest(unittest.TestCase):
    def testCheckAndroidNoBannedImports(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        test_files = [
            MockAffectedFile('RandomStufff.java', ['random stuff']),
            MockAffectedFile(
                'NoBannedImports.java',
                [
                    'import androidx.test.filters.LargeTest;',
                    'import androidx.test.filters.MediumTest;',
                    'import androidx.test.filters.SmallTest;',
                ],
            ),
            MockAffectedFile(
                'BannedUri.java',
                [
                    'import java.net.URI;',
                ],
            ),
            MockAffectedFile(
                'BannedTargetApi.java',
                [
                    'import android.annotation.TargetApi;',
                ],
            ),
            MockAffectedFile(
                'BannedActivityTestRule.java',
                [
                    'import androidx.test.rule.ActivityTestRule;',
                ],
            ),
            MockAffectedFile(
                'BannedVectorDrawableCompat.java',
                [
                    'import androidx.vectordrawable.graphics.drawable.VectorDrawableCompat;',
                ],
            ),
        ]
        msgs = []
        for file in test_files:
            mock_input_api.files = [file]
            msgs.append(
                PRESUBMIT.CheckNoBannedPatterns(mock_input_api, mock_output_api)
            )
        self.assertEqual(0, len(msgs[0]))
        self.assertEqual(0, len(msgs[1]))
        self.assertTrue(
            msgs[2][0].message.startswith(
                textwrap.dedent("""\
      A banned pattern was used.
          BannedUri.java:1:""")
            )
        )
        self.assertTrue(
            msgs[3][0].message.startswith(
                textwrap.dedent("""\
      A banned pattern was used.
          BannedTargetApi.java:1:""")
            )
        )
        self.assertTrue(
            msgs[4][0].message.startswith(
                textwrap.dedent("""\
      A banned pattern was used.
          BannedActivityTestRule.java:1:""")
            )
        )
        self.assertTrue(
            msgs[5][0].message.startswith(
                textwrap.dedent("""\
      A banned pattern was used.
          BannedVectorDrawableCompat.java:1:""")
            )
        )


class CheckNoDownstreamDepsTest(unittest.TestCase):
    def testInvalidDepFromUpstream(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile(
                'BUILD.gn', ['deps = [', '   "//clank/target:test",', ']']
            ),
            MockAffectedFile(
                'chrome/android/BUILD.gn', ['deps = [ "//clank/target:test" ]']
            ),
            MockAffectedFile(
                'chrome/chrome_java_deps.gni',
                ['java_deps = [', '   "//clank/target:test",', ']'],
            ),
        ]
        mock_input_api.change.RepositoryRoot = lambda: 'chromium/src'
        msgs = PRESUBMIT.CheckNoUpstreamDepsOnClank(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            1,
            len(msgs),
            'Expected %d items, found %d: %s' % (1, len(msgs), msgs),
        )
        self.assertEqual(
            3,
            len(msgs[0].items),
            'Expected %d items, found %d: %s'
            % (3, len(msgs[0].items), msgs[0].items),
        )
        self.assertTrue(
            any('BUILD.gn:2' in item for item in msgs[0].items),
            'BUILD.gn not found in errors',
        )
        self.assertTrue(
            any('chrome/android/BUILD.gn:1' in item for item in msgs[0].items),
            'chrome/android/BUILD.gn:1 not found in errors',
        )
        self.assertTrue(
            any(
                'chrome/chrome_java_deps.gni:2' in item
                for item in msgs[0].items
            ),
            'chrome/chrome_java_deps.gni:2 not found in errors',
        )

    def testAllowsComments(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile(
                'BUILD.gn',
                [
                    '# real implementation in //clank/target:test',
                ],
            ),
        ]
        mock_input_api.change.RepositoryRoot = lambda: 'chromium/src'
        msgs = PRESUBMIT.CheckNoUpstreamDepsOnClank(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            0,
            len(msgs),
            'Expected %d items, found %d: %s' % (0, len(msgs), msgs),
        )

    def testOnlyChecksBuildFiles(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('README.md', ['DEPS = [ "//clank/target:test" ]']),
            MockAffectedFile(
                'chrome/android/java/file.java', ['//clank/ only function']
            ),
        ]
        mock_input_api.change.RepositoryRoot = lambda: 'chromium/src'
        msgs = PRESUBMIT.CheckNoUpstreamDepsOnClank(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            0,
            len(msgs),
            'Expected %d items, found %d: %s' % (0, len(msgs), msgs),
        )

    def testValidDepFromDownstream(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile(
                'BUILD.gn', ['DEPS = [', '   "//clank/target:test",', ']']
            ),
            MockAffectedFile(
                'java/BUILD.gn', ['DEPS = [ "//clank/target:test" ]']
            ),
        ]
        mock_input_api.change.RepositoryRoot = lambda: 'chromium/src/clank'
        msgs = PRESUBMIT.CheckNoUpstreamDepsOnClank(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            0,
            len(msgs),
            'Expected %d items, found %d: %s' % (0, len(msgs), msgs),
        )


class CheckNoWholeChromeTestDataTest(unittest.TestCase):
    def _Check(self, new_lines, path='chrome/test/BUILD.gn'):
        input_api = MockInputApi()
        input_api.files = [MockAffectedFile(path, new_lines, [])]
        return PRESUBMIT.CheckNoWholeChromeTestData(input_api, MockOutputApi())

    def testWholeChromeTestDataInBrowserBuildGnErrors(self):
        results = self._Check(
            ['  data = [ "//chrome/test/data/" ]'],
            path='chrome/browser/foo/BUILD.gn',
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual(
            ['chrome/browser/foo/BUILD.gn:1: "//chrome/test/data/"'],
            results[0].items,
        )

    def testWholeChromeTestDataWithoutTrailingSlashErrors(self):
        results = self._Check(
            ['  data = [ "//chrome/test/data" ]'],
            path='ash/foo/BUILD.gn',
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual(
            ['ash/foo/BUILD.gn:1: "//chrome/test/data"'],
            results[0].items,
        )

    def testRelativeDataDirInChromeTestBuildGnErrors(self):
        results = self._Check(
            ['  data = [ "data/" ]'],
            path='chrome/test/BUILD.gn',
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)

    def testRelativeDataDirOutsideChromeTestBuildGnIsAllowed(self):
        self.assertEqual(
            [],
            self._Check(
                ['  data = [ "data/" ]'],
                path='chrome/browser/foo/BUILD.gn',
            ),
        )

    def testWebuiDirInChromeTestDataBuildGnErrors(self):
        results = self._Check(
            ['  data += [ "webui/" ]'],
            path='chrome/test/data/BUILD.gn',
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)

    def testSpecificSubdirOrFileIsAllowed(self):
        self.assertEqual(
            [],
            self._Check(
                [
                    '  data = [',
                    '    "//chrome/test/data/simple.html",',
                    '    "//chrome/test/data/banners/",',
                    '    "data/extensions/",',
                    '  ]',
                ],
                path='chrome/test/BUILD.gn',
            ),
        )

    def testCommentIsIgnored(self):
        self.assertEqual(
            [],
            self._Check(
                ['  # Do not add "//chrome/test/data/" or "data/" here.'],
                path='chrome/test/BUILD.gn',
            ),
        )


class AndroidDebuggableBuildTest(unittest.TestCase):
    def testCheckAndroidDebuggableBuild(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('RandomStuff.java', ['random stuff']),
            MockAffectedFile(
                'CorrectUsage.java',
                [
                    'import org.chromium.base.BuildInfo;',
                    'some random stuff',
                    'boolean isOsDebuggable = BuildInfo.isDebugAndroid();',
                ],
            ),
            MockAffectedFile(
                'JustCheckUserdebugBuild.java',
                [
                    'import android.os.Build;',
                    'some random stuff',
                    'boolean isOsDebuggable = Build.TYPE.equals("userdebug")',
                ],
            ),
            MockAffectedFile(
                'JustCheckEngineeringBuild.java',
                [
                    'import android.os.Build;',
                    'some random stuff',
                    'boolean isOsDebuggable = "eng".equals(Build.TYPE)',
                ],
            ),
            MockAffectedFile(
                'UsedBuildType.java',
                [
                    'import android.os.Build;',
                    'some random stuff',
                    'boolean isOsDebuggable = Build.TYPE.equals("userdebug")'
                    '|| "eng".equals(Build.TYPE)',
                ],
            ),
            MockAffectedFile(
                'UsedExplicitBuildType.java',
                [
                    'some random stuff',
                    'boolean isOsDebuggable = android.os.Build.TYPE.equals("userdebug")'
                    '|| "eng".equals(android.os.Build.TYPE)',
                ],
            ),
        ]

        msgs = PRESUBMIT._CheckAndroidDebuggableBuild(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            1,
            len(msgs),
            'Expected %d items, found %d: %s' % (1, len(msgs), msgs),
        )
        self.assertEqual(
            4,
            len(msgs[0].items),
            'Expected %d items, found %d: %s'
            % (4, len(msgs[0].items), msgs[0].items),
        )
        self.assertIn('JustCheckUserdebugBuild.java:3', msgs[0].items)
        self.assertIn('JustCheckEngineeringBuild.java:3', msgs[0].items)
        self.assertIn('UsedBuildType.java:3', msgs[0].items)
        self.assertIn('UsedExplicitBuildType.java:2', msgs[0].items)


class AndroidToastUsageTest(unittest.TestCase):
    def testCheckAndroidToastUsage(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('RandomStuff.java', ['random stuff']),
            MockAffectedFile(
                'CorrectUsage.java',
                [
                    'import org.chromium.ui.widget.Toast;',
                    'Toast.makeText(context, "ok", Toast.LENGTH_SHORT).show();',
                ],
            ),
            MockAffectedFile(
                'UsedAndroidToastImport.java',
                [
                    'import android.widget.Toast;',
                ],
            ),
            MockAffectedFile(
                'UsedAndroidToastImportLine2.java',
                [
                    'some random stuff',
                    'import android.widget.Toast;',
                ],
            ),
            MockAffectedFile(
                'chromecast/AllowedImport.java',
                [
                    'import android.widget.Toast;',
                ],
            ),
            MockAffectedFile(
                'remoting/AllowedImport.java',
                [
                    'import android.widget.Toast;',
                ],
            ),
        ]

        msgs = PRESUBMIT._CheckAndroidToastUsage(
            mock_input_api, mock_output_api
        )
        self.assertEqual(
            1,
            len(msgs),
            'Expected %d items, found %d: %s' % (1, len(msgs), msgs),
        )
        self.assertEqual(
            2,
            len(msgs[0].items),
            'Expected %d items, found %d: %s'
            % (2, len(msgs[0].items), msgs[0].items),
        )
        self.assertIn('UsedAndroidToastImport.java:1', msgs[0].items)
        self.assertIn('UsedAndroidToastImportLine2.java:2', msgs[0].items)

    def testCheckAndroidToastUsageNoViolations(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('RandomStuff.java', ['random stuff']),
            MockAffectedFile(
                'CorrectUsage.java',
                [
                    'import org.chromium.ui.widget.Toast;',
                    'Toast.makeText(context, "ok", Toast.LENGTH_SHORT).show();',
                ],
            ),
            MockAffectedFile(
                'AnotherCorrectUsage.java',
                [
                    'import org.chromium.ui.widget.Toast;',
                    'Toast.makeText(context, "ok2", Toast.LENGTH_LONG).show();',
                ],
            ),
        ]

        msgs = PRESUBMIT._CheckAndroidToastUsage(
            mock_input_api, mock_output_api
        )
        self.assertEqual(0, len(msgs))


class LogUsageTest(unittest.TestCase):
    def testCheckAndroidCrLogUsage(self):
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile('RandomStuff.java', ['random stuff']),
            MockAffectedFile(
                'IsInBasePackage.java',
                [
                    'package org.chromium.base;',
                    'private static final String TAG = "cr_Foo";',
                    'Log.d(TAG, "foo");',
                ],
            ),
            MockAffectedFile(
                'HasBothLog.java',
                [
                    'import org.chromium.base.Log;',
                    'some random stuff',
                    'private static final String TAG = "cr_Foo";',
                    'Log.d(TAG, "foo");',
                    'android.util.Log.d("TAG", "foo");',
                ],
            ),
            MockAffectedFile(
                'HasCorrectTag.java',
                [
                    'import org.chromium.base.Log;',
                    'some random stuff',
                    'private static final String TAG = "cr_Foo";',
                    'Log.d(TAG, "foo");',
                ],
            ),
            MockAffectedFile(
                'HasOldTag.java',
                [
                    'import org.chromium.base.Log;',
                    'some random stuff',
                    'private static final String TAG = "cr.Foo";',
                    'Log.d(TAG, "foo");',
                ],
            ),
            MockAffectedFile(
                'HasDottedTag.java',
                [
                    'import org.chromium.base.Log;',
                    'some random stuff',
                    'private static final String TAG = "cr_foo.bar";',
                    'Log.d(TAG, "foo");',
                ],
            ),
            MockAffectedFile(
                'HasDottedTagPublic.java',
                [
                    'import org.chromium.base.Log;',
                    'some random stuff',
                    'public static final String TAG = "cr_foo.bar";',
                    'Log.d(TAG, "foo");',
                ],
            ),
            MockAffectedFile(
                'HasNoTagDecl.java',
                [
                    'import org.chromium.base.Log;',
                    'some random stuff',
                    'Log.d(TAG, "foo");',
                ],
            ),
            MockAffectedFile(
                'HasIncorrectTagDecl.java',
                [
                    'import org.chromium.base.Log;',
                    'private static final String TAHG = "cr_Foo";',
                    'some random stuff',
                    'Log.d(TAG, "foo");',
                ],
            ),
            MockAffectedFile(
                'HasInlineTag.java',
                [
                    'import org.chromium.base.Log;',
                    'some random stuff',
                    'private static final String TAG = "cr_Foo";',
                    'Log.d("TAG", "foo");',
                ],
            ),
            MockAffectedFile(
                'HasInlineTagWithSpace.java',
                [
                    'import org.chromium.base.Log;',
                    'some random stuff',
                    'private static final String TAG = "cr_Foo";',
                    'Log.d("log message", "foo");',
                ],
            ),
            MockAffectedFile(
                'HasUnprefixedTag.java',
                [
                    'import org.chromium.base.Log;',
                    'some random stuff',
                    'private static final String TAG = "rubbish";',
                    'Log.d(TAG, "foo");',
                ],
            ),
            MockAffectedFile(
                'HasTooLongTag.java',
                [
                    'import org.chromium.base.Log;',
                    'some random stuff',
                    'private static final String TAG = "21_characters_long___";',
                    'Log.d(TAG, "foo");',
                ],
            ),
            MockAffectedFile(
                'HasTooLongTagWithNoLogCallsInDiff.java',
                [
                    'import org.chromium.base.Log;',
                    'some random stuff',
                    'private static final String TAG = "21_characters_long___";',
                ],
            ),
        ]

        msgs = PRESUBMIT._CheckAndroidCrLogUsage(
            mock_input_api, mock_output_api
        )

        self.assertEqual(
            4,
            len(msgs),
            'Expected %d items, found %d: %s' % (4, len(msgs), msgs),
        )

        # Declaration format
        nb = len(msgs[0].items)
        self.assertEqual(
            2, nb, 'Expected %d items, found %d: %s' % (2, nb, msgs[0].items)
        )
        self.assertIn('HasNoTagDecl.java', msgs[0].items)
        self.assertIn('HasIncorrectTagDecl.java', msgs[0].items)

        # Tag length
        nb = len(msgs[1].items)
        self.assertEqual(
            2, nb, 'Expected %d items, found %d: %s' % (2, nb, msgs[1].items)
        )
        self.assertIn('HasTooLongTag.java', msgs[1].items)
        self.assertIn('HasTooLongTagWithNoLogCallsInDiff.java', msgs[1].items)

        # Tag must be a variable named TAG
        nb = len(msgs[2].items)
        self.assertEqual(
            3, nb, 'Expected %d items, found %d: %s' % (3, nb, msgs[2].items)
        )
        self.assertIn('HasBothLog.java:5', msgs[2].items)
        self.assertIn('HasInlineTag.java:4', msgs[2].items)
        self.assertIn('HasInlineTagWithSpace.java:4', msgs[2].items)

        # Tag must not contain
        nb = len(msgs[3].items)
        self.assertEqual(
            3, nb, 'Expected %d items, found %d: %s' % (2, nb, msgs[3].items)
        )
        self.assertIn('HasDottedTag.java', msgs[3].items)
        self.assertIn('HasDottedTagPublic.java', msgs[3].items)
        self.assertIn('HasOldTag.java', msgs[3].items)


class GoogleAnswerUrlFormatTest(unittest.TestCase):
    def testCatchAnswerUrlId(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'somewhere/file.cc',
                [
                    'char* host = '
                    '  "https://support.google.com/chrome/answer/123456";'
                ],
            ),
            MockFile(
                'somewhere_else/file.cc',
                [
                    'char* host = '
                    '  "https://support.google.com/chrome/a/answer/123456";'
                ],
            ),
        ]

        warnings = PRESUBMIT.CheckGoogleSupportAnswerUrlOnUpload(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))
        self.assertEqual(2, len(warnings[0].items))

    def testAllowAnswerUrlParam(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'somewhere/file.cc',
                [
                    'char* host = '
                    '  "https://support.google.com/chrome/?p=cpn_crash_reports";'
                ],
            ),
        ]

        warnings = PRESUBMIT.CheckGoogleSupportAnswerUrlOnUpload(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))


class HardcodedGoogleHostsTest(unittest.TestCase):
    def testWarnOnAssignedLiterals(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'content/file.cc', ['char* host = "https://www.google.com";']
            ),
            MockFile(
                'content/file.cc',
                ['char* host = "https://www.googleapis.com";'],
            ),
            MockFile(
                'content/file.cc',
                ['char* host = "https://clients1.google.com";'],
            ),
        ]

        warnings = PRESUBMIT.CheckHardcodedGoogleHostsInLowerLayers(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))
        self.assertEqual(3, len(warnings[0].items))

    def testAllowInComment(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'content/file.cc',
                ['char* host = "https://www.aol.com"; // google.com'],
            )
        ]

        warnings = PRESUBMIT.CheckHardcodedGoogleHostsInLowerLayers(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))


class ChromeOsSyncedPrefRegistrationTest(unittest.TestCase):
    def testWarnsOnChromeOsDirectories(self):
        files = [
            MockFile('ash/file.cc', ['PrefRegistrySyncable::SYNCABLE_PREF']),
            MockFile(
                'chrome/browser/chromeos/file.cc',
                ['PrefRegistrySyncable::SYNCABLE_PREF'],
            ),
            MockFile(
                'chromeos/file.cc', ['PrefRegistrySyncable::SYNCABLE_PREF']
            ),
            MockFile(
                'components/arc/file.cc',
                ['PrefRegistrySyncable::SYNCABLE_PREF'],
            ),
            MockFile(
                'components/exo/file.cc',
                ['PrefRegistrySyncable::SYNCABLE_PREF'],
            ),
        ]
        input_api = MockInputApi()
        for file in files:
            input_api.files = [file]
            warnings = PRESUBMIT.CheckChromeOsSyncedPrefRegistration(
                input_api, MockOutputApi()
            )
            self.assertEqual(1, len(warnings))

    def testDoesNotWarnOnSyncOsPref(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'chromeos/file.cc', ['PrefRegistrySyncable::SYNCABLE_OS_PREF']
            ),
        ]
        warnings = PRESUBMIT.CheckChromeOsSyncedPrefRegistration(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testDoesNotWarnOnOtherDirectories(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'chrome/browser/ui/file.cc',
                ['PrefRegistrySyncable::SYNCABLE_PREF'],
            ),
            MockFile(
                'components/sync/file.cc',
                ['PrefRegistrySyncable::SYNCABLE_PREF'],
            ),
            MockFile(
                'content/browser/file.cc',
                ['PrefRegistrySyncable::SYNCABLE_PREF'],
            ),
            MockFile(
                'a/notchromeos/file.cc', ['PrefRegistrySyncable::SYNCABLE_PREF']
            ),
        ]
        warnings = PRESUBMIT.CheckChromeOsSyncedPrefRegistration(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testSeparateWarningForPriorityPrefs(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'chromeos/file.cc',
                [
                    'PrefRegistrySyncable::SYNCABLE_PREF',
                    'PrefRegistrySyncable::SYNCABLE_PRIORITY_PREF',
                ],
            ),
        ]
        warnings = PRESUBMIT.CheckChromeOsSyncedPrefRegistration(
            input_api, MockOutputApi()
        )
        self.assertEqual(2, len(warnings))


class ForwardDeclarationTest(unittest.TestCase):
    def testCheckHeadersOnlyOutsideThirdParty(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('somewhere/file.cc', ['class DummyClass;']),
            MockAffectedFile('third_party/header.h', ['class DummyClass;']),
        ]
        warnings = PRESUBMIT.CheckUselessForwardDeclarations(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testNoNestedDeclaration(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'somewhere/header.h',
                [
                    'class SomeClass {',
                    ' protected:',
                    '  class NotAMatch;',
                    '};',
                ],
            )
        ]
        warnings = PRESUBMIT.CheckUselessForwardDeclarations(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testSubStrings(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'somewhere/header.h',
                [
                    'class NotUsefulClass;',
                    'struct SomeStruct;',
                    'UsefulClass *p1;',
                    'SomeStructPtr *p2;',
                ],
            )
        ]
        warnings = PRESUBMIT.CheckUselessForwardDeclarations(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(2, len(warnings))

    def testUselessForwardDeclaration(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'somewhere/header.h',
                [
                    'class DummyClass;',
                    'struct DummyStruct;',
                    'class UsefulClass;',
                    'std::unique_ptr<UsefulClass> p;',
                ],
            )
        ]
        warnings = PRESUBMIT.CheckUselessForwardDeclarations(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(2, len(warnings))

    def testBlinkHeaders(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'third_party/blink/header.h',
                [
                    'class DummyClass;',
                    'struct DummyStruct;',
                ],
            ),
            MockAffectedFile(
                'third_party\\blink\\header.h',
                [
                    'class DummyClass;',
                    'struct DummyStruct;',
                ],
            ),
        ]
        warnings = PRESUBMIT.CheckUselessForwardDeclarations(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(4, len(warnings))


class RelativeIncludesTest(unittest.TestCase):
    def testThirdPartyNotWebKitIgnored(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('third_party/test.cpp', '#include "../header.h"'),
            MockAffectedFile(
                'third_party/test/test.cpp', '#include "../header.h"'
            ),
        ]

        mock_output_api = MockOutputApi()

        errors = PRESUBMIT.CheckForRelativeIncludes(
            mock_input_api, mock_output_api
        )
        self.assertEqual(0, len(errors))

    def testNonCppFileIgnored(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('test.py', '#include "../header.h"'),
        ]

        mock_output_api = MockOutputApi()

        errors = PRESUBMIT.CheckForRelativeIncludes(
            mock_input_api, mock_output_api
        )
        self.assertEqual(0, len(errors))

    def testInnocuousChangesAllowed(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('test.cpp', '#include "header.h"'),
            MockAffectedFile('test2.cpp', '../'),
        ]

        mock_output_api = MockOutputApi()

        errors = PRESUBMIT.CheckForRelativeIncludes(
            mock_input_api, mock_output_api
        )
        self.assertEqual(0, len(errors))

    def testRelativeIncludeNonWebKitProducesError(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('test.cpp', ['#include "../header.h"']),
        ]

        mock_output_api = MockOutputApi()

        errors = PRESUBMIT.CheckForRelativeIncludes(
            mock_input_api, mock_output_api
        )
        self.assertEqual(1, len(errors))

    def testRelativeIncludeWebKitProducesError(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'third_party/blink/test.cpp', ['#include "../header.h']
            ),
        ]

        mock_output_api = MockOutputApi()

        errors = PRESUBMIT.CheckForRelativeIncludes(
            mock_input_api, mock_output_api
        )
        self.assertEqual(1, len(errors))


class CCIncludeTest(unittest.TestCase):
    def testThirdPartyNotBlinkIgnored(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('third_party/test.cpp', '#include "file.cc"'),
        ]

        mock_output_api = MockOutputApi()

        errors = PRESUBMIT.CheckForCcIncludes(mock_input_api, mock_output_api)
        self.assertEqual(0, len(errors))

    def testPythonFileIgnored(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('test.py', '#include "file.cc"'),
        ]

        mock_output_api = MockOutputApi()

        errors = PRESUBMIT.CheckForCcIncludes(mock_input_api, mock_output_api)
        self.assertEqual(0, len(errors))

    def testIncFilesAccepted(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('test.py', '#include "file.inc"'),
        ]

        mock_output_api = MockOutputApi()

        errors = PRESUBMIT.CheckForCcIncludes(mock_input_api, mock_output_api)
        self.assertEqual(0, len(errors))

    def testInnocuousChangesAllowed(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('test.cpp', '#include "header.h"'),
            MockAffectedFile('test2.cpp', 'Something "file.cc"'),
        ]

        mock_output_api = MockOutputApi()

        errors = PRESUBMIT.CheckForCcIncludes(mock_input_api, mock_output_api)
        self.assertEqual(0, len(errors))

    def testCcIncludeNonBlinkProducesError(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('test.cpp', ['#include "file.cc"']),
        ]

        mock_output_api = MockOutputApi()

        errors = PRESUBMIT.CheckForCcIncludes(mock_input_api, mock_output_api)
        self.assertEqual(1, len(errors))

    def testCppIncludeBlinkProducesError(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'third_party/blink/test.cpp', ['#include "foo/file.cpp"']
            ),
        ]

        mock_output_api = MockOutputApi()

        errors = PRESUBMIT.CheckForCcIncludes(mock_input_api, mock_output_api)
        self.assertEqual(1, len(errors))


class GnGlobForwardTest(unittest.TestCase):
    def testAddBareGlobs(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'base/stuff.gni', ['forward_variables_from(invoker, "*")']
            ),
            MockAffectedFile(
                'base/BUILD.gn', ['forward_variables_from(invoker, "*")']
            ),
        ]
        warnings = PRESUBMIT.CheckGnGlobForward(mock_input_api, MockOutputApi())
        self.assertEqual(1, len(warnings))
        msg = '\n'.join(warnings[0].items)
        self.assertIn('base/stuff.gni', msg)
        # Should not check .gn files. Local templates don't need to care about
        # visibility / testonly.
        self.assertNotIn('base/BUILD.gn', msg)

    def testValidUses(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'base/stuff.gni', ['forward_variables_from(invoker, "*", [])']
            ),
            MockAffectedFile(
                'base/stuff2.gni',
                [
                    'forward_variables_from(invoker, "*", TESTONLY_AND_VISIBILITY)'
                ],
            ),
            MockAffectedFile(
                'base/stuff3.gni',
                ['forward_variables_from(invoker, [ "testonly" ])'],
            ),
        ]
        warnings = PRESUBMIT.CheckGnGlobForward(mock_input_api, MockOutputApi())
        self.assertEqual([], warnings)


class GnRebasePathTest(unittest.TestCase):
    def testAddAbsolutePath(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'base/BUILD.gn', ['rebase_path("$target_gen_dir", "//")']
            ),
            MockAffectedFile(
                'base/root/BUILD.gn', ['rebase_path("$target_gen_dir", "/")']
            ),
            MockAffectedFile(
                'base/variable/BUILD.gn', ['rebase_path(target_gen_dir, "/")']
            ),
        ]
        warnings = PRESUBMIT.CheckGnRebasePath(mock_input_api, MockOutputApi())
        self.assertEqual(1, len(warnings))
        msg = '\n'.join(warnings[0].items)
        self.assertIn('base/BUILD.gn', msg)
        self.assertIn('base/root/BUILD.gn', msg)
        self.assertIn('base/variable/BUILD.gn', msg)
        self.assertEqual(3, len(warnings[0].items))

    def testValidUses(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'base/foo/BUILD.gn',
                ['rebase_path("$target_gen_dir", root_build_dir)'],
            ),
            MockAffectedFile(
                'base/bar/BUILD.gn',
                ['rebase_path("$target_gen_dir", root_build_dir, "/")'],
            ),
            MockAffectedFile(
                'base/baz/BUILD.gn',
                ['rebase_path(target_gen_dir, root_build_dir)'],
            ),
            MockAffectedFile(
                'base/baz/BUILD.gn',
                ['rebase_path(target_gen_dir, "//some/arbitrary/path")'],
            ),
            MockAffectedFile(
                'base/okay_slash/BUILD.gn', ['rebase_path(".", "//")']
            ),
        ]
        warnings = PRESUBMIT.CheckGnRebasePath(mock_input_api, MockOutputApi())
        self.assertEqual([], warnings)


class NewHeaderWithoutGnChangeTest(unittest.TestCase):
    def testAddHeaderWithoutGn(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('base/stuff.h', ''),
        ]
        warnings = PRESUBMIT.CheckNewHeaderWithoutGnChangeOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))
        self.assertIn('base/stuff.h', warnings[0].items)

    def testModifyHeader(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('base/stuff.h', '', action='M'),
        ]
        warnings = PRESUBMIT.CheckNewHeaderWithoutGnChangeOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testDeleteHeader(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('base/stuff.h', '', action='D'),
        ]
        warnings = PRESUBMIT.CheckNewHeaderWithoutGnChangeOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testAddHeaderWithGn(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('base/stuff.h', ''),
            MockAffectedFile('base/BUILD.gn', 'stuff.h'),
        ]
        warnings = PRESUBMIT.CheckNewHeaderWithoutGnChangeOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testAddHeaderWithGni(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('base/stuff.h', ''),
            MockAffectedFile('base/files.gni', 'stuff.h'),
        ]
        warnings = PRESUBMIT.CheckNewHeaderWithoutGnChangeOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testAddHeaderWithOther(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('base/stuff.h', ''),
            MockAffectedFile('base/stuff.cc', 'stuff.h'),
        ]
        warnings = PRESUBMIT.CheckNewHeaderWithoutGnChangeOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))

    def testAddHeaderWithWrongGn(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('base/stuff.h', ''),
            MockAffectedFile('base/BUILD.gn', 'stuff_h'),
        ]
        warnings = PRESUBMIT.CheckNewHeaderWithoutGnChangeOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))

    def testAddHeadersWithGn(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('base/stuff.h', ''),
            MockAffectedFile('base/another.h', ''),
            MockAffectedFile('base/BUILD.gn', 'another.h\nstuff.h'),
        ]
        warnings = PRESUBMIT.CheckNewHeaderWithoutGnChangeOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testAddHeadersWithWrongGn(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('base/stuff.h', ''),
            MockAffectedFile('base/another.h', ''),
            MockAffectedFile('base/BUILD.gn', 'another_h\nstuff.h'),
        ]
        warnings = PRESUBMIT.CheckNewHeaderWithoutGnChangeOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))
        self.assertNotIn('base/stuff.h', warnings[0].items)
        self.assertIn('base/another.h', warnings[0].items)

    def testAddHeadersWithWrongGn2(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('base/stuff.h', ''),
            MockAffectedFile('base/another.h', ''),
            MockAffectedFile('base/BUILD.gn', 'another_h\nstuff_h'),
        ]
        warnings = PRESUBMIT.CheckNewHeaderWithoutGnChangeOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))
        self.assertIn('base/stuff.h', warnings[0].items)
        self.assertIn('base/another.h', warnings[0].items)


class CorrectProductNameInMessagesTest(unittest.TestCase):
    def testProductNameInDesc(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/app/google_chrome_strings.grd',
                [
                    '<message name="Foo" desc="Welcome to Chrome">',
                    '  Welcome to Chrome!',
                    '</message>',
                ],
            ),
            MockAffectedFile(
                'chrome/app/chromium_strings.grd',
                [
                    '<message name="Bar" desc="Welcome to Chrome">',
                    '  Welcome to Chromium!',
                    '</message>',
                ],
            ),
        ]
        warnings = PRESUBMIT.CheckCorrectProductNameInMessages(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testChromeInChromium(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/app/google_chrome_strings.grd',
                [
                    '<message name="Foo" desc="Welcome to Chrome">',
                    '  Welcome to Chrome!',
                    '</message>',
                ],
            ),
            MockAffectedFile(
                'chrome/app/chromium_strings.grd',
                [
                    '<message name="Bar" desc="Welcome to Chrome">',
                    '  Welcome to Chrome!',
                    '</message>',
                ],
            ),
        ]
        warnings = PRESUBMIT.CheckCorrectProductNameInMessages(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))
        self.assertIn('chrome/app/chromium_strings.grd', warnings[0].items[0])

    def testChromiumInChrome(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/app/google_chrome_strings.grd',
                [
                    '<message name="Foo" desc="Welcome to Chrome">',
                    '  Welcome to Chromium!',
                    '</message>',
                ],
            ),
            MockAffectedFile(
                'chrome/app/chromium_strings.grd',
                [
                    '<message name="Bar" desc="Welcome to Chrome">',
                    '  Welcome to Chromium!',
                    '</message>',
                ],
            ),
        ]
        warnings = PRESUBMIT.CheckCorrectProductNameInMessages(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))
        self.assertIn(
            'chrome/app/google_chrome_strings.grd:2', warnings[0].items[0]
        )

    def testChromeForTestingInChromium(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/app/chromium_strings.grd',
                [
                    '<message name="Bar" desc="Welcome to Chrome">',
                    '  Welcome to Chrome for Testing!',
                    '</message>',
                ],
            ),
        ]
        warnings = PRESUBMIT.CheckCorrectProductNameInMessages(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testChromeForTestingInChrome(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/app/google_chrome_strings.grd',
                [
                    '<message name="Bar" desc="Welcome to Chrome">',
                    '  Welcome to Chrome for Testing!',
                    '</message>',
                ],
            ),
        ]
        warnings = PRESUBMIT.CheckCorrectProductNameInMessages(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))
        self.assertIn(
            'chrome/app/google_chrome_strings.grd:2', warnings[0].items[0]
        )

    def testMultipleInstances(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/app/chromium_strings.grd',
                [
                    '<message name="Bar" desc="Welcome to Chrome">',
                    '  Welcome to Chrome!',
                    '</message>',
                    '<message name="Baz" desc="A correct message">',
                    '  Chromium is the software you are using.',
                    '</message>',
                    '<message name="Bat" desc="An incorrect message">',
                    '  Google Chrome is the software you are using.',
                    '</message>',
                ],
            ),
        ]
        warnings = PRESUBMIT.CheckCorrectProductNameInMessages(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))
        self.assertIn('chrome/app/chromium_strings.grd:2', warnings[0].items[0])
        self.assertIn('chrome/app/chromium_strings.grd:8', warnings[0].items[1])

    def testMultipleWarnings(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/app/chromium_strings.grd',
                [
                    '<message name="Bar" desc="Welcome to Chrome">',
                    '  Welcome to Chrome!',
                    '</message>',
                    '<message name="Baz" desc="A correct message">',
                    '  Chromium is the software you are using.',
                    '</message>',
                    '<message name="Bat" desc="An incorrect message">',
                    '  Google Chrome is the software you are using.',
                    '</message>',
                ],
            ),
            MockAffectedFile(
                'components/components_google_chrome_strings.grd',
                [
                    '<message name="Bar" desc="Welcome to Chrome">',
                    '  Welcome to Chrome!',
                    '</message>',
                    '<message name="Baz" desc="A correct message">',
                    '  Chromium is the software you are using.',
                    '</message>',
                    '<message name="Bat" desc="An incorrect message">',
                    '  Google Chrome is the software you are using.',
                    '</message>',
                ],
            ),
        ]
        warnings = PRESUBMIT.CheckCorrectProductNameInMessages(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(2, len(warnings))
        self.assertIn(
            'components/components_google_chrome_strings.grd:5',
            warnings[0].items[0],
        )
        self.assertIn('chrome/app/chromium_strings.grd:2', warnings[1].items[0])
        self.assertIn('chrome/app/chromium_strings.grd:8', warnings[1].items[1])


class _SecurityOwnersTestCase(unittest.TestCase):
    def _createMockInputApi(self):
        mock_input_api = MockInputApi()

        def FakeRepositoryRoot():
            return mock_input_api.os_path.join('chromium', 'src')

        mock_input_api.change.RepositoryRoot = FakeRepositoryRoot
        self._injectFakeOwnersClient(
            mock_input_api, ['apple@chromium.org', 'orange@chromium.org']
        )
        return mock_input_api

    def _setupFakeChange(self, input_api):

        class FakeGerrit(object):
            def IsOwnersOverrideApproved(self, issue):
                return False

        input_api.change.issue = 123
        input_api.gerrit = FakeGerrit()

    def _injectFakeOwnersClient(self, input_api, owners):

        class FakeOwnersClient(object):
            def ListOwners(self, f):
                return owners

        input_api.owners_client = FakeOwnersClient()

    def _injectFakeChangeOwnerAndReviewers(self, input_api, owner, reviewers):

        def MockOwnerAndReviewers(
            input_api, email_regexp, approval_needed=False
        ):
            return [owner, reviewers]

        input_api.canned_checks.GetCodereviewOwnerAndReviewers = (
            MockOwnerAndReviewers
        )


class IpcSecurityOwnerTest(_SecurityOwnersTestCase):
    _test_cases = [
        ('*_messages.cc', 'scary_messages.cc'),
        ('*_messages*.h', 'scary_messages.h'),
        ('*_messages*.h', 'scary_messages_android.h'),
        ('*_param_traits*.*', 'scary_param_traits.h'),
        ('*_param_traits*.*', 'scary_param_traits_win.h'),
        ('*.mojom', 'scary.mojom'),
        ('*_mojom_traits*.*', 'scary_mojom_traits.h'),
        ('*_mojom_traits*.*', 'scary_mojom_traits_mac.h'),
        ('*_type_converter*.*', 'scary_type_converter.h'),
        ('*.aidl', 'scary.aidl'),
    ]

    def testHasCorrectPerFileRulesAndSecurityReviewer(self):
        mock_input_api = self._createMockInputApi()
        new_owners_file_path = mock_input_api.os_path.join(
            'services', 'goat', 'public', 'OWNERS'
        )
        new_owners_file = [
            'per-file *.mojom=set noparent',
            'per-file *.mojom=file://ipc/SECURITY_OWNERS',
        ]

        def FakeReadFile(filename):
            self.assertEqual(
                mock_input_api.os_path.join(
                    'chromium', 'src', new_owners_file_path
                ),
                filename,
            )
            return '\n'.join(new_owners_file)

        mock_input_api.ReadFile = FakeReadFile
        mock_input_api.files = [
            MockAffectedFile(new_owners_file_path, new_owners_file),
            MockAffectedFile(
                mock_input_api.os_path.join(
                    'services', 'goat', 'public', 'goat.mojom'
                ),
                ['// Scary contents.'],
            ),
        ]
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['orange@chromium.org']
        )
        mock_input_api.is_committing = True
        mock_input_api.dry_run = False
        mock_output_api = MockOutputApi()
        results = PRESUBMIT.CheckSecurityOwners(mock_input_api, mock_output_api)
        self.assertEqual(0, len(results))

    def testMissingSecurityReviewerAtUpload(self):
        mock_input_api = self._createMockInputApi()
        new_owners_file_path = mock_input_api.os_path.join(
            'services', 'goat', 'public', 'OWNERS'
        )
        new_owners_file = [
            'per-file *.mojom=set noparent',
            'per-file *.mojom=file://ipc/SECURITY_OWNERS',
        ]

        repo_root = mock_input_api.change.RepositoryRoot()
        mock_input_api.files = [
            MockAffectedFile(
                new_owners_file_path, new_owners_file, local_root=repo_root
            ),
            MockAffectedFile(
                mock_input_api.os_path.join(
                    'services', 'goat', 'public', 'goat.mojom'
                ),
                ['// Scary contents.'],
                local_root=repo_root,
            ),
            MockAffectedFile(
                mock_input_api.os_path.join('ipc', 'SECURITY_OWNERS'),
                ['apple@chromium.org', 'orange@chromium.org'],
                local_root=repo_root,
            ),
        ]
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_input_api.is_committing = False
        mock_input_api.dry_run = False
        mock_output_api = MockOutputApi()
        results = PRESUBMIT.CheckSecurityOwners(mock_input_api, mock_output_api)
        self.assertEqual(1, len(results))
        self.assertEqual('notify', results[0].type)
        self.assertEqual(
            'Review from an owner in ipc/SECURITY_OWNERS is required for the '
            'following newly-added files:',
            results[0].message,
        )

    def testMissingSecurityReviewerAtDryRunCommit(self):
        mock_input_api = self._createMockInputApi()
        new_owners_file_path = mock_input_api.os_path.join(
            'services', 'goat', 'public', 'OWNERS'
        )
        new_owners_file = [
            'per-file *.mojom=set noparent',
            'per-file *.mojom=file://ipc/SECURITY_OWNERS',
        ]

        def FakeReadFile(filename):
            self.assertEqual(
                mock_input_api.os_path.join(
                    'chromium', 'src', new_owners_file_path
                ),
                filename,
            )
            return '\n'.join(new_owners_file)

        mock_input_api.ReadFile = FakeReadFile
        mock_input_api.files = [
            MockAffectedFile(new_owners_file_path, new_owners_file),
            MockAffectedFile(
                mock_input_api.os_path.join(
                    'services', 'goat', 'public', 'goat.mojom'
                ),
                ['// Scary contents.'],
            ),
        ]
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_input_api.is_committing = True
        mock_input_api.dry_run = True
        mock_output_api = MockOutputApi()
        results = PRESUBMIT.CheckSecurityOwners(mock_input_api, mock_output_api)
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual(
            'Review from an owner in ipc/SECURITY_OWNERS is required for the '
            'following newly-added files:',
            results[0].message,
        )

    def testMissingSecurityApprovalAtRealCommit(self):
        mock_input_api = self._createMockInputApi()
        new_owners_file_path = mock_input_api.os_path.join(
            'services', 'goat', 'public', 'OWNERS'
        )
        new_owners_file = [
            'per-file *.mojom=set noparent',
            'per-file *.mojom=file://ipc/SECURITY_OWNERS',
        ]

        def FakeReadFile(filename):
            self.assertEqual(
                mock_input_api.os_path.join(
                    'chromium', 'src', new_owners_file_path
                ),
                filename,
            )
            return '\n'.join(new_owners_file)

        mock_input_api.ReadFile = FakeReadFile
        mock_input_api.files = [
            MockAffectedFile(new_owners_file_path, new_owners_file),
            MockAffectedFile(
                mock_input_api.os_path.join(
                    'services', 'goat', 'public', 'goat.mojom'
                ),
                ['// Scary contents.'],
            ),
        ]
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_input_api.is_committing = True
        mock_input_api.dry_run = False
        mock_output_api = MockOutputApi()
        results = PRESUBMIT.CheckSecurityOwners(mock_input_api, mock_output_api)
        self.assertEqual('error', results[0].type)
        self.assertEqual(
            'Review from an owner in ipc/SECURITY_OWNERS is required for the '
            'following newly-added files:',
            results[0].message,
        )

    def testIpcChangeNeedsSecurityOwner(self):
        for is_committing in [True, False]:
            for _, filename in self._test_cases:
                with self.subTest(
                    line=f'is_committing={is_committing}, filename={filename}'
                ):
                    mock_input_api = self._createMockInputApi()
                    mock_input_api.files = [
                        MockAffectedFile(
                            mock_input_api.os_path.join(
                                'services', 'goat', 'public', filename
                            ),
                            ['// Scary contents.'],
                        )
                    ]
                    self._setupFakeChange(mock_input_api)
                    self._injectFakeChangeOwnerAndReviewers(
                        mock_input_api,
                        'owner@chromium.org',
                        ['banana@chromium.org'],
                    )
                    mock_input_api.is_committing = is_committing
                    mock_input_api.dry_run = False
                    mock_output_api = MockOutputApi()
                    results = PRESUBMIT.CheckSecurityOwners(
                        mock_input_api, mock_output_api
                    )
                    self.assertEqual(1, len(results))
                    self.assertEqual('error', results[0].type)
                    self.assertTrue(
                        results[0]
                        .message.replace('\\', '/')
                        .startswith(
                            'Found missing OWNERS lines for security-sensitive files. '
                            'Please add the following lines to services/goat/public/OWNERS:'
                        )
                    )
                    self.assertEqual(
                        ['ipc-security-reviews@chromium.org'],
                        mock_output_api.more_cc,
                    )

    def testServiceManifestChangeNeedsSecurityOwner(self):
        mock_input_api = self._createMockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                mock_input_api.os_path.join(
                    'services', 'goat', 'public', 'cpp', 'manifest.cc'
                ),
                [
                    '#include "services/goat/public/cpp/manifest.h"',
                    'const service_manager::Manifest& GetManifest() {}',
                ],
            )
        ]
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSecurityOwners(mock_input_api, mock_output_api)
        self.assertEqual(1, len(errors))
        self.assertTrue(
            errors[0]
            .message.replace('\\', '/')
            .startswith(
                'Found missing OWNERS lines for security-sensitive files. '
                'Please add the following lines to services/goat/public/cpp/OWNERS:'
            )
        )
        self.assertEqual(
            ['ipc-security-reviews@chromium.org'], mock_output_api.more_cc
        )

    def testNonServiceManifestSourceChangesDoNotRequireSecurityOwner(self):
        mock_input_api = self._createMockInputApi()
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_input_api.files = [
            MockAffectedFile(
                'some/non/service/thing/foo_manifest.cc',
                [
                    'const char kNoEnforcement[] = "not a manifest!";',
                ],
            )
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSecurityOwners(mock_input_api, mock_output_api)
        self.assertEqual([], errors)
        self.assertEqual([], mock_output_api.more_cc)


class FuchsiaSecurityOwnerTest(_SecurityOwnersTestCase):
    def testFidlChangeNeedsSecurityOwner(self):
        mock_input_api = self._createMockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'potentially/scary/ipc.fidl', ['library test.fidl']
            )
        ]
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSecurityOwners(mock_input_api, mock_output_api)
        self.assertEqual(1, len(errors))
        self.assertTrue(
            errors[0]
            .message.replace('\\', '/')
            .startswith(
                'Found missing OWNERS lines for security-sensitive files. '
                'Please add the following lines to potentially/scary/OWNERS:'
            )
        )

    def testComponentManifestV1ChangeNeedsSecurityOwner(self):
        mock_input_api = self._createMockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'potentially/scary/v2_manifest.cmx',
                ['{ "that is no": "manifest!" }'],
            )
        ]
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSecurityOwners(mock_input_api, mock_output_api)
        self.assertEqual(1, len(errors))
        self.assertTrue(
            errors[0]
            .message.replace('\\', '/')
            .startswith(
                'Found missing OWNERS lines for security-sensitive files. '
                'Please add the following lines to potentially/scary/OWNERS:'
            )
        )

    def testComponentManifestV2NeedsSecurityOwner(self):
        mock_input_api = self._createMockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'potentially/scary/v2_manifest.cml',
                ['{ "that is no": "manifest!" }'],
            )
        ]
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSecurityOwners(mock_input_api, mock_output_api)
        self.assertEqual(1, len(errors))
        self.assertTrue(
            errors[0]
            .message.replace('\\', '/')
            .startswith(
                'Found missing OWNERS lines for security-sensitive files. '
                'Please add the following lines to potentially/scary/OWNERS:'
            )
        )

    def testThirdPartyTestsDoNotRequireSecurityOwner(self):
        mock_input_api = MockInputApi()
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_input_api.files = [
            MockAffectedFile(
                'third_party/crashpad/test/tests.cmx',
                [
                    'const char kNoEnforcement[] = "Security?!? Pah!";',
                ],
            )
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSecurityOwners(mock_input_api, mock_output_api)
        self.assertEqual([], errors)

    def testOtherFuchsiaChangesDoNotRequireSecurityOwner(self):
        mock_input_api = MockInputApi()
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_input_api.files = [
            MockAffectedFile(
                'some/non/service/thing/fuchsia_fidl_cml_cmx_magic.cc',
                [
                    'const char kNoEnforcement[] = "Security?!? Pah!";',
                ],
            )
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSecurityOwners(mock_input_api, mock_output_api)
        self.assertEqual([], errors)


class SecurityChangeTest(_SecurityOwnersTestCase):
    def testDiffGetServiceSandboxType(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'services/goat/teleporter_host.cc',
                [
                    'template <>',
                    'inline content::SandboxType',
                    'content::GetServiceSandboxType<chrome::mojom::GoatTeleporter>() {',
                    '#if defined(OS_WIN)',
                    '  return SandboxType::kGoaty;',
                    '#else',
                    '  return SandboxType::kNoSandbox;',
                    '#endif  // !defined(OS_WIN)',
                    '}',
                ],
            ),
        ]
        files_to_functions = PRESUBMIT._GetFilesUsingSecurityCriticalFunctions(
            mock_input_api
        )
        self.assertEqual(
            {
                'services/goat/teleporter_host.cc': set(
                    ['content::GetServiceSandboxType<>()']
                )
            },
            files_to_functions,
        )

    def testDiffRemovingLine(self):
        mock_input_api = MockInputApi()
        mock_file = MockAffectedFile('services/goat/teleporter_host.cc', '')
        mock_file._scm_diff = """--- old 2020-05-04 14:08:25.000000000 -0400
+++ new 2020-05-04 14:08:32.000000000 -0400
@@ -1,5 +1,4 @@
 template <>
 inline content::SandboxType
-content::GetServiceSandboxType<chrome::mojom::GoatTeleporter>() {
 #if defined(OS_WIN)
   return SandboxType::kGoaty;
"""
        mock_input_api.files = [mock_file]
        files_to_functions = PRESUBMIT._GetFilesUsingSecurityCriticalFunctions(
            mock_input_api
        )
        self.assertEqual(
            {
                'services/goat/teleporter_host.cc': set(
                    ['content::GetServiceSandboxType<>()']
                )
            },
            files_to_functions,
        )

    def testChangeOwnersMissing(self):
        mock_input_api = self._createMockInputApi()
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_input_api.is_committing = False
        mock_input_api.files = [
            MockAffectedFile(
                'file.cc', ['GetServiceSandboxType<Goat>(Sandbox)']
            ),
            MockAffectedFile(
                mock_input_api.os_path.join(
                    'chromium', 'src', 'ipc', 'SECURITY_OWNERS'
                ),
                ['apple@chromium.org', 'orange@chromium.org'],
            ),
        ]
        mock_output_api = MockOutputApi()
        result = PRESUBMIT.CheckSecurityChanges(mock_input_api, mock_output_api)
        self.assertEqual(1, len(result))
        self.assertEqual(result[0].type, 'notify')
        self.assertEqual(
            result[0].message,
            'The following files change calls to security-sensitive functions\n'
            'that need to be reviewed by ipc/SECURITY_OWNERS.\n'
            '  file.cc\n'
            '    content::GetServiceSandboxType<>()\n\n',
        )

    def testChangeOwnersMissingAtCommit(self):
        mock_input_api = self._createMockInputApi()
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_input_api.is_committing = True
        mock_input_api.dry_run = False
        mock_input_api.files = [
            MockAffectedFile(
                'file.cc', ['GetServiceSandboxType<mojom::Goat>()']
            )
        ]
        mock_output_api = MockOutputApi()
        result = PRESUBMIT.CheckSecurityChanges(mock_input_api, mock_output_api)
        self.assertEqual(1, len(result))
        self.assertEqual(result[0].type, 'error')
        self.assertEqual(
            result[0].message,
            'The following files change calls to security-sensitive functions\n'
            'that need to be reviewed by ipc/SECURITY_OWNERS.\n'
            '  file.cc\n'
            '    content::GetServiceSandboxType<>()\n\n',
        )

    def testChangeOwnersPresent(self):
        mock_input_api = self._createMockInputApi()
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api,
            'owner@chromium.org',
            ['apple@chromium.org', 'banana@chromium.org'],
        )
        mock_input_api.files = [
            MockAffectedFile('file.cc', ['WithSandboxType(Sandbox)'])
        ]
        mock_output_api = MockOutputApi()
        result = PRESUBMIT.CheckSecurityChanges(mock_input_api, mock_output_api)
        self.assertEqual(0, len(result))

    def testChangeOwnerIsSecurityOwner(self):
        mock_input_api = self._createMockInputApi()
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'orange@chromium.org', ['pear@chromium.org']
        )
        mock_input_api.files = [
            MockAffectedFile('file.cc', ['GetServiceSandboxType<T>(Sandbox)']),
            MockAffectedFile(
                mock_input_api.os_path.join(
                    'chromium', 'src', 'ipc', 'SECURITY_OWNERS'
                ),
                ['apple@chromium.org', 'orange@chromium.org'],
            ),
        ]
        mock_output_api = MockOutputApi()
        result = PRESUBMIT.CheckSecurityChanges(mock_input_api, mock_output_api)
        self.assertEqual(1, len(result))


class AndroidWebViewOwnersTest(_SecurityOwnersTestCase):
    _EXPECTED_MESSAGE = (
        'The following files modify calls to build::IsAndroidWebView(),\n'
        'which affects behavioral differences between Chrome and WebView,\n'
        'and need to be reviewed by android_webview/OWNERS. If you have '
        'questions,\n'
        'please reach out to android-webview-dev@chromium.org.\n'
        '  ui/base/foo.cc\n'
    )

    def _mockOwnersFile(self, mock_input_api):
        return MockAffectedFile(
            mock_input_api.os_path.join(
                'chromium', 'src', 'android_webview', 'OWNERS'
            ),
            [
                'set noparent',
                'apple@chromium.org',
                'orange@chromium.org',
                '',
                '# Documentation changes:',
                'per-file *.md=file://android_webview/docs/OWNERS',
            ],
        )

    def testOwnersMissing(self):
        mock_input_api = self._createMockInputApi()
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_input_api.is_committing = False
        mock_input_api.files = [
            MockAffectedFile(
                'ui/base/foo.cc', ['  return !build::IsAndroidWebView();']
            ),
            self._mockOwnersFile(mock_input_api),
        ]
        mock_output_api = MockOutputApi()
        result = PRESUBMIT.CheckAndroidWebViewOwners(
            mock_input_api, mock_output_api
        )
        self.assertEqual(1, len(result))
        self.assertEqual(result[0].type, 'notify')
        self.assertEqual(result[0].message, self._EXPECTED_MESSAGE)

    def testOwnersMissingAtCommit(self):
        mock_input_api = self._createMockInputApi()
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_input_api.is_committing = True
        mock_input_api.dry_run = False
        mock_input_api.files = [
            MockAffectedFile(
                'ui/base/foo.cc', ['  return !build::IsAndroidWebView();']
            ),
        ]
        mock_output_api = MockOutputApi()
        result = PRESUBMIT.CheckAndroidWebViewOwners(
            mock_input_api, mock_output_api
        )
        self.assertEqual(1, len(result))
        self.assertEqual(result[0].type, 'error')
        self.assertEqual(result[0].message, self._EXPECTED_MESSAGE)

    def testOwnersPresent(self):
        mock_input_api = self._createMockInputApi()
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api,
            'owner@chromium.org',
            ['apple@chromium.org', 'banana@chromium.org'],
        )
        mock_input_api.is_committing = False
        mock_input_api.files = [
            MockAffectedFile(
                'ui/base/foo.cc', ['  return !build::IsAndroidWebView();']
            ),
            self._mockOwnersFile(mock_input_api),
        ]
        mock_output_api = MockOutputApi()
        result = PRESUBMIT.CheckAndroidWebViewOwners(
            mock_input_api, mock_output_api
        )
        self.assertEqual([], result)

    def testOnlyChangedLinesInCppFilesAreChecked(self):
        mock_input_api = self._createMockInputApi()
        self._setupFakeChange(mock_input_api)
        self._injectFakeChangeOwnerAndReviewers(
            mock_input_api, 'owner@chromium.org', ['banana@chromium.org']
        )
        mock_input_api.is_committing = True
        mock_input_api.dry_run = False
        # Pre-existing call, not added by this change.
        unchanged_call = MockAffectedFile(
            'ui/base/foo.cc',
            [
                '  return !build::IsAndroidWebView();',
                '  return true;',
            ],
        )
        unchanged_call._changed_contents = [(2, '  return true;')]
        mock_input_api.files = [
            unchanged_call,
            # The definition and the WebView override are exempt.
            MockAffectedFile(
                'build/is_android_web_view.cc', ['bool IsAndroidWebView() {']
            ),
            MockAffectedFile(
                'android_webview/lib/webview_entry_point.cc',
                ['bool IsAndroidWebView() {'],
            ),
            # Non-C++ files are not checked.
            MockAffectedFile('docs/foo.md', ['Call `IsAndroidWebView()`.']),
        ]
        mock_output_api = MockOutputApi()
        result = PRESUBMIT.CheckAndroidWebViewOwners(
            mock_input_api, mock_output_api
        )
        self.assertEqual([], result)


class BannedTypeCheckTest(unittest.TestCase):
    def testBannedJsFunctions(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('ash/webui/file.js', ['chrome.send(something);']),
            MockFile('some/js/ok/file.js', ['chrome.send(something);']),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        self.assertEqual(1, len(results))
        self.assertIn('ash/webui/file.js', results[0].message)
        self.assertNotIn('some/js/ok/file.js', results[0].message)

    def testBannedJavaFunctions(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'some/java/problematic/diskread.java',
                ['StrictMode.allowThreadDiskReads();'],
            ),
            MockFile(
                'some/java/problematic/diskwrite.java',
                ['StrictMode.allowThreadDiskWrites();'],
            ),
            MockFile(
                'some/java/ok/diskwrite.java',
                ['StrictModeContext.allowDiskWrites();'],
            ),
            MockFile(
                'some/java/problematic/waitidleforsync.java',
                ['instrumentation.waitForIdleSync();'],
            ),
            MockFile(
                'some/java/problematic/registerreceiver.java',
                ['context.registerReceiver();'],
            ),
            MockFile(
                'some/java/problematic/property.java',
                ['new Property<abc, Integer>;'],
            ),
            MockFile(
                'some/java/problematic/requestlayout.java', ['requestLayout();']
            ),
            MockFile(
                'some/java/problematic/lastprofile.java',
                ['ProfileManager.getLastUsedRegularProfile();'],
            ),
            MockFile(
                'some/java/problematic/getdrawable1.java',
                ['ResourcesCompat.getDrawable();'],
            ),
            MockFile(
                'some/java/problematic/getdrawable2.java',
                ['getResources().getDrawable();'],
            ),
            MockFile(
                'some/java/problematic/announceForAccessibility.java',
                ['view.announceForAccessibility(accessibilityText);'],
            ),
            MockFile(
                'some/java/problematic/accessibilityTypeAnnouncement.java',
                [
                    'accessibilityEvent.setEventType(AccessibilityEvent.TYPE_ANNOUNCEMENT);'
                ],
            ),
            MockFile(
                'content/java/problematic/desktopandroid.java',
                ['if (DeviceInfo.isDesktop()) {}'],
            ),
            MockFile(
                'content/java/problematic/desktopandroid1.java',
                ['if (PackageManager.FEATURE_PC) {}'],
            ),
            MockFile(
                'content/java/problematic/desktopandroid2.java',
                ['if (BuildConfig.IS_DESKTOP_ANDROID) {}'],
            ),
            MockFile(
                'some/java/problematic/mockito_rule.java',
                ['public MockitoRule mMockitoRule = MockitoJUnit.rule();'],
            ),
            MockFile(
                'some/java/problematic/mockito_rule_lenient.java',
                [
                    'public MockitoRule mMockitoRule = '
                    'MockitoJUnit.rule().strictness(Strictness.LENIENT);'
                ],
            ),
            MockFile(
                'some/java/ok/mockito_rule_strict.java',
                [
                    'public MockitoRule mMockitoRule = '
                    'MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);'
                ],
            ),
        ]

        errors = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())
        self.assertEqual(16, len(errors))
        self.assertIn('some/java/problematic/diskread.java', errors[0].message)
        self.assertIn('some/java/problematic/diskwrite.java', errors[1].message)
        self.assertTrue(
            all('some/java/ok/diskwrite.java' not in e.message for e in errors)
        )
        self.assertIn(
            'some/java/problematic/waitidleforsync.java', errors[2].message
        )
        self.assertIn(
            'some/java/problematic/registerreceiver.java', errors[3].message
        )
        self.assertIn('some/java/problematic/property.java', errors[4].message)
        self.assertIn(
            'some/java/problematic/requestlayout.java', errors[5].message
        )
        self.assertIn(
            'some/java/problematic/lastprofile.java', errors[6].message
        )
        self.assertIn(
            'some/java/problematic/getdrawable1.java', errors[7].message
        )
        self.assertIn(
            'some/java/problematic/getdrawable2.java', errors[8].message
        )
        self.assertIn(
            'some/java/problematic/announceForAccessibility.java',
            errors[9].message,
        )
        self.assertIn(
            'some/java/problematic/accessibilityTypeAnnouncement.java',
            errors[10].message,
        )
        self.assertIn(
            'content/java/problematic/desktopandroid.java', errors[11].message
        )
        self.assertIn(
            'content/java/problematic/desktopandroid1.java', errors[12].message
        )
        self.assertIn(
            'content/java/problematic/desktopandroid2.java', errors[13].message
        )
        self.assertIn(
            'some/java/problematic/mockito_rule.java', errors[14].message
        )
        self.assertIn(
            'some/java/problematic/mockito_rule_lenient.java',
            errors[15].message,
        )
        self.assertTrue(
            all(
                'some/java/ok/mockito_rule_strict.java' not in e.message
                for e in errors
            )
        )

    def testBannedGnPatterns(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('some/path/BUILD.gn', ['if (IS_DESKTOP_ANDROID) {']),
            MockFile(
                'some/path/config.gni', ['is_desktop = IS_DESKTOP_ANDROID']
            ),
            MockFile('some/path/ok.gn', ['# A comment with no flag']),
            MockFile('some/path/BUILD_lower.gn', ['if (is_desktop_android) {']),
            MockFile(
                'ui/webui/resources/BUILD.gn', ['if (is_desktop_android) {']
            ),
            MockFile(
                'chrome/test/data/webui/BUILD.gn', ['if (is_desktop_android) {']
            ),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        self.assertEqual(3, len(results))
        self.assertIn('some/path/BUILD.gn', results[0].message)
        self.assertIn('some/path/config.gni', results[1].message)
        self.assertIn('some/path/BUILD_lower.gn', results[2].message)
        self.assertTrue(
            all('some/path/ok.gn' not in r.message for r in results)
        )
        self.assertTrue(
            all('ui/webui/resources/' not in r.message for r in results)
        )
        self.assertTrue(
            all('chrome/test/data/webui/' not in r.message for r in results)
        )

    def testBannedCppFunctions(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('some/cpp/problematic/file.cc', ['using namespace std;']),
            MockFile(
                'third_party/blink/problematic/file.cc',
                ['GetInterfaceProvider()'],
            ),
            MockFile('some/cpp/ok/file.cc', ['using std::string;']),
            MockFile(
                'some/cpp/nocheck/file.cc', ['using namespace std;  // nocheck']
            ),
            MockFile(
                'some/cpp/comment/file.cc',
                ['  // A comment about `using namespace std;`'],
            ),
            MockFile(
                'some/cpp/problematic/file2.cc',
                [
                    'params.ownership = Widget::InitParams::WIDGET_OWNS_NATIVE_WIDGET'
                ],
            ),
            MockFile(
                'some/cpp/problematic/file3.cc',
                [
                    'params.ownership = Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET'
                ],
            ),
            MockFile(
                'some/cpp/problematic/file4.cc',
                ['Browser* browser = chrome::FindBrowserWithTab(web_contents)'],
            ),
            MockFile(
                'allowed_ranges_usage.cc',
                [
                    'std::ranges::begin(vec);',
                    'std::ranges::subrange(first, last);',
                    # std::ranges::view is a concept and allowed, but the views
                    # library itself is not (see below)
                    'static_assert(std::ranges::view<SomeType>);',
                    'std::ranges::reverse_view rv(vec);',
                    'std::ranges::zip_view zv(vec1, vec2);',
                    'std::ranges::as_rvalue_view arv(vec);',
                    'std::ranges::transform_view tv(vec, fn);',
                    'std::ranges::enumerate_view ev(vec);',
                    'std::ranges::zip_transform_view ztv(fn, vec1, vec2);',
                    'std::ranges::adjacent_view<V, 2> av(vec);',
                    'std::ranges::adjacent_transform_view<V, F, 2> atv;',
                    'std::ranges::elements_view<V, 0> elv(map);',
                    'std::ranges::keys_view kv(map);',
                    'std::ranges::values_view vv(map);',
                    'std::ranges::common_view cv(vec);',
                    'std::ranges::empty_view<int> emv;',
                    'std::ranges::single_view sv(value);',
                    'std::ranges::iota_view iv(0, 3);',
                    'std::ranges::repeat_view rpv(value, count);',
                    'std::ranges::views::reverse(vec);',
                    'std::ranges::views::zip(vec1, vec2);',
                    'std::ranges::views::as_rvalue(vec);',
                    'std::ranges::views::transform(vec, fn);',
                    'std::ranges::views::enumerate(vec);',
                    'std::ranges::views::zip_transform(fn, vec1, vec2);',
                    'std::ranges::views::adjacent<3>(vec);',
                    'std::ranges::views::pairwise(vec);',
                    'std::ranges::views::adjacent_transform<3>(vec, fn);',
                    'std::ranges::views::pairwise_transform(vec, fn);',
                    'std::ranges::views::elements<0>(map);',
                    'std::ranges::views::keys(map);',
                    'std::ranges::views::values(map);',
                    'std::ranges::views::common(vec);',
                    'std::ranges::views::empty<int>;',
                    'std::ranges::views::single(value);',
                    'std::ranges::views::iota(0, count);',
                    'std::ranges::views::repeat(value, count);',
                    'std::ranges::swap(a, b);',
                ],
            ),
            MockFile(
                'allowed_views_usage.cc',
                [
                    'std::views::reverse(vec);',
                    'std::views::zip(vec1, vec2);',
                    'std::views::as_rvalue(vec);',
                    'std::views::transform(vec, fn);',
                    'std::views::enumerate(vec);',
                    'std::views::zip_transform(fn, vec1, vec2);',
                    'std::views::adjacent<3>(vec);',
                    'std::views::pairwise(vec);',
                    'std::views::adjacent_transform<3>(vec, fn);',
                    'std::views::pairwise_transform(vec, fn);',
                    'std::views::elements<0>(map);',
                    'std::views::keys(map);',
                    'std::views::values(map);',
                    'std::views::common(vec);',
                    'std::views::empty<int>;',
                    'std::views::single(value);',
                    'std::views::iota(0, count);',
                    'std::views::repeat(value, count);',
                ],
            ),
            MockFile(
                'banned_ranges_usage.cc',
                [
                    'std::ranges::borrowed_subrange_t(subrange);',
                    # Edge case: make sure std::ranges::views is disallowed,
                    # even though std::ranges::view is allowed.
                    'std::ranges::views::filter(vec, fn);',
                    'std::ranges::views::take_while(vec, fn);',
                    'std::ranges::views::take(vec, count);',
                    'std::ranges::views::drop(vec, count);',
                    'std::ranges::take_view tkv(vec, count);',
                    'std::ranges::drop_view dv(vec, count);',
                    'std::ranges::filter_view fv;',
                    'std::ranges::istream_view<int> iv(stream);',
                ],
            ),
            MockFile(
                'views_usage.cc',
                [
                    'std::views::all(vec);',
                    'std::views::filter(vec, fn);',
                    'std::views::take(vec, count);',
                    'std::views::drop(vec, count);',
                    'namespace views = std::views;',
                    'using std::views::all;',
                    'std::views::istream<int>(stream);',
                    'std::views::counted(it, count);',
                    'std::views::stride(vec, 2);',
                ],
            ),
            MockFile(
                'content/desktop_android.cc',
                [
                    '// some first line',
                    '#if BUILDFLAG(IS_DESKTOP_ANDROID)',
                    '// some third line',
                ],
            ),
            MockFile(
                'content/desktop_android_test.cc',
                [
                    '// some first line',
                    '#if BUILDFLAG(IS_DESKTOP_ANDROID)',
                    '// some third line',
                ],
            ),
            # New test cases for nlohmann::json::parse
            MockFile(
                'some/cpp/problematic/json_parse.cc',
                ['nlohmann::json::parse(json_string);'],
            ),
            MockFile(
                'some/cpp/problematic/json_parse_no_namespace.cc',
                ['json::parse(json_string);'],
            ),
            MockFile(
                'third_party/json/ok/json_parse.cc',
                ['nlohmann::json::parse(json_string);'],
            ),
            MockFile('v8/ok/v8_parse.cc', ['JSON::Parse(json_string);']),
            MockFile(
                'v8/ok/v8_json_parse.cc', ['v8::JSON::Parse(json_string);']
            ),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        # Each entry in results corresponds to a BanRule with a violation, in
        # the order they were encountered.
        self.assertEqual(26, len(results))
        self.assertIn('some/cpp/problematic/file.cc', results[0].message)
        self.assertIn(
            'third_party/blink/problematic/file.cc', results[1].message
        )
        self.assertTrue(
            all('some/cpp/ok/file.cc' not in r.message for r in results)
        )
        self.assertIn('some/cpp/problematic/file2.cc', results[2].message)
        self.assertIn('some/cpp/problematic/file3.cc', results[3].message)
        self.assertIn('some/cpp/problematic/file4.cc', results[4].message)
        self.assertTrue(
            all('some/cpp/nocheck/file.cc' not in r.message for r in results)
        )
        self.assertTrue(
            all('some/cpp/comment/file.cc' not in r.message for r in results)
        )
        self.assertTrue(
            all('allowed_ranges_usage.cc' not in r.message for r in results)
        )
        self.assertTrue(
            all('allowed_views_usage.cc' not in r.message for r in results)
        )
        self.assertIn('banned_ranges_usage.cc', results[5].message)
        self.assertIn('banned_ranges_usage.cc', results[6].message)
        self.assertIn('banned_ranges_usage.cc', results[7].message)
        self.assertIn('banned_ranges_usage.cc', results[8].message)
        self.assertIn('banned_ranges_usage.cc', results[9].message)
        self.assertIn('banned_ranges_usage.cc', results[10].message)
        self.assertIn('banned_ranges_usage.cc', results[11].message)
        self.assertIn('banned_ranges_usage.cc', results[12].message)
        self.assertIn('banned_ranges_usage.cc', results[13].message)
        self.assertIn('views_usage.cc', results[14].message)
        self.assertIn('views_usage.cc', results[15].message)
        self.assertIn('views_usage.cc', results[16].message)
        self.assertIn('views_usage.cc', results[17].message)
        self.assertIn('views_usage.cc', results[18].message)
        self.assertIn('views_usage.cc', results[19].message)
        self.assertIn('views_usage.cc', results[20].message)
        self.assertIn('views_usage.cc', results[21].message)
        self.assertIn('views_usage.cc', results[22].message)
        self.assertIn('content/desktop_android.cc', results[23].message)
        self.assertTrue(
            all(
                'content/desktop_android_test.cc' not in r.message
                for r in results
            )
        )
        self.assertIn('some/cpp/problematic/json_parse.cc', results[24].message)
        self.assertIn(
            'some/cpp/problematic/json_parse_no_namespace.cc',
            results[25].message,
        )
        self.assertTrue(
            all(
                'third_party/json/ok/json_parse.cc' not in r.message
                for r in results
            )
        )
        self.assertTrue(
            all('v8/ok/v8_parse.cc' not in r.message for r in results)
        )
        self.assertTrue(
            all('v8/ok/v8_json_parse.cc' not in r.message for r in results)
        )

        # Check ResultLocation data. Line nums start at 1.
        self.assertEqual(
            results[23].locations[0].file_path, 'content/desktop_android.cc'
        )
        self.assertEqual(results[23].locations[0].start_line, 2)
        self.assertEqual(results[23].locations[0].end_line, 2)

    def testBannedWebContentsDestroyedDoesNotMatchWatcher(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'some/cpp/problematic/web_contents_observer.cc',
                ['void WebContentsDestroyed() override;'],
            ),
            MockFile(
                'some/cpp/ok/web_contents_destroyed_watcher.cc',
                ['content::WebContentsDestroyedWatcher watcher;'],
            ),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        self.assertEqual(1, len(results))
        self.assertIn(
            'some/cpp/problematic/web_contents_observer.cc', results[0].message
        )
        self.assertNotIn(
            'some/cpp/ok/web_contents_destroyed_watcher.cc', results[0].message
        )

    def testBannedPerfettoTrack(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'some/cpp/problematic/file.cc',
                [
                    'perfetto::Track(123);',
                    'perfetto::Track::Global(456);',
                    'perfetto::Track::FromPointer(ptr);',
                    'perfetto::Track::ThreadScoped(ptr);',
                    'perfetto::Track{123};',
                ],
            ),
            MockFile(
                'some/cpp/ok/file.cc',
                [
                    'const perfetto::Track& track',
                    'perfetto::Track track;',
                    'std::vector<perfetto::Track> tracks;',
                    'perfetto::TrackEvent event;',
                ],
            ),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        self.assertEqual(5, len(results))
        for i in range(5):
            self.assertIn('some/cpp/problematic/file.cc', results[i].message)
            self.assertNotIn('some/cpp/ok/file.cc', results[i].message)

    def testBannedCppRandomFunctions(self):
        banned_rngs = [
            'absl::BitGen',
            'absl::InsecureBitGen',
            'std::linear_congruential_engine',
            'std::mersenne_twister_engine',
            'std::subtract_with_carry_engine',
            'std::discard_block_engine',
            'std::independent_bits_engine',
            'std::shuffle_order_engine',
            'std::minstd_rand0',
            'std::minstd_rand',
            'std::mt19937',
            'std::mt19937_64',
            'std::ranlux24_base',
            'std::ranlux48_base',
            'std::ranlux24',
            'std::ranlux48',
            'std::knuth_b',
            'std::default_random_engine',
            'std::random_device',
        ]
        for banned_rng in banned_rngs:
            input_api = MockInputApi()
            input_api.files = [
                MockFile(
                    'some/cpp/problematic/file.cc', [f'{banned_rng} engine;']
                ),
                MockFile(
                    'third_party/blink/problematic/file.cc',
                    [f'{banned_rng} engine;'],
                ),
                MockFile('third_party/ok/file.cc', [f'{banned_rng} engine;']),
            ]
            results = PRESUBMIT.CheckNoBannedPatterns(
                input_api, MockOutputApi()
            )
            self.assertEqual(2, len(results), banned_rng)
            self.assertIn('some/cpp/problematic/file.cc', results[0].message)
            self.assertIn(
                'third_party/blink/problematic/file.cc', results[1].message
            )
            self.assertTrue(
                all('third_party/ok/file.cc' not in r.message for r in results)
            )

    def testBannedCppRand(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('some/cpp/problematic/file.cc', ['int x = rand();']),
            MockFile(
                'third_party/blink/problematic/file.cc', ['int x = rand();']
            ),
            MockFile('third_party/ok/file.h', ['  and rand() is awful.']),
        ]
        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())
        self.assertEqual(2, len(results))
        self.assertIn('some/cpp/problematic/file.cc', results[0].message)
        self.assertIn(
            'third_party/blink/problematic/file.cc', results[1].message
        )
        self.assertTrue(
            all('third_party/ok/file.h' not in r.message for r in results)
        )

    def testBannedIcuLocaleGetDefault(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'some/cpp/problematic/file.cc',
                [
                    'const icu::Locale& locale = icu::Locale::getDefault();',
                    'auto language = Locale::getDefault().getLanguage();',
                ],
            ),
            MockFile(
                'third_party/blink/problematic/file.cc',
                ['icu::Locale locale = icu::Locale::getDefault();'],
            ),
            MockFile(
                'third_party/problematic/file.cc',
                ['icu::Locale locale = icu::Locale::getDefault();'],
            ),
            MockFile(
                'some/cpp/ok/file.cc',
                [
                    'base::i18n::LanguageTag locale = '
                    'base::i18n::GetDefaultIcuLocale();',
                    '// icu::Locale::getDefault() in a comment is fine.',
                ],
            ),
            MockFile(
                'base/i18n/ok/file.cc',
                ['icu::Locale locale = icu::Locale::getDefault();'],
            ),
            MockFile(
                'base/i18n/icubridge/default_icu_locale_unittest.cc',
                ['icu::Locale::getDefault().getName();'],
            ),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        self.assertEqual(4, len(results))
        self.assertIn('some/cpp/problematic/file.cc:1', results[0].message)
        self.assertIn('some/cpp/problematic/file.cc:2', results[1].message)
        self.assertIn(
            'third_party/blink/problematic/file.cc', results[2].message
        )
        self.assertIn('third_party/problematic/file.cc', results[3].message)
        for result in results:
            self.assertIn(
                'base/i18n/icubridge/default_icu_locale.h', result.message
            )
        self.assertTrue(
            all('some/cpp/ok/file.cc' not in r.message for r in results)
        )
        self.assertTrue(
            all('base/i18n/ok/file.cc' not in r.message for r in results)
        )
        self.assertTrue(
            all(
                'default_icu_locale_unittest.cc' not in r.message
                for r in results
            )
        )

    def testBannedIosObjcFunctions(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'some/ios/file.mm',
                ['TEST(SomeClassTest, SomeInteraction) {', '}'],
            ),
            MockFile(
                'some/mac/file.mm',
                ['TEST(SomeClassTest, SomeInteraction) {', '}'],
            ),
            MockFile(
                'another/ios_file.mm',
                ['class SomeTest : public testing::Test {};'],
            ),
            MockFile(
                'some/ios/file_egtest.mm',
                ['- (void)testSomething { EXPECT_OCMOCK_VERIFY(aMock); }'],
            ),
            MockFile(
                'some/ios/file_unittest.mm',
                ['TEST_F(SomeTest, TestThis) { EXPECT_OCMOCK_VERIFY(aMock); }'],
            ),
            MockFile(
                'ios/chrome/file.mm',
                [
                    'if ([UIDevice currentDevice].userInterfaceIdiom == '
                    'UIUserInterfaceIdiomPad) {}'
                ],
            ),
            MockFile(
                'ios/chrome/ok_file.mm',
                [
                    'if (ui::GetDeviceFormFactor() == '
                    'ui::DEVICE_FORM_FACTOR_TABLET) {}',
                    'if (traitCollection.userInterfaceIdiom == '
                    'UIUserInterfaceIdiomPad) {}',
                ],
            ),
            MockFile(
                'ui/base/device_form_factor_ios.mm',
                [
                    'UIUserInterfaceIdiom idiom = '
                    'UIDevice.currentDevice.userInterfaceIdiom;'
                ],
            ),
            MockFile(
                'ios/third_party/some_lib/file.mm',
                [
                    'if (UIDevice.currentDevice.userInterfaceIdiom == '
                    'UIUserInterfaceIdiomPad) {}'
                ],
            ),
        ]

        errors = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())
        self.assertEqual(4, len(errors))

        # Helper to find error by file name
        def has_error(filename):
            return any(filename in e.message for e in errors)

        self.assertTrue(has_error('some/ios/file.mm'))
        self.assertTrue(has_error('another/ios_file.mm'))
        self.assertTrue(has_error('some/ios/file_egtest.mm'))
        self.assertTrue(has_error('ios/chrome/file.mm'))

        self.assertFalse(has_error('some/mac/file.mm'))
        self.assertFalse(has_error('some/ios/file_unittest.mm'))
        self.assertFalse(has_error('ios/chrome/ok_file.mm'))
        self.assertFalse(has_error('ui/base/device_form_factor_ios.mm'))
        self.assertFalse(has_error('ios/third_party/some_lib/file.mm'))

    def testBannedMojoFunctions(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('some/cpp/problematic/file2.cc', ['mojo::ConvertTo<>']),
            MockFile('third_party/blink/ok/file3.cc', ['mojo::ConvertTo<>']),
            MockFile('content/renderer/ok/file3.cc', ['mojo::ConvertTo<>']),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        # Each entry in results corresponds to a BanRule with a violation, in
        # the order they were encountered.
        self.assertEqual(1, len(results))
        self.assertIn('some/cpp/problematic/file2.cc', results[0].message)
        self.assertNotIn('third_party/blink/ok/file3.cc', results[0].message)
        self.assertNotIn('content/renderer/ok/file3.cc', results[0].message)

    def testBannedMojomPatterns_SharedBuffer(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                'bad.mojom',
                ['struct Bad {', '  handle<shared_buffer> buffer;', '};'],
            ),
            MockFile(
                'good.mojom',
                [
                    'struct  Good {',
                    '  mojo_base.mojom.ReadOnlySharedMemoryRegion region1;',
                    '  mojo_base.mojom.WritableSharedMemoryRegion region2;',
                    '  mojo_base.mojom.UnsafeSharedMemoryRegion region3;',
                    '};',
                ],
            ),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        # Each entry in results corresponds to a BanRule with a violation, in
        # the order they were encountered.
        self.assertEqual(1, len(results))
        self.assertIn('bad.mojom', results[0].message)
        self.assertNotIn('good.mojom', results[0].message)

    def testBannedMojomPatterns_ExtensionId(self):
        input_api = MockInputApi()
        input_api.files = [
            # Pattern tests.
            MockFile('extensions/bad.mojom', ['string extension_id']),
            MockFile(
                'extensions/bad_struct.mojom',
                ['struct Bad {', '  string extension_id;', '};'],
            ),
            MockFile('extensions/good.mojom', ['ExtensionId extension_id']),
            MockFile(
                'extensions/good_struct.mojom',
                ['struct Bad {', '  ExtensionId extension_id;', '};'],
            ),
            # Path exclusion tests.
            MockFile(
                'some/included/extensions/path/bad_extension_id.mojom',
                ['string extension_id'],
            ),
            MockFile(
                'some/excluded/path/bad_extension_id.mojom',
                ['string extension_id'],
            ),
        ]

        # Each entry in results corresponds to a BanRule with a violation, in
        # the order they were encountered.
        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        self.assertEqual(3, len(results))

        # Pattern test assertions.
        self.assertIn('bad.mojom', results[0].message)
        self.assertIn('bad_struct.mojom', results[1].message)
        self.assertTrue(all('good.mojom' not in r.message for r in results))
        self.assertTrue(
            all('good_struct.mojom' not in r.message for r in results)
        )

        # Path exclusion assertions.
        self.assertIn(
            'some/included/extensions/path/bad_extension_id.mojom',
            results[2].message,
        )
        self.assertTrue(
            all(
                'some/excluded/path/bad_extension_id.mojom' not in r.message
                for r in results
            )
        )

    def testJniTypesWarning(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                "base/positives.cc",
                [
                    "jboolean b;",
                    "jint i;",
                    "jlong l;",
                    "jfloat f;",
                    "jdouble d;",
                    "jbyte b;",
                    "jchar c;",
                    "jshort s;",
                ],
            ),
            MockFile(
                "base/negatives.cc",
                [
                    "jint JNI_OnLoad(JavaVM* vm, void* reserved);",
                    "int ajint = 1;int jinta = 2;",
                ],
            ),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        self.assertEqual(8, len(results))
        self.assertIn("base/positives.cc", results[0].message)
        self.assertNotIn("base/negatives.cc", results[0].message)
        self.assertIn("Use bool instead of jboolean", results[0].message)
        self.assertIn("base/positives.cc", results[1].message)
        self.assertNotIn("base/negatives.cc", results[1].message)
        self.assertIn("Use int32_t instead of jint", results[1].message)
        self.assertIn("base/positives.cc", results[2].message)
        self.assertNotIn("base/negatives.cc", results[2].message)
        self.assertIn("Use int64_t instead of jlong", results[2].message)
        self.assertIn("base/positives.cc", results[3].message)
        self.assertNotIn("base/negatives.cc", results[3].message)
        self.assertIn("Use float instead of jfloat", results[3].message)
        self.assertIn("base/positives.cc", results[4].message)
        self.assertNotIn("base/negatives.cc", results[4].message)
        self.assertIn("Use double instead of jdouble", results[4].message)
        self.assertIn("base/positives.cc", results[5].message)
        self.assertNotIn("base/negatives.cc", results[5].message)
        self.assertIn("Use int8_t instead of jbyte", results[5].message)
        self.assertIn("base/positives.cc", results[6].message)
        self.assertNotIn("base/negatives.cc", results[6].message)
        self.assertIn("Use uint16_t instead of jchar", results[6].message)
        self.assertIn("base/positives.cc", results[7].message)
        self.assertNotIn("base/negatives.cc", results[7].message)
        self.assertIn("Use int16_t instead of jshort", results[7].message)

    def testSetDefaultProcessErrorHandlerInTests(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                "foo/bar_unittest.cc",
                [
                    "int x = 0;  // Mention SetDefaultProcessErrorHandler",
                    "mojo::SetDefaultProcessErrorHandler(base::DoNothing());",
                ],
            ),
            MockFile(
                "foo/bar_browsertest.cc",
                ["SetDefaultProcessErrorHandler(base::DoNothing());"],
            ),
            MockFile(
                r"foo\test\bar.cc",
                ["mojo::SetDefaultProcessErrorHandler(base::DoNothing());"],
            ),
            MockFile(
                "third_party/blink/renderer/foo_unittest.cc",
                ["mojo::SetDefaultProcessErrorHandler(base::DoNothing());"],
            ),
            MockFile(
                "foo/bar.cc",
                ["mojo::SetDefaultProcessErrorHandler(base::DoNothing());"],
            ),
            MockFile(
                "third_party/foo/test/bar.cc",
                ["mojo::SetDefaultProcessErrorHandler(base::DoNothing());"],
            ),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        self.assertEqual(4, len(results))
        self.assertIn("foo/bar_unittest.cc:2:", results[0].message)
        self.assertIn(
            "ScopedDefaultProcessErrorHandlerForTesting", results[0].message
        )
        self.assertIn("foo/bar_browsertest.cc", results[1].message)
        self.assertIn(r"foo\test\bar.cc", results[2].message)
        self.assertIn(
            "third_party/blink/renderer/foo_unittest.cc", results[3].message
        )
        for excluded in ("foo/bar.cc", "third_party/foo/test/bar.cc"):
            self.assertTrue(all(excluded not in r.message for r in results))

    def testBannedUserDefinedLiterals(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile(
                "base/foo.cc",
                [
                    'using std::literals::operator""sv;',
                    'using std::string_view_literals::operator""sv;',
                ],
            ),
            MockFile(
                "third_party/blink/renderer/foo.cc",
                ['using std::string_literals::operator""s;'],
            ),
            MockFile(
                "components/foo/third_party/bar.cc",
                ['using std::string_view_literals::operator""sv;'],
            ),
            MockFile(
                "base/strings/string_util_unittest.cc",
                ['using std::string_view_literals::operator""sv;'],
            ),
            MockFile(
                "third_party/blink/renderer/modules/webcodecs/test_helpers.cc",
                ['using std::string_view_literals::operator""sv;'],
            ),
            MockFile(
                "third_party/protobuf/upb/wire/decode_fast/test_unknown.cc",
                ['using std::string_view_literals::operator""sv;'],
            ),
            MockFile(
                r"third_party\protobuf\upb\wire\decode_fast\test_unknown.cc",
                ['using std::string_view_literals::operator""sv;'],
            ),
            MockFile(
                "ios/third_party/foo/bar.cc",
                ['using std::literals::operator""sv;'],
            ),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        self.assertEqual(4, len(results))
        self.assertIn("base/foo.cc:1:", results[0].message)
        self.assertIn("base/foo.cc:2:", results[1].message)
        self.assertIn(
            "third_party/blink/renderer/foo.cc:1:", results[2].message
        )
        self.assertIn(
            "components/foo/third_party/bar.cc:1:", results[3].message
        )
        for result in results:
            self.assertEqual("error", result.type)
            self.assertIn("User-defined literals", result.message)
        for excluded in (
            "base/strings/string_util_unittest.cc",
            "third_party/blink/renderer/modules/webcodecs/test_helpers.cc",
            "third_party/protobuf/",
            r"third_party\protobuf",
            "ios/third_party/",
        ):
            self.assertTrue(all(excluded not in r.message for r in results))


class NoProductionCodeUsingTestOnlyFunctionsTest(unittest.TestCase):
    def testTruePositives(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('some/path/foo.cc', ['foo_for_testing();']),
            MockFile('some/path/foo.mm', ['FooForTesting();']),
            MockFile('some/path/foo.cxx', ['FooForTests();']),
            MockFile('some/path/foo.cpp', ['foo_for_test();']),
            MockFile('some/path/foo.cc', ['::FooForTesting();']),
            MockFile('some/path/foo.cc', ['FooForTesting());']),
            MockFile('some/path/foo.cc', ['::FooForTesting());']),
        ]

        results = PRESUBMIT.CheckNoProductionCodeUsingTestOnlyFunctions(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual(7, len(results[0].items))
        self.assertIn('foo.cc', results[0].items[0])
        self.assertIn('foo.mm', results[0].items[1])
        self.assertIn('foo.cxx', results[0].items[2])
        self.assertIn('foo.cpp', results[0].items[3])

    def testFalsePositives(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('some/path/foo.h', ['foo_for_testing();']),
            MockFile('some/path/foo.mm', ['FooForTesting() {']),
            MockFile('some/path/foo.cc', ['::FooForTesting() {']),
            MockFile('some/path/foo.cpp', ['// foo_for_test();']),
            MockFile('some/path/foo.cxx', ['foo_for_test(); // IN-TEST']),
            MockFile(
                'some/path/foo.cc', ['void FooForTesting(', '    int x) {']
            ),
        ]

        results = PRESUBMIT.CheckNoProductionCodeUsingTestOnlyFunctions(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testAllowedFiles(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('path/foo_unittest.cc', ['foo_for_testing();']),
            MockFile('path/bar_unittest_mac.cc', ['foo_for_testing();']),
            MockFile('path/baz_unittests.cc', ['foo_for_testing();']),
        ]

        results = PRESUBMIT.CheckNoProductionCodeUsingTestOnlyFunctions(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class NoProductionJavaCodeUsingTestOnlyFunctionsTest(unittest.TestCase):
    def testTruePositives(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('dir/java/src/foo.java', ['FooForTesting();']),
            MockFile('dir/java/src/bar.java', ['FooForTests(x);']),
            MockFile('dir/java/src/baz.java', ['FooForTest(', 'y', ');']),
            MockFile(
                'dir/java/src/mult.java',
                [
                    'int x = SomethingLongHere()',
                    '    * SomethingLongHereForTesting();',
                ],
            ),
        ]

        results = PRESUBMIT.CheckNoProductionCodeUsingTestOnlyFunctionsJava(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual(4, len(results[0].items))
        self.assertIn('foo.java', results[0].items[0])
        self.assertIn('bar.java', results[0].items[1])
        self.assertIn('baz.java', results[0].items[2])
        self.assertIn('mult.java', results[0].items[3])

    def testFalsePositives(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('dir/java/src/foo.xml', ['FooForTesting();']),
            MockFile('dir/java/src/foo.java', ['FooForTests() {']),
            MockFile('dir/java/src/bar.java', ['// FooForTest();']),
            MockFile('dir/java/src/bar2.java', ['x = 1; // FooForTest();']),
            MockFile('dir/java/src/bar3.java', ['@VisibleForTesting']),
            MockFile('dir/java/src/bar4.java', ['@VisibleForTesting()']),
            MockFile(
                'dir/java/src/bar5.java',
                ['@VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)'],
            ),
            MockFile('dir/javatests/src/baz.java', ['FooForTest(', 'y', ');']),
            MockFile('dir/junit/src/baz.java', ['FooForTest(', 'y', ');']),
            MockFile(
                'dir/junit/src/javadoc.java',
                ['/** Use FooForTest(); to obtain foo in tests. */'],
            ),
            MockFile(
                'dir/junit/src/javadoc2.java',
                ['/** ', ' * Use FooForTest(); to obtain foo in tests. */'],
            ),
            MockFile('dir/java/src/bar6.java', ['FooForTesting(); // IN-TEST']),
            MockFile(
                'dir/java/src/bar7.java',
                [
                    'public static void setReallyLongObjectNameSoThisMethodWrapsForTesting(',
                    '        ThisParamIsOnTheNextLine thisParamIsOnTheNextLine) {',
                ],
            ),
        ]

        results = PRESUBMIT.CheckNoProductionCodeUsingTestOnlyFunctionsJava(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class NewImagesWarningTest(unittest.TestCase):
    def testTruePositives(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('dir/android/res/drawable/foo.png', []),
            MockFile('dir/android/res/drawable-v21/bar.svg', []),
            MockFile('dir/android/res/mipmap-v21-en/baz.webp', []),
            MockFile('dir/android/res_gshoe/drawable-mdpi/foobar.png', []),
        ]

        results = PRESUBMIT._CheckNewImagesWarning(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual(4, len(results[0].items))
        self.assertIn('foo.png', results[0].items[0].LocalPath())
        self.assertIn('bar.svg', results[0].items[1].LocalPath())
        self.assertIn('baz.webp', results[0].items[2].LocalPath())
        self.assertIn('foobar.png', results[0].items[3].LocalPath())

    def testFalsePositives(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('dir/pngs/README.md', []),
            MockFile('java/test/res/drawable/foo.png', []),
            MockFile('third_party/blink/foo.png', []),
            MockFile('dir/third_party/libpng/src/foo.cc', ['foobar']),
            MockFile('dir/resources.webp/.gitignore', ['foo.png']),
        ]

        results = PRESUBMIT._CheckNewImagesWarning(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class AndroidIconPresubmitTest(unittest.TestCase):
    def testCanonicalIconsDirSkippedByRootImageChecks(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'components/browser_ui/icons/android/java/res/drawable/'
                'ic_foo.png',
                [],
                action='A',
            ),
            MockFile(
                'components/browser_ui/icons/android/java/res/drawable-xxhdpi/'
                'ic_bar.webp',
                [],
                action='A',
            ),
        ]
        # Canonical dir rasters are hard-banned by
        # components/browser_ui/icons/android/PRESUBMIT.py, so root checks skip
        # them to avoid duplicate warnings/errors.
        self.assertEqual(
            0,
            len(
                PRESUBMIT._CheckNewImagesWarning(
                    mock_input_api, MockOutputApi()
                )
            ),
        )
        self.assertEqual(
            0,
            len(
                PRESUBMIT._CheckAndroidNewMdpiAssetLocation(
                    mock_input_api, MockOutputApi()
                )
            ),
        )

    def testNewImagesWarningAddsVectorGuidance(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'chrome/android/java/res/drawable-hdpi/ic_legacy.png',
                [],
                action='A',
            ),
            MockFile(
                'chrome/android/javatests/res/drawable/test_img.png',
                [],
                action='A',
            ),
        ]
        results = PRESUBMIT._CheckNewImagesWarning(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual('warning', results[0].type)
        self.assertEqual(1, len(results[0].items))
        self.assertIn(
            '//components/browser_ui/icons/android', results[0].message
        )

    def testNewImagesWarningExemptionsOmitVectorGuidance(self):
        # 9-patch, mipmap, res_chromium(_base), drawable-night*, and
        # non-Chrome / WebView-shared / standalone targets still get
        # image-optimization FYI, but not browser_ui/icons vector guidance.
        exempt_paths = [
            'chrome/android/java/res/drawable-hdpi/bg_shadow.9.png',
            'chrome/android/java/res/mipmap-xxhdpi/launcher.png',
            'chrome/android/java/res_chromium/drawable-hdpi/app_icon.png',
            'chrome/android/java/res_chromium_base/drawable-hdpi/app_icon.png',
            'chrome/android/java/res/drawable-night/hero.png',
            'chrome/android/java/res/drawable-night-xhdpi/hero.png',
            'android_webview/java/res/drawable-hdpi/wv_icon.png',
            'ui/android/java/res/drawable-hdpi/ui_icon.png',
            'content/public/android/java/res/drawable-hdpi/content_icon.png',
            'components/embedder_support/android/java/res/drawable-hdpi/'
            'wv_shared.png',
            'chrome/android/webapk/shell_apk/res/drawable-hdpi/webapk_icon.png',
        ]
        for path in exempt_paths:
            mock_input_api = MockInputApi()
            mock_input_api.files = [MockFile(path, [], action='A')]
            results = PRESUBMIT._CheckNewImagesWarning(
                mock_input_api, MockOutputApi()
            )
            self.assertEqual(1, len(results), path)
            self.assertNotIn(
                '//components/browser_ui/icons/android',
                results[0].message,
                path,
            )


class ProductIconsTest(unittest.TestCase):
    def test(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('components/vector_icons/google_jetpack.icon', []),
            MockFile('components/vector_icons/generic_jetpack.icon', []),
        ]

        results = PRESUBMIT.CheckNoProductIconsAddedToPublicRepo(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual(1, len(results[0].items))
        self.assertIn('google_jetpack.icon', results[0].items[0])


class CheckUniquePtrTest(unittest.TestCase):
    def testTruePositivesNullptr(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('dir/baz.cc', ['std::unique_ptr<T>()']),
            MockFile('dir/baz-p.cc', ['std::unique_ptr<T<P>>()']),
        ]

        results = PRESUBMIT.CheckUniquePtrOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertIn('nullptr', results[0].message)
        self.assertEqual(2, len(results[0].items))
        self.assertIn('baz.cc', results[0].items[0])
        self.assertIn('baz-p.cc', results[0].items[1])

    def testTruePositivesConstructor(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('dir/foo.cc', ['return std::unique_ptr<T>(foo);']),
            MockFile('dir/bar.mm', ['bar = std::unique_ptr<T>(foo)']),
            MockFile(
                'dir/mult.cc',
                [
                    'return',
                    '    std::unique_ptr<T>(barVeryVeryLongFooSoThatItWouldNotFitAbove);',
                ],
            ),
            MockFile(
                'dir/mult2.cc',
                [
                    'barVeryVeryLongLongBaaaaaarSoThatTheLineLimitIsAlmostReached =',
                    '    std::unique_ptr<T>(foo);',
                ],
            ),
            MockFile(
                'dir/mult3.cc',
                [
                    'bar = std::unique_ptr<T>(',
                    '    fooVeryVeryVeryLongStillGoingWellThisWillTakeAWhileFinallyThere);',
                ],
            ),
            MockFile(
                'dir/multi_arg.cc',
                [
                    'auto p = std::unique_ptr<std::pair<T, D>>(new std::pair(T, D));'
                ],
            ),
        ]

        results = PRESUBMIT.CheckUniquePtrOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertIn('std::make_unique', results[0].message)
        self.assertEqual(6, len(results[0].items))
        self.assertIn('foo.cc', results[0].items[0])
        self.assertIn('bar.mm', results[0].items[1])
        self.assertIn('mult.cc', results[0].items[2])
        self.assertIn('mult2.cc', results[0].items[3])
        self.assertIn('mult3.cc', results[0].items[4])
        self.assertIn('multi_arg.cc', results[0].items[5])

    def testFalsePositives(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('dir/foo.cc', ['return std::unique_ptr<T[]>(foo);']),
            MockFile('dir/bar.mm', ['bar = std::unique_ptr<T[]>(foo)']),
            MockFile('dir/file.cc', ['std::unique_ptr<T> p = Foo();']),
            MockFile(
                'dir/baz.cc',
                ['std::unique_ptr<T> result = std::make_unique<T>();'],
            ),
            MockFile(
                'dir/baz2.cc',
                ['std::unique_ptr<T> result = std::make_unique<T>('],
            ),
            MockFile('dir/nested.cc', ['set<std::unique_ptr<T>>();']),
            MockFile('dir/nested2.cc', ['map<U, std::unique_ptr<T>>();']),
            # Changed line is inside a multiline template block.
            MockFile('dir/template.cc', [' std::unique_ptr<T>>(']),
            MockFile('dir/template2.cc', [' std::unique_ptr<T>>()']),
            # Two-argument invocation of std::unique_ptr is exempt because there is
            # no equivalent using std::make_unique.
            MockFile(
                'dir/multi_arg.cc',
                ['auto p = std::unique_ptr<T, D>(new T(), D());'],
            ),
        ]

        results = PRESUBMIT.CheckUniquePtrOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual([], results)


class CheckNoDirectIncludesHeadersWhichRedefineStrCat(unittest.TestCase):
    def testBlocksDirectIncludes(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('dir/foo_win.cc', ['#include "shlwapi.h"']),
            MockFile('dir/bar.h', ['#include <propvarutil.h>']),
            MockFile('dir/baz.h', ['#include <atlbase.h>']),
            MockFile('dir/jumbo.h', ['#include "sphelper.h"']),
        ]
        results = PRESUBMIT.CheckNoStrCatRedefines(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual(4, len(results[0].items))
        self.assertIn('StrCat', results[0].message)
        self.assertIn('foo_win.cc', results[0].items[0])
        self.assertIn('bar.h', results[0].items[1])
        self.assertIn('baz.h', results[0].items[2])
        self.assertIn('jumbo.h', results[0].items[3])

    def testAllowsToIncludeWrapper(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('dir/baz_win.cc', ['#include "base/win/shlwapi.h"']),
            MockFile('dir/baz-win.h', ['#include "base/win/atl.h"']),
        ]
        results = PRESUBMIT.CheckNoStrCatRedefines(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testAllowsToCreateWrapper(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'base/win/shlwapi.h',
                [
                    '#include <shlwapi.h>',
                    '#include "base/win/windows_defines.inc"',
                ],
            ),
        ]
        results = PRESUBMIT.CheckNoStrCatRedefines(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testIgnoresNonImplAndHeaders(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('dir/foo_win.txt', ['#include "shlwapi.h"']),
            MockFile('dir/bar.asm', ['#include <propvarutil.h>']),
        ]
        results = PRESUBMIT.CheckNoStrCatRedefines(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class StringTest(unittest.TestCase):
    """Tests ICU syntax check and translation screenshots check."""

    # An empty grd file.
    OLD_GRD_CONTENTS = """<?xml version="1.0" encoding="UTF-8"?>
           <grit latest_public_release="1" current_release="1">
             <release seq="1">
               <messages></messages>
             </release>
           </grit>
        """.splitlines()
    # A grd file with a single message.
    NEW_GRD_CONTENTS1 = """<?xml version="1.0" encoding="UTF-8"?>
           <grit latest_public_release="1" current_release="1">
             <release seq="1">
               <messages>
                 <message name="IDS_TEST1">
                   Test string 1
                 </message>
                 <message name="IDS_TEST_STRING_NON_TRANSLATEABLE1"
                     translateable="false">
                   Non translateable message 1, should be ignored
                 </message>
                 <message name="IDS_TEST_STRING_ACCESSIBILITY"
                     is_accessibility_with_no_ui="true">
                   Accessibility label 1, should be ignored
                 </message>
               </messages>
             </release>
           </grit>
        """.splitlines()
    # A grd file with two messages.
    NEW_GRD_CONTENTS2 = """<?xml version="1.0" encoding="UTF-8"?>
           <grit latest_public_release="1" current_release="1">
             <release seq="1">
               <messages>
                 <message name="IDS_TEST1">
                   Test string 1
                 </message>
                 <message name="IDS_TEST2">
                   Test string 2
                 </message>
                 <message name="IDS_TEST_STRING_NON_TRANSLATEABLE2"
                     translateable="false">
                   Non translateable message 2, should be ignored
                 </message>
               </messages>
             </release>
           </grit>
        """.splitlines()
    # A grd file with one ICU syntax message without syntax errors.
    NEW_GRD_CONTENTS_ICU_SYNTAX_OK1 = """<?xml version="1.0" encoding="UTF-8"?>
           <grit latest_public_release="1" current_release="1">
             <release seq="1">
               <messages>
                 <message name="IDS_TEST1">
                   {NUM, plural,
                    =1 {Test text for numeric one}
                    other {Test text for plural with {NUM} as number}}
                 </message>
               </messages>
             </release>
           </grit>
        """.splitlines()
    # A grd file with one ICU syntax message without syntax errors.
    NEW_GRD_CONTENTS_ICU_SYNTAX_OK2 = """<?xml version="1.0" encoding="UTF-8"?>
           <grit latest_public_release="1" current_release="1">
             <release seq="1">
               <messages>
                 <message name="IDS_TEST1">
                   {NUM, plural,
                    =1 {Different test text for numeric one}
                    other {Different test text for plural with {NUM} as number}}
                 </message>
               </messages>
             </release>
           </grit>
        """.splitlines()
    # A grd file with multiple ICU syntax messages without syntax errors.
    NEW_GRD_CONTENTS_ICU_SYNTAX_OK3 = """<?xml version="1.0" encoding="UTF-8"?>
           <grit latest_public_release="1" current_release="1">
             <release seq="1">
               <messages>
                 <message name="IDS_TEST1">
                   {NUM, plural,
                    =0 {New test text for numeric zero}
                    =1 {Different test text for numeric one}
                    =2 {New test text for numeric two}
                    =3 {New test text for numeric three}
                    other {Different test text for plural with {NUM} as number}}
                 </message>
               </messages>
             </release>
           </grit>
        """.splitlines()
    # A grd file with one ICU syntax message with syntax errors (misses a comma).
    NEW_GRD_CONTENTS_ICU_SYNTAX_ERROR = """<?xml version="1.0" encoding="UTF-8"?>
           <grit latest_public_release="1" current_release="1">
             <release seq="1">
               <messages>
                 <message name="IDS_TEST1">
                   {NUM, plural
                    =1 {Test text for numeric one}
                    other {Test text for plural with {NUM} as number}}
                 </message>
               </messages>
             </release>
           </grit>
        """.splitlines()

    OLD_GRDP_CONTENTS = (
        '<?xml version="1.0" encoding="utf-8"?>',
        '<grit-part>',
        '</grit-part>',
    )

    NEW_GRDP_CONTENTS1 = (
        '<?xml version="1.0" encoding="utf-8"?>',
        '<grit-part>',
        '<message name="IDS_PART_TEST1">',
        'Part string 1',
        '</message>',
        '</grit-part>',
    )

    NEW_GRDP_CONTENTS2 = (
        '<?xml version="1.0" encoding="utf-8"?>',
        '<grit-part>',
        '<message name="IDS_PART_TEST1">',
        'Part string 1',
        '</message>',
        '<message name="IDS_PART_TEST2">',
        'Part string 2',
        '</message>',
        '</grit-part>',
    )

    NEW_GRDP_CONTENTS3 = (
        '<?xml version="1.0" encoding="utf-8"?>',
        '<grit-part>',
        '<message name="IDS_PART_TEST1" desc="Description with typo.">',
        'Part string 1',
        '</message>',
        '</grit-part>',
    )

    NEW_GRDP_CONTENTS4 = (
        '<?xml version="1.0" encoding="utf-8"?>',
        '<grit-part>',
        '<message name="IDS_PART_TEST1" desc="Description with typo fixed.">',
        'Part string 1',
        '</message>',
        '</grit-part>',
    )

    NEW_GRDP_CONTENTS5 = (
        '<?xml version="1.0" encoding="utf-8"?>',
        '<grit-part>',
        '<message name="IDS_PART_TEST1" meaning="Meaning with typo.">',
        'Part string 1',
        '</message>',
        '</grit-part>',
    )

    NEW_GRDP_CONTENTS6 = (
        '<?xml version="1.0" encoding="utf-8"?>',
        '<grit-part>',
        '<message name="IDS_PART_TEST1" meaning="Meaning with typo fixed.">',
        'Part string 1',
        '</message>',
        '</grit-part>',
    )

    # A grdp file with one ICU syntax message without syntax errors.
    NEW_GRDP_CONTENTS_ICU_SYNTAX_OK1 = (
        '<?xml version="1.0" encoding="utf-8"?>',
        '<grit-part>',
        '<message name="IDS_PART_TEST1">',
        '{NUM, plural,',
        '=1 {Test text for numeric one}',
        'other {Test text for plural with {NUM} as number}}',
        '</message>',
        '</grit-part>',
    )
    # A grdp file with one ICU syntax message without syntax errors.
    NEW_GRDP_CONTENTS_ICU_SYNTAX_OK2 = (
        '<?xml version="1.0" encoding="utf-8"?>',
        '<grit-part>',
        '<message name="IDS_PART_TEST1">',
        '{NUM, plural,',
        '=1 {Different test text for numeric one}',
        'other {Different test text for plural with {NUM} as number}}',
        '</message>',
        '</grit-part>',
    )
    # A grdp file with multiple ICU syntax messages without syntax errors.
    NEW_GRDP_CONTENTS_ICU_SYNTAX_OK3 = (
        '<?xml version="1.0" encoding="utf-8"?>',
        '<grit-part>',
        '<message name="IDS_PART_TEST1">',
        '{NUM, plural,',
        '=0 {New test text for numeric zero}',
        '=1 {Different test text for numeric one}',
        '=2 {New test text for numeric two}',
        '=3 {New test text for numeric three}',
        'other {Different test text for plural with {NUM} as number}}',
        '</message>',
        '</grit-part>',
    )

    # A grdp file with one ICU syntax message with syntax errors (superfluous
    # space).
    NEW_GRDP_CONTENTS_ICU_SYNTAX_ERROR = (
        '<?xml version="1.0" encoding="utf-8"?>',
        '<grit-part>',
        '<message name="IDS_PART_TEST1">',
        '{NUM, plural,',
        '= 1 {Test text for numeric one}',
        'other {Test text for plural with {NUM} as number}}',
        '</message>',
        '</grit-part>',
    )

    VALID_SHA1 = ('0000000000000000000000000000000000000000',)
    DO_NOT_UPLOAD_PNG_MESSAGE = (
        'Do not include actual screenshots in the '
        'changelist. Run '
        'tools/translation/upload_screenshots.py to '
        'upload them instead:'
    )
    ADD_SIGNATURES_MESSAGE = (
        'You are adding UI strings.\n'
        'To ensure the best translations, take '
        'screenshots of the relevant UI '
        '(https://g.co/chrome/translation) and add '
        'these files to your changelist:'
    )
    REMOVE_SIGNATURES_MESSAGE = (
        'You removed strings associated with these files. Remove:'
    )
    ICU_SYNTAX_ERROR_MESSAGE = (
        'ICU syntax errors were found in the following strings:'
    )
    SHA1_FORMAT_MESSAGE = (
        'The following files do not seem to contain valid sha1 '
        'hashes. Make sure they contain hashes created by '
        'tools/translation/upload_screenshots.py:'
    )

    def makeInputApi(self, files):
        input_api = MockInputApi()
        input_api.InitFiles(files)
        return input_api

    def testNoScreenshots(self):
        """CL modified and added messages, but didn't add any screenshots."""
        # No new strings (file contents same). Should not warn.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS1,
                    self.NEW_GRD_CONTENTS1,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS1,
                    self.NEW_GRDP_CONTENTS1,
                    action='M',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(0, len(warnings))

        # Add two new strings. Should have two warnings.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS2,
                    self.NEW_GRD_CONTENTS1,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS2,
                    self.NEW_GRDP_CONTENTS1,
                    action='M',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(1, len(warnings))
        self.assertEqual(self.ADD_SIGNATURES_MESSAGE, warnings[0].message)
        self.assertEqual('error', warnings[0].type)
        self.assertEqual(
            [
                os.path.join('part_grdp', 'IDS_PART_TEST2.png.sha1'),
                os.path.join('test_grd', 'IDS_TEST2.png.sha1'),
            ],
            warnings[0].items,
        )

        # Add four new strings. Should have four warnings.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS2,
                    self.OLD_GRD_CONTENTS,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS2,
                    self.OLD_GRDP_CONTENTS,
                    action='M',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(1, len(warnings))
        self.assertEqual('error', warnings[0].type)
        self.assertEqual(self.ADD_SIGNATURES_MESSAGE, warnings[0].message)
        self.assertEqual(
            [
                os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                os.path.join('part_grdp', 'IDS_PART_TEST2.png.sha1'),
                os.path.join('test_grd', 'IDS_TEST1.png.sha1'),
                os.path.join('test_grd', 'IDS_TEST2.png.sha1'),
            ],
            warnings[0].items,
        )

    def testModifiedMessageDescription(self):
        # CL modified a message description for a message that does not yet have a
        # screenshot. Should not warn.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS3,
                    self.NEW_GRDP_CONTENTS4,
                    action='M',
                )
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(0, len(warnings))

        # CL modified a message description for a message that already has a
        # screenshot. Should not warn.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS3,
                    self.NEW_GRDP_CONTENTS4,
                    action='M',
                ),
                MockFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    action='A',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(0, len(warnings))

    def testModifiedMessageMeaning(self):
        # CL modified a message meaning for a message that does not yet have a
        # screenshot. Should warn.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS5,
                    self.NEW_GRDP_CONTENTS6,
                    action='M',
                )
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(1, len(warnings))

        # CL modified a message meaning for a message that already has a
        # screenshot. Should not warn.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS5,
                    self.NEW_GRDP_CONTENTS6,
                    action='M',
                ),
                MockFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    action='A',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(0, len(warnings))

    def testModifiedIntroducedInvalidSha1(self):
        # CL modified a message and the sha1 file changed to invalid
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS5,
                    self.NEW_GRDP_CONTENTS6,
                    action='M',
                ),
                MockAffectedFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                    ('some invalid sha1',),
                    self.VALID_SHA1,
                    action='M',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(1, len(warnings))

    def testPngAddedSha1NotAdded(self):
        # CL added one new message in a grd file and added the png file associated
        # with it, but did not add the corresponding sha1 file. This should warn
        # twice:
        # - Once for the added png file (because we don't want developers to upload
        #   actual images)
        # - Once for the missing .sha1 file
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS1,
                    self.OLD_GRD_CONTENTS,
                    action='M',
                ),
                MockAffectedFile(
                    os.path.join('test_grd', 'IDS_TEST1.png'),
                    'binary',
                    action='A',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(2, len(warnings))
        self.assertEqual('error', warnings[0].type)
        self.assertEqual(self.DO_NOT_UPLOAD_PNG_MESSAGE, warnings[0].message)
        self.assertEqual(
            [os.path.join('test_grd', 'IDS_TEST1.png')], warnings[0].items
        )
        self.assertEqual('error', warnings[1].type)
        self.assertEqual(self.ADD_SIGNATURES_MESSAGE, warnings[1].message)
        self.assertEqual(
            [os.path.join('test_grd', 'IDS_TEST1.png.sha1')], warnings[1].items
        )

        # CL added two messages (one in grd, one in grdp) and added the png files
        # associated with the messages, but did not add the corresponding sha1
        # files. This should warn twice:
        # - Once for the added png files (because we don't want developers to upload
        #   actual images)
        # - Once for the missing .sha1 files
        input_api = self.makeInputApi(
            [
                # Modified files:
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS1,
                    self.OLD_GRD_CONTENTS,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS1,
                    self.OLD_GRDP_CONTENTS,
                    action='M',
                ),
                # Added files:
                MockAffectedFile(
                    os.path.join('test_grd', 'IDS_TEST1.png'),
                    'binary',
                    action='A',
                ),
                MockAffectedFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST1.png'),
                    'binary',
                    action='A',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(2, len(warnings))
        self.assertEqual('error', warnings[0].type)
        self.assertEqual(self.DO_NOT_UPLOAD_PNG_MESSAGE, warnings[0].message)
        self.assertEqual(
            [
                os.path.join('part_grdp', 'IDS_PART_TEST1.png'),
                os.path.join('test_grd', 'IDS_TEST1.png'),
            ],
            warnings[0].items,
        )
        self.assertEqual('error', warnings[0].type)
        self.assertEqual(self.ADD_SIGNATURES_MESSAGE, warnings[1].message)
        self.assertEqual(
            [
                os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                os.path.join('test_grd', 'IDS_TEST1.png.sha1'),
            ],
            warnings[1].items,
        )

    def testScreenshotsWithSha1(self):
        # CL added four messages (two each in a grd and grdp) and their
        # corresponding .sha1 files. No warnings.
        input_api = self.makeInputApi(
            [
                # Modified files:
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS2,
                    self.OLD_GRD_CONTENTS,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS2,
                    self.OLD_GRDP_CONTENTS,
                    action='M',
                ),
                # Added files:
                MockFile(
                    os.path.join('test_grd', 'IDS_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    action='A',
                ),
                MockFile(
                    os.path.join('test_grd', 'IDS_TEST2.png.sha1'),
                    ('0000000000000000000000000000000000000000', ''),
                    action='A',
                ),
                MockFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    action='A',
                ),
                MockFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST2.png.sha1'),
                    self.VALID_SHA1,
                    action='A',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual([], warnings)

    def testScreenshotsWithInvalidSha1(self):
        input_api = self.makeInputApi(
            [
                # Modified files:
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS2,
                    self.OLD_GRD_CONTENTS,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS2,
                    self.OLD_GRDP_CONTENTS,
                    action='M',
                ),
                # Added files:
                MockFile(
                    os.path.join('test_grd', 'IDS_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    action='A',
                ),
                MockFile(
                    os.path.join('test_grd', 'IDS_TEST2.png.sha1'),
                    ('‰PNG', 'test'),
                    action='A',
                ),
                MockFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    action='A',
                ),
                MockFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST2.png.sha1'),
                    self.VALID_SHA1,
                    action='A',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(1, len(warnings))
        self.assertEqual('error', warnings[0].type)
        self.assertEqual(self.SHA1_FORMAT_MESSAGE, warnings[0].message)
        self.assertEqual(
            [os.path.join('test_grd', 'IDS_TEST2.png.sha1')], warnings[0].items
        )

    def testScreenshotsRemovedWithSha1(self):
        # Replace new contents with old contents in grd and grp files, removing
        # IDS_TEST1, IDS_TEST2, IDS_PART_TEST1 and IDS_PART_TEST2.
        # Should warn to remove the sha1 files associated with these strings.
        input_api = self.makeInputApi(
            [
                # Modified files:
                MockAffectedFile(
                    'test.grd',
                    self.OLD_GRD_CONTENTS,  # new_contents
                    self.NEW_GRD_CONTENTS2,  # old_contents
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.OLD_GRDP_CONTENTS,  # new_contents
                    self.NEW_GRDP_CONTENTS2,  # old_contents
                    action='M',
                ),
                # Unmodified files:
                MockFile(
                    os.path.join('test_grd', 'IDS_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    '',
                ),
                MockFile(
                    os.path.join('test_grd', 'IDS_TEST2.png.sha1'),
                    self.VALID_SHA1,
                    '',
                ),
                MockFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    '',
                ),
                MockFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST2.png.sha1'),
                    self.VALID_SHA1,
                    '',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(1, len(warnings))
        self.assertEqual('error', warnings[0].type)
        self.assertEqual(self.REMOVE_SIGNATURES_MESSAGE, warnings[0].message)
        self.assertEqual(
            [
                os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                os.path.join('part_grdp', 'IDS_PART_TEST2.png.sha1'),
                os.path.join('test_grd', 'IDS_TEST1.png.sha1'),
                os.path.join('test_grd', 'IDS_TEST2.png.sha1'),
            ],
            warnings[0].items,
        )

        # Same as above, but this time one of the .sha1 files is also removed.
        input_api = self.makeInputApi(
            [
                # Modified files:
                MockAffectedFile(
                    'test.grd',
                    self.OLD_GRD_CONTENTS,  # new_contents
                    self.NEW_GRD_CONTENTS2,  # old_contents
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.OLD_GRDP_CONTENTS,  # new_contents
                    self.NEW_GRDP_CONTENTS2,  # old_contents
                    action='M',
                ),
                # Unmodified files:
                MockFile(
                    os.path.join('test_grd', 'IDS_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    '',
                ),
                MockFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    '',
                ),
                # Deleted files:
                MockAffectedFile(
                    os.path.join('test_grd', 'IDS_TEST2.png.sha1'),
                    '',
                    'old_contents',
                    action='D',
                ),
                MockAffectedFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST2.png.sha1'),
                    '',
                    'old_contents',
                    action='D',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual(1, len(warnings))
        self.assertEqual('error', warnings[0].type)
        self.assertEqual(self.REMOVE_SIGNATURES_MESSAGE, warnings[0].message)
        self.assertEqual(
            [
                os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                os.path.join('test_grd', 'IDS_TEST1.png.sha1'),
            ],
            warnings[0].items,
        )

        # Remove all sha1 files. There should be no warnings.
        input_api = self.makeInputApi(
            [
                # Modified files:
                MockAffectedFile(
                    'test.grd',
                    self.OLD_GRD_CONTENTS,
                    self.NEW_GRD_CONTENTS2,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.OLD_GRDP_CONTENTS,
                    self.NEW_GRDP_CONTENTS2,
                    action='M',
                ),
                # Deleted files:
                MockFile(
                    os.path.join('test_grd', 'IDS_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    action='D',
                ),
                MockFile(
                    os.path.join('test_grd', 'IDS_TEST2.png.sha1'),
                    self.VALID_SHA1,
                    action='D',
                ),
                MockFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST1.png.sha1'),
                    self.VALID_SHA1,
                    action='D',
                ),
                MockFile(
                    os.path.join('part_grdp', 'IDS_PART_TEST2.png.sha1'),
                    self.VALID_SHA1,
                    action='D',
                ),
            ]
        )
        warnings = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        self.assertEqual([], warnings)

    def testIcuSyntax(self):
        # Add valid ICU syntax string. Should not raise an error.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS_ICU_SYNTAX_OK2,
                    self.NEW_GRD_CONTENTS1,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS_ICU_SYNTAX_OK2,
                    self.NEW_GRDP_CONTENTS1,
                    action='M',
                ),
            ]
        )
        results = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        # We expect no ICU syntax errors.
        icu_errors = [
            e for e in results if e.message == self.ICU_SYNTAX_ERROR_MESSAGE
        ]
        self.assertEqual(0, len(icu_errors))

        # Valid changes in ICU syntax. Should not raise an error.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS_ICU_SYNTAX_OK2,
                    self.NEW_GRD_CONTENTS_ICU_SYNTAX_OK1,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS_ICU_SYNTAX_OK2,
                    self.NEW_GRDP_CONTENTS_ICU_SYNTAX_OK1,
                    action='M',
                ),
            ]
        )
        results = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        # We expect no ICU syntax errors.
        icu_errors = [
            e for e in results if e.message == self.ICU_SYNTAX_ERROR_MESSAGE
        ]
        self.assertEqual(0, len(icu_errors))

        # Valid changes in ICU syntax. Should not raise an error.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS_ICU_SYNTAX_OK3,
                    self.NEW_GRD_CONTENTS_ICU_SYNTAX_OK1,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS_ICU_SYNTAX_OK3,
                    self.NEW_GRDP_CONTENTS_ICU_SYNTAX_OK1,
                    action='M',
                ),
            ]
        )
        results = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        # We expect no ICU syntax errors.
        icu_errors = [
            e for e in results if e.message == self.ICU_SYNTAX_ERROR_MESSAGE
        ]
        self.assertEqual(0, len(icu_errors))

        # Add invalid ICU syntax strings. Should raise two errors.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS_ICU_SYNTAX_ERROR,
                    self.NEW_GRD_CONTENTS1,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS_ICU_SYNTAX_ERROR,
                    self.NEW_GRD_CONTENTS1,
                    action='M',
                ),
            ]
        )
        results = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        # We expect 2 ICU syntax errors.
        icu_errors = [
            e for e in results if e.message == self.ICU_SYNTAX_ERROR_MESSAGE
        ]
        self.assertEqual(1, len(icu_errors))
        self.assertEqual(
            [
                'IDS_TEST1: This message looks like an ICU plural, but does not follow '
                'ICU syntax.',
                'IDS_PART_TEST1: Variant "= 1" is not valid for plural message',
            ],
            icu_errors[0].items,
        )

        # Change two strings to have ICU syntax errors. Should raise two errors.
        input_api = self.makeInputApi(
            [
                MockAffectedFile(
                    'test.grd',
                    self.NEW_GRD_CONTENTS_ICU_SYNTAX_ERROR,
                    self.NEW_GRD_CONTENTS_ICU_SYNTAX_OK1,
                    action='M',
                ),
                MockAffectedFile(
                    'part.grdp',
                    self.NEW_GRDP_CONTENTS_ICU_SYNTAX_ERROR,
                    self.NEW_GRDP_CONTENTS_ICU_SYNTAX_OK1,
                    action='M',
                ),
            ]
        )
        results = PRESUBMIT.CheckStrings(input_api, MockOutputApi())
        # We expect 2 ICU syntax errors.
        icu_errors = [
            e for e in results if e.message == self.ICU_SYNTAX_ERROR_MESSAGE
        ]
        self.assertEqual(1, len(icu_errors))
        self.assertEqual(
            [
                'IDS_TEST1: This message looks like an ICU plural, but does not follow '
                'ICU syntax.',
                'IDS_PART_TEST1: Variant "= 1" is not valid for plural message',
            ],
            icu_errors[0].items,
        )


class TranslationExpectationsTest(unittest.TestCase):
    ERROR_MESSAGE_FORMAT = (
        'Failed to get a list of translatable grd files. '
        'This happens when:\n'
        ' - One of the modified grd or grdp files cannot be parsed or\n'
        ' - %s is not updated.\n'
        'Stack:\n'
    )
    REPO_ROOT = os.path.join('tools', 'translation', 'testdata')
    # This lists all .grd files under REPO_ROOT.
    EXPECTATIONS = os.path.join(REPO_ROOT, 'translation_expectations.pyl')
    # This lists all .grd files under REPO_ROOT except unlisted.grd.
    EXPECTATIONS_WITHOUT_UNLISTED_FILE = os.path.join(
        REPO_ROOT, 'translation_expectations_without_unlisted_file.pyl'
    )

    # Tests that the presubmit doesn't return when no grd or grdp files are
    # modified.
    def testExpectationsNoModifiedGrd(self):
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('not_used.txt', 'not used', 'not used', action='M')
        ]
        # Fake list of all grd files in the repo. This list is missing all grd/grdps
        # under tools/translation/testdata. This is OK because the presubmit won't
        # run in the first place since there are no modified grd/grps in input_api.
        grd_files = ['doesnt_exist_doesnt_matter.grd']
        warnings = PRESUBMIT.CheckTranslationExpectations(
            input_api,
            MockOutputApi(),
            self.REPO_ROOT,
            self.EXPECTATIONS,
            grd_files,
        )
        self.assertEqual(0, len(warnings))

    # Tests that the list of files passed to the presubmit matches the list of
    # files in the expectations.
    def testExpectationsSuccess(self):
        # Mock input file list needs a grd or grdp file in order to run the
        # presubmit. The file itself doesn't matter.
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('dummy.grd', 'not used', 'not used', action='M')
        ]
        # List of all grd files in the repo.
        grd_files = [
            'test.grd',
            'unlisted.grd',
            'not_translated.grd',
            'internal.grd',
        ]
        warnings = PRESUBMIT.CheckTranslationExpectations(
            input_api,
            MockOutputApi(),
            self.REPO_ROOT,
            self.EXPECTATIONS,
            grd_files,
        )
        self.assertEqual(0, len(warnings))

    # Tests that the list of files passed to the presubmit does not
    # contain duplicate basenames.
    def testExpectationsSuccess(self):  # noqa: F811
        # Mock input file list needs a grd or grdp file in order to run the
        # presubmit. The file itself doesn't matter.
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('dummy.grd', 'not used', 'not used', action='M')
        ]
        # List of all grd files in the repo.
        grd_files = [
            'dir1/test.grd',
            'unlisted.grd',
            'not_translated.grd',
            'internal.grd',
            'dir2/test.grd',
        ]
        warnings = PRESUBMIT.CheckTranslationExpectations(
            input_api,
            MockOutputApi(),
            self.REPO_ROOT,
            self.EXPECTATIONS,
            grd_files,
        )
        self.assertEqual(1, len(warnings))
        self.assertIn(
            (
                'Multiple string files have the same basename. '
                'This will result in missing translations. '
                'Files: dir1/test.grd, dir2/test.grd'
            ),
            warnings[0].message,
        )

    # Tests that the presubmit warns when a file is listed in expectations, but
    # does not actually exist.
    def testExpectationsMissingFile(self):
        # Mock input file list needs a grd or grdp file in order to run the
        # presubmit.
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('dummy.grd', 'not used', 'not used', action='M')
        ]
        # unlisted.grd is listed under tools/translation/testdata but is not
        # included in translation expectations.
        grd_files = ['unlisted.grd', 'not_translated.grd', 'internal.grd']
        warnings = PRESUBMIT.CheckTranslationExpectations(
            input_api,
            MockOutputApi(),
            self.REPO_ROOT,
            self.EXPECTATIONS,
            grd_files,
        )
        self.assertEqual(1, len(warnings))
        self.assertTrue(
            warnings[0].message.startswith(
                self.ERROR_MESSAGE_FORMAT % self.EXPECTATIONS
            )
        )
        self.assertIn(
            (
                'test.grd is listed in the translation expectations, '
                'but this grd file does not exist'
            ),
            warnings[0].message,
        )

    # Tests that the presubmit warns when a file is not listed in expectations but
    # does actually exist.
    def testExpectationsUnlistedFile(self):
        # Mock input file list needs a grd or grdp file in order to run the
        # presubmit.
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('dummy.grd', 'not used', 'not used', action='M')
        ]
        # unlisted.grd is listed under tools/translation/testdata but is not
        # included in translation expectations.
        grd_files = [
            'test.grd',
            'unlisted.grd',
            'not_translated.grd',
            'internal.grd',
        ]
        warnings = PRESUBMIT.CheckTranslationExpectations(
            input_api,
            MockOutputApi(),
            self.REPO_ROOT,
            self.EXPECTATIONS_WITHOUT_UNLISTED_FILE,
            grd_files,
        )
        self.assertEqual(1, len(warnings))
        self.assertTrue(
            warnings[0].message.startswith(
                self.ERROR_MESSAGE_FORMAT
                % self.EXPECTATIONS_WITHOUT_UNLISTED_FILE
            )
        )
        self.assertIn(
            (
                'unlisted.grd appears to be translatable '
                '(because it contains <file> or <message> elements), '
                'but is not listed in the translation expectations.'
            ),
            warnings[0].message,
        )

    # Tests that the presubmit warns twice:
    # - for a non-existing file listed in expectations
    # - for an existing file not listed in expectations
    def testMultipleWarnings(self):
        # Mock input file list needs a grd or grdp file in order to run the
        # presubmit.
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('dummy.grd', 'not used', 'not used', action='M')
        ]
        # unlisted.grd is listed under tools/translation/testdata but is not
        # included in translation expectations.
        # test.grd is not listed under tools/translation/testdata but is included
        # in translation expectations.
        grd_files = ['unlisted.grd', 'not_translated.grd', 'internal.grd']
        warnings = PRESUBMIT.CheckTranslationExpectations(
            input_api,
            MockOutputApi(),
            self.REPO_ROOT,
            self.EXPECTATIONS_WITHOUT_UNLISTED_FILE,
            grd_files,
        )
        self.assertEqual(1, len(warnings))
        self.assertTrue(
            warnings[0].message.startswith(
                self.ERROR_MESSAGE_FORMAT
                % self.EXPECTATIONS_WITHOUT_UNLISTED_FILE
            )
        )
        self.assertIn(
            (
                'unlisted.grd appears to be translatable '
                '(because it contains <file> or <message> elements), '
                'but is not listed in the translation expectations.'
            ),
            warnings[0].message,
        )
        self.assertIn(
            (
                'test.grd is listed in the translation expectations, '
                'but this grd file does not exist'
            ),
            warnings[0].message,
        )


class DISABLETypoInTest(unittest.TestCase):
    def testPositive(self):
        # Verify the typo "DISABLE_" instead of "DISABLED_" in various contexts
        # where the desire is to disable a test.
        tests = [
            # Disabled on one platform:
            '#if defined(OS_WIN)\n'
            '#define MAYBE_FoobarTest DISABLE_FoobarTest\n'
            '#else\n'
            '#define MAYBE_FoobarTest FoobarTest\n'
            '#endif\n',
            # Disabled on one platform spread cross lines:
            '#if defined(OS_WIN)\n'
            '#define MAYBE_FoobarTest \\\n'
            '    DISABLE_FoobarTest\n'
            '#else\n'
            '#define MAYBE_FoobarTest FoobarTest\n'
            '#endif\n',
            # Disabled on all platforms:
            '  TEST_F(FoobarTest, DISABLE_Foo)\n{\n}',
            # Disabled on all platforms but multiple lines
            '  TEST_F(FoobarTest,\n   DISABLE_foo){\n}\n',
        ]

        for test in tests:
            mock_input_api = MockInputApi()
            mock_input_api.files = [
                MockFile('some/path/foo_unittest.cc', test.splitlines()),
            ]

            results = PRESUBMIT.CheckNoDISABLETypoInTests(
                mock_input_api, MockOutputApi()
            )
            self.assertEqual(
                1,
                len(results),
                msg=(
                    'expected len(results) == 1 but got %d in test: %s'
                    % (len(results), test)
                ),
            )
            self.assertIn('foo_unittest.cc', results[0].message)

    def testIgnoreNotTestFiles(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('some/path/foo.cc', 'TEST_F(FoobarTest, DISABLE_Foo)'),
        ]

        results = PRESUBMIT.CheckNoDISABLETypoInTests(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testIgnoreDeletedFiles(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('some/path/foo.cc', 'TEST_F(FoobarTest, Foo)', action='D'),
        ]

        results = PRESUBMIT.CheckNoDISABLETypoInTests(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class ForgettingMAYBEInTests(unittest.TestCase):
    def testPositive(self):
        test = (
            '#if defined(HAS_ENERGY)\n'
            '#define MAYBE_CastExplosion DISABLED_CastExplosion\n'
            '#else\n'
            '#define MAYBE_CastExplosion CastExplosion\n'
            '#endif\n'
            'TEST_F(ArchWizard, CastExplosion) {\n'
            '#if defined(ARCH_PRIEST_IN_PARTY)\n'
            '#define MAYBE_ArchPriest ArchPriest\n'
            '#else\n'
            '#define MAYBE_ArchPriest DISABLED_ArchPriest\n'
            '#endif\n'
            'TEST_F(ArchPriest, CastNaturesBounty) {\n'
            '#if !defined(CRUSADER_IN_PARTY)\n'
            '#define MAYBE_Crusader \\\n'
            '    DISABLED_Crusader \n'
            '#else\n'
            '#define MAYBE_Crusader \\\n'
            '    Crusader\n'
            '#endif\n'
            '  TEST_F(\n'
            '    Crusader,\n'
            '    CastTaunt) { }\n'
            '#if defined(LEARNED_BASIC_SKILLS)\n'
            '#define MAYBE_CastSteal \\\n'
            '    DISABLED_CastSteal \n'
            '#else\n'
            '#define MAYBE_CastSteal \\\n'
            '    CastSteal\n'
            '#endif\n'
            '  TEST_F(\n'
            '    ThiefClass,\n'
            '    CastSteal) { }\n'
        )
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('fantasyworld/classes_unittest.cc', test.splitlines()),
        ]
        results = PRESUBMIT.CheckForgettingMAYBEInTests(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(4, len(results))
        self.assertIn('CastExplosion', results[0].message)
        self.assertIn('fantasyworld/classes_unittest.cc:2', results[0].message)
        self.assertIn('ArchPriest', results[1].message)
        self.assertIn('fantasyworld/classes_unittest.cc:8', results[1].message)
        self.assertIn('Crusader', results[2].message)
        self.assertIn('fantasyworld/classes_unittest.cc:14', results[2].message)
        self.assertIn('CastSteal', results[3].message)
        self.assertIn('fantasyworld/classes_unittest.cc:24', results[3].message)

    def testNegative(self):
        test = (
            '#if defined(HAS_ENERGY)\n'
            '#define MAYBE_CastExplosion DISABLED_CastExplosion\n'
            '#else\n'
            '#define MAYBE_CastExplosion CastExplosion\n'
            '#endif\n'
            'TEST_F(ArchWizard, MAYBE_CastExplosion) {\n'
            '#if defined(ARCH_PRIEST_IN_PARTY)\n'
            '#define MAYBE_ArchPriest ArchPriest\n'
            '#else\n'
            '#define MAYBE_ArchPriest DISABLED_ArchPriest\n'
            '#endif\n'
            'TEST_F(MAYBE_ArchPriest, CastNaturesBounty) {\n'
            '#if !defined(CRUSADER_IN_PARTY)\n'
            '#define MAYBE_Crusader \\\n'
            '    DISABLED_Crusader \n'
            '#else\n'
            '#define MAYBE_Crusader \\\n'
            '    Crusader\n'
            '#endif\n'
            '  TEST_F(\n'
            '    MAYBE_Crusader,\n'
            '    CastTaunt) { }\n'
            '#if defined(LEARNED_BASIC_SKILLS)\n'
            '#define MAYBE_CastSteal \\\n'
            '    DISABLED_CastSteal \n'
            '#else\n'
            '#define MAYBE_CastSteal \\\n'
            '    CastSteal\n'
            '#endif\n'
            '  TEST_F(\n'
            '    ThiefClass,\n'
            '    MAYBE_CastSteal) { }\n'
        )

        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('fantasyworld/classes_unittest.cc', test.splitlines()),
        ]
        results = PRESUBMIT.CheckForgettingMAYBEInTests(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class CheckFuzzTargetsTest(unittest.TestCase):
    def testLibFuzzerSourcesIgnored(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'third_party/lib/Fuzzer/FuzzerDriver.cpp',
                ['LLVMFuzzerInitialize'],
            ),
        ]
        results = PRESUBMIT.CheckFuzzTargetsOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(results, [])

    def testNonCodeFilesIgnored(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('README.md', ['LLVMFuzzerInitialize']),
        ]
        results = PRESUBMIT.CheckFuzzTargetsOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(results, [])

    def testNoErrorHeaderPresent(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'fuzzer.cc',
                [
                    '#include "testing/libfuzzer/libfuzzer_exports.h"',
                    'LLVMFuzzerInitialize',
                ],
            ),
        ]
        results = PRESUBMIT.CheckFuzzTargetsOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(results, [])

    def testErrorMissingHeader(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('fuzzer.cc', ['LLVMFuzzerInitialize']),
        ]
        results = PRESUBMIT.CheckFuzzTargetsOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(len(results), 1)
        self.assertEqual(results[0].items, ['fuzzer.cc'])


class CheckNewLLVMStyleFuzzersTest(unittest.TestCase):
    def testNoWarningForNormalFiles(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('base/test.cc', ['void MyTest() {}']),
            MockFile(
                'base/BUILD.gn',
                ['test("my_unittests") { sources = [ "test.cc" ] }'],
            ),
        ]
        results = PRESUBMIT.CheckNewLLVMStyleFuzzersOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(results, [])

    def testWarningForNewFuzzerTestInGN(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'base/BUILD.gn',
                ['fuzzer_test("my_fuzzer") { sources = [ "fuzzer.cc" ] }'],
            ),
        ]
        results = PRESUBMIT.CheckNewLLVMStyleFuzzersOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(len(results), 1)
        self.assertIn('base/BUILD.gn:1', results[0].items)

    def testWarningForNewLLVMFuzzerTestOneInput(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'base/fuzzer.cc',
                [
                    'extern "C" int LLVMFuzzerTestOneInput(',
                    'const uint8_t* data, size_t size) {}',
                ],
            ),
        ]
        results = PRESUBMIT.CheckNewLLVMStyleFuzzersOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(len(results), 1)
        self.assertIn('base/fuzzer.cc:1', results[0].items)

    def testWarningForNewLLVMFuzzerSpan(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'base/fuzzer.cc',
                [
                    'DEFINE_LLVM_FUZZER_TEST_ONE_INPUT_SPAN(',
                    'base::span<const uint8_t> data) {}',
                ],
            ),
        ]
        results = PRESUBMIT.CheckNewLLVMStyleFuzzersOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(len(results), 1)
        self.assertIn('base/fuzzer.cc:1', results[0].items)

    def testNoWarningForModifyingExistingFuzzer(self):
        # LLVMFuzzerTestOneInput is in the file, but not in changed contents
        file = MockFile(
            'base/fuzzer.cc',
            [
                '// existing fuzzer',
                'extern "C" int LLVMFuzzerTestOneInput(',
                'const uint8_t* data, size_t size) {',
                '  // modified line',
                '}',
            ],
            action='M',
        )
        file._changed_contents = [(4, '  // modified line')]
        mock_input_api = MockInputApi()
        mock_input_api.files = [file]
        results = PRESUBMIT.CheckNewLLVMStyleFuzzersOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(results, [])

    def testWarningForModifyingFuzzerAddingKeyword(self):
        # LLVMFuzzerTestOneInput is added in a modification
        file = MockFile(
            'base/fuzzer.cc',
            [
                '// modified fuzzer',
                'extern "C" int LLVMFuzzerTestOneInput(',
                'const uint8_t* data, size_t size) {',
                '}',
            ],
            action='M',
        )
        file._changed_contents = [(2, 'extern "C" int LLVMFuzzerTestOneInput(')]
        mock_input_api = MockInputApi()
        mock_input_api.files = [file]
        results = PRESUBMIT.CheckNewLLVMStyleFuzzersOnUpload(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(len(results), 1)
        self.assertIn('base/fuzzer.cc:2', results[0].items)


class SetNoParentTest(unittest.TestCase):
    def testSetNoParentTopLevelAllowed(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'goat/OWNERS',
                [
                    'set noparent',
                    'jochen@chromium.org',
                ],
            )
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSetNoParent(mock_input_api, mock_output_api)
        self.assertEqual([], errors)

    def testSetNoParentMissing(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'services/goat/OWNERS',
                [
                    'set noparent',
                    'jochen@chromium.org',
                    'per-file *.json=set noparent',
                    'per-file *.json=jochen@chromium.org',
                ],
            )
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSetNoParent(mock_input_api, mock_output_api)
        self.assertEqual(1, len(errors))
        self.assertIn('goat/OWNERS:1', errors[0].long_text)
        self.assertIn('goat/OWNERS:3', errors[0].long_text)

    def testSetNoParentWithCorrectRule(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'services/goat/OWNERS',
                [
                    'set noparent',
                    'file://ipc/SECURITY_OWNERS',
                    'per-file *.json=set noparent',
                    'per-file *.json=file://ipc/SECURITY_OWNERS',
                ],
            )
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSetNoParent(mock_input_api, mock_output_api)
        self.assertEqual([], errors)


class SafeBrowsingOwnersTest(unittest.TestCase):
    def assertOwnersCheckResult(
        self, affected_files, repo_owners, expected_errors
    ):
        mock_input_api = MockInputApi()
        mock_input_api.InitFiles(affected_files)
        repo_root = mock_input_api.change.RepositoryRoot()
        abs_repo_owners = {
            mock_input_api.os_path.join(
                repo_root, os.path.normpath(k)
            ): '\n'.join(v)
            for k, v in repo_owners.items()
        }
        orig_isfile = mock_input_api.os_path.isfile
        mock_input_api.os_path.isfile = lambda p: (
            p in abs_repo_owners if p.endswith('OWNERS') else orig_isfile(p)
        )
        orig_read_file = mock_input_api.ReadFile
        mock_input_api.ReadFile = lambda p: (
            abs_repo_owners[p] if p in abs_repo_owners else orig_read_file(p)
        )

        results = PRESUBMIT.CheckSafeBrowsingOwners(
            mock_input_api, MockOutputApi()
        )
        if not expected_errors:
            self.assertEqual([], results)
            return
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual(expected_errors, results[0].items)

    def testValidPerFileRules(self):
        self.assertOwnersCheckResult(
            affected_files=[
                MockAffectedFile(
                    'components/safe_browsing/fake/OWNERS',
                    [
                        'owner@chromium.org',
                        'per-file foo.cc,sub/baz.proto=user@chromium.org',
                        'per-file bar_*=file://components/safe_browsing/OWNERS # c',
                    ],
                ),
                MockAffectedFile('components/safe_browsing/fake/foo.cc', []),
                MockAffectedFile(
                    'components/safe_browsing/fake/bar_unittest.cc', []
                ),
                MockAffectedFile(
                    'components/safe_browsing/fake/sub/baz.proto', []
                ),
            ],
            repo_owners={},
            expected_errors=[],
        )

    def testMissingPerFileTarget(self):
        owners_path = os.path.normpath('components/safe_browsing/fake/OWNERS')
        self.assertOwnersCheckResult(
            affected_files=[
                MockAffectedFile(
                    'components/safe_browsing/fake/OWNERS',
                    [
                        'per-file missing.cc=user1@chromium.org',
                        'per-file missing.cc=user2@chromium.org',
                        'per-file missing_glob*=user@chromium.org',
                    ],
                ),
            ],
            repo_owners={},
            expected_errors=[
                f'{owners_path}: per-file pattern "missing.cc" '
                'does not match any existing file.',
                f'{owners_path}: per-file pattern "missing_glob*" '
                'does not match any existing file.',
            ],
        )

    def testDeletedPerFileTargetInUnmodifiedOwnersFails(self):
        owners_path = os.path.normpath('components/safe_browsing/fake/OWNERS')
        self.assertOwnersCheckResult(
            affected_files=[
                MockAffectedFile(
                    'components/safe_browsing/fake/sub/foo.cc', [], action='D'
                ),
            ],
            repo_owners={
                'components/safe_browsing/fake/OWNERS': [
                    'per-file sub/foo.cc=user@chromium.org',
                ],
            },
            expected_errors=[
                f'{owners_path}: per-file pattern "sub/foo.cc" '
                'does not match any existing file.',
            ],
        )

    def testDeletedPerFileTargetWithUpdatedOwnersSucceeds(self):
        self.assertOwnersCheckResult(
            affected_files=[
                MockAffectedFile(
                    'components/safe_browsing/fake/OWNERS',
                    [
                        'owner@chromium.org',
                    ],
                ),
                MockAffectedFile(
                    'components/safe_browsing/fake/foo.cc', [], action='D'
                ),
            ],
            repo_owners={
                'components/safe_browsing/fake/OWNERS': [
                    'per-file foo.cc=user@chromium.org',
                ],
            },
            expected_errors=[],
        )

    def testUnrelatedChangesDoNotScanUnmodifiedOwners(self):
        self.assertOwnersCheckResult(
            affected_files=[
                MockAffectedFile('components/safe_browsing/fake/foo.cc', []),
                MockAffectedFile(
                    'chrome/browser/unrelated/bar.cc', [], action='D'
                ),
            ],
            repo_owners={
                'components/safe_browsing/fake/OWNERS': [
                    'per-file missing.cc=user@chromium.org',
                ],
            },
            expected_errors=[],
        )


class MojomStabilityCheckTest(unittest.TestCase):
    def runTestWithAffectedFiles(self, affected_files, footers={}):
        mock_input_api = MockInputApi()
        mock_input_api.files = affected_files
        mock_input_api.change.footers = footers
        mock_output_api = MockOutputApi()
        return PRESUBMIT.CheckStableMojomChanges(
            mock_input_api, mock_output_api
        )

    def testNoMojomChangePasses(self):
        errors = self.runTestWithAffectedFiles(
            [
                MockAffectedFile(
                    'foo/foo.cc', ['// world'], old_contents=['// Hello']
                )
            ]
        )
        self.assertEqual([], errors)

    def testNoMojomChangeWithUnnecessaryFooterFails(self):
        errors = self.runTestWithAffectedFiles(
            [
                MockAffectedFile(
                    'foo/foo.cc', ['// world'], old_contents=['// Hello']
                )
            ],
            footers={
                'No-Stable-Mojom-Checks': ['true'],
            },
        )
        self.assertEqual(1, len(errors))
        self.assertIn('unnecessary git footer', errors[0].message)

    def testSafeChangePasses(self):
        errors = self.runTestWithAffectedFiles(
            [
                MockAffectedFile(
                    'foo/foo.mojom',
                    ['[Stable] struct S { [MinVersion=1] int32 x; };'],
                    old_contents=['[Stable] struct S {};'],
                )
            ]
        )
        self.assertEqual([], errors)

    def testSafeChangeWithUnnecessaryFooterFails(self):
        errors = self.runTestWithAffectedFiles(
            [
                MockAffectedFile(
                    'foo/foo.mojom',
                    ['[Stable] struct S { int32 x; };'],
                    old_contents=['[Stable] struct S { int32 y; };'],
                )
            ],
            footers={
                'No-Stable-Mojom-Checks': ['true'],
            },
        )
        self.assertEqual(1, len(errors))
        self.assertIn('unnecessary git footer', errors[0].message)

    def testBadChangeFails(self):
        errors = self.runTestWithAffectedFiles(
            [
                MockAffectedFile(
                    'foo/foo.mojom',
                    ['[Stable] struct S { int32 x; };'],
                    old_contents=['[Stable] struct S {};'],
                )
            ]
        )
        self.assertEqual(1, len(errors))
        self.assertIn(
            'changed in a way that breaks backward compatibility.',
            errors[0].message,
        )

    def testBadChangeButExplicitlyAllowed(self):
        errors = self.runTestWithAffectedFiles(
            [
                MockAffectedFile(
                    'foo/foo.mojom',
                    ['[Stable] struct S { int32 x; };'],
                    old_contents=['[Stable] struct S {};'],
                )
            ],
            footers={
                'No-Stable-Mojom-Checks': ['true'],
            },
        )
        self.assertEqual([], errors)

    def testBadChangeButExplicitlyAllowedWithWrongValue(self):
        errors = self.runTestWithAffectedFiles(
            [
                MockAffectedFile(
                    'foo/foo.mojom',
                    ['[Stable] struct S { int32 x; };'],
                    old_contents=['[Stable] struct S {};'],
                )
            ],
            footers={
                'No-Stable-Mojom-Checks': ['🐮'],
            },
        )
        self.assertEqual(1, len(errors))
        self.assertIn('only accepts the value "true"', errors[0].message)

    def testDeletedFile(self):
        """Regression test for https://crbug.com/1091407."""
        errors = self.runTestWithAffectedFiles(
            [
                MockAffectedFile(
                    'a.mojom', [], old_contents=['struct S {};'], action='D'
                ),
                MockAffectedFile(
                    'b.mojom',
                    ['struct S {}; struct T { S s; };'],
                    old_contents=['import "a.mojom"; struct T { S s; };'],
                ),
            ]
        )
        self.assertEqual([], errors)

    def testNonMojomChangeWithCaseInsensitiveFooter(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [MockFile('docs/README.md', [])]
        mock_output_api = MockOutputApi()
        # Non-mojom change with no footer exits immediately with []
        mock_input_api.change.DescriptionText = lambda: (
            'Commit title\n\nClean description\n'
        )
        res = PRESUBMIT.CheckStableMojomChanges(mock_input_api, mock_output_api)
        self.assertEqual(res, [])

        # Non-mojom change with valid lowercase footer must complain about unnecessary footer
        mock_input_api.change.DescriptionText = lambda: (
            'Commit title\n\nno-stable-mojom-checks: true\n'
        )
        mock_input_api.change.footers['No-Stable-Mojom-Checks'] = ['true']
        res = PRESUBMIT.CheckStableMojomChanges(mock_input_api, mock_output_api)
        self.assertEqual(len(res), 1)
        self.assertIn('unnecessary git footer', res[0].message)

        # Non-mojom change with invalid lowercase footer must fail validation
        mock_input_api.change.DescriptionText = lambda: (
            'Commit title\n\nno-stable-mojom-checks: false\n'
        )
        mock_input_api.change.footers['No-Stable-Mojom-Checks'] = ['false']
        res = PRESUBMIT.CheckStableMojomChanges(mock_input_api, mock_output_api)
        self.assertEqual(len(res), 1)
        self.assertIn('No-Stable-Mojom-Checks only accepts', res[0].message)


class CheckForUseOfChromeAppsDeprecationsTest(unittest.TestCase):
    ERROR_MSG_PIECE = 'technologies which will soon be deprecated'

    # Each positive test is also a naive negative test for the other cases.

    def testWarningNMF(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'foo.NMF',
                ['"program"', '"Z":"content"', 'B'],
                ['"program"', 'B'],
                scm_diff='\n'.join(
                    [
                        '--- foo.NMF.old  2020-12-02 20:40:54.430676385 +0100',
                        '+++ foo.NMF.new  2020-12-02 20:41:02.086700197 +0100',
                        '@@ -1,2 +1,3 @@',
                        ' "program"',
                        '+"Z":"content"',
                        ' B',
                    ]
                ),
                action='M',
            )
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckForUseOfChromeAppsDeprecations(
            mock_input_api, mock_output_api
        )
        self.assertEqual(1, len(errors))
        self.assertIn(self.ERROR_MSG_PIECE, errors[0].message)
        self.assertIn('foo.NMF', errors[0].message)

    def testWarningManifest(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'manifest.json',
                ['"app":', '"Z":"content"', 'B'],
                ['"app":"', 'B'],
                scm_diff='\n'.join(
                    [
                        '--- manifest.json.old  2020-12-02 20:40:54.430676385 +0100',
                        '+++ manifest.json.new  2020-12-02 20:41:02.086700197 +0100',
                        '@@ -1,2 +1,3 @@',
                        ' "app"',
                        '+"Z":"content"',
                        ' B',
                    ]
                ),
                action='M',
            )
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckForUseOfChromeAppsDeprecations(
            mock_input_api, mock_output_api
        )
        self.assertEqual(1, len(errors))
        self.assertIn(self.ERROR_MSG_PIECE, errors[0].message)
        self.assertIn('manifest.json', errors[0].message)

    def testOKWarningManifestWithoutApp(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'manifest.json',
                ['"name":', '"Z":"content"', 'B'],
                ['"name":"', 'B'],
                scm_diff='\n'.join(
                    [
                        '--- manifest.json.old  2020-12-02 20:40:54.430676385 +0100',
                        '+++ manifest.json.new  2020-12-02 20:41:02.086700197 +0100',
                        '@@ -1,2 +1,3 @@',
                        ' "app"',
                        '+"Z":"content"',
                        ' B',
                    ]
                ),
                action='M',
            )
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckForUseOfChromeAppsDeprecations(
            mock_input_api, mock_output_api
        )
        self.assertEqual(0, len(errors))


class CheckDeprecationOfPreferencesTest(unittest.TestCase):
    # Test that a warning is generated if a preference registration is removed
    # from a random file.
    def testWarning(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'foo.cc',
                ['A', 'B'],
                ['A', 'prefs->RegisterStringPref("foo", "default");', 'B'],
                scm_diff='\n'.join(
                    [
                        '--- foo.cc.old  2020-12-02 20:40:54.430676385 +0100',
                        '+++ foo.cc.new  2020-12-02 20:41:02.086700197 +0100',
                        '@@ -1,3 +1,2 @@',
                        ' A',
                        '-prefs->RegisterStringPref("foo", "default");',
                        ' B',
                    ]
                ),
                action='M',
            )
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckDeprecationOfPreferences(
            mock_input_api, mock_output_api
        )
        self.assertEqual(1, len(errors))
        self.assertIn(
            'Discovered possible removal of preference registrations',
            errors[0].message,
        )

    # Test that a warning is inhibited if the preference registration was moved
    # to the deprecation functions in browser prefs.
    def testNoWarningForMigration(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            # RegisterStringPref was removed from foo.cc.
            MockAffectedFile(
                'foo.cc',
                ['A', 'B'],
                ['A', 'prefs->RegisterStringPref("foo", "default");', 'B'],
                scm_diff='\n'.join(
                    [
                        '--- foo.cc.old  2020-12-02 20:40:54.430676385 +0100',
                        '+++ foo.cc.new  2020-12-02 20:41:02.086700197 +0100',
                        '@@ -1,3 +1,2 @@',
                        ' A',
                        '-prefs->RegisterStringPref("foo", "default");',
                        ' B',
                    ]
                ),
                action='M',
            ),
            # But the preference was properly migrated.
            MockAffectedFile(
                'chrome/browser/prefs/browser_prefs.cc',
                [
                    '// BEGIN_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                    '// END_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                    '// BEGIN_MIGRATE_OBSOLETE_PROFILE_PREFS',
                    'prefs->RegisterStringPref("foo", "default");',
                    '// END_MIGRATE_OBSOLETE_PROFILE_PREFS',
                ],
                [
                    '// BEGIN_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                    '// END_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                    '// BEGIN_MIGRATE_OBSOLETE_PROFILE_PREFS',
                    '// END_MIGRATE_OBSOLETE_PROFILE_PREFS',
                ],
                scm_diff='\n'.join(
                    [
                        '--- browser_prefs.cc.old 2020-12-02 20:51:40.812686731 +0100',
                        '+++ browser_prefs.cc.new 2020-12-02 20:52:02.936755539 +0100',
                        '@@ -2,3 +2,4 @@',
                        ' // END_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                        ' // BEGIN_MIGRATE_OBSOLETE_PROFILE_PREFS',
                        '+prefs->RegisterStringPref("foo", "default");',
                        ' // END_MIGRATE_OBSOLETE_PROFILE_PREFS',
                    ]
                ),
                action='M',
            ),
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckDeprecationOfPreferences(
            mock_input_api, mock_output_api
        )
        self.assertEqual(0, len(errors))

    # Test that a warning is NOT inhibited if the preference registration was
    # moved to a place outside of the migration functions in browser_prefs.cc
    def testWarningForImproperMigration(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            # RegisterStringPref was removed from foo.cc.
            MockAffectedFile(
                'foo.cc',
                ['A', 'B'],
                ['A', 'prefs->RegisterStringPref("foo", "default");', 'B'],
                scm_diff='\n'.join(
                    [
                        '--- foo.cc.old  2020-12-02 20:40:54.430676385 +0100',
                        '+++ foo.cc.new  2020-12-02 20:41:02.086700197 +0100',
                        '@@ -1,3 +1,2 @@',
                        ' A',
                        '-prefs->RegisterStringPref("foo", "default");',
                        ' B',
                    ]
                ),
                action='M',
            ),
            # The registration call was moved to a place in browser_prefs.cc that
            # is outside the migration functions.
            MockAffectedFile(
                'chrome/browser/prefs/browser_prefs.cc',
                [
                    'prefs->RegisterStringPref("foo", "default");',
                    '// BEGIN_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                    '// END_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                    '// BEGIN_MIGRATE_OBSOLETE_PROFILE_PREFS',
                    '// END_MIGRATE_OBSOLETE_PROFILE_PREFS',
                ],
                [
                    '// BEGIN_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                    '// END_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                    '// BEGIN_MIGRATE_OBSOLETE_PROFILE_PREFS',
                    '// END_MIGRATE_OBSOLETE_PROFILE_PREFS',
                ],
                scm_diff='\n'.join(
                    [
                        '--- browser_prefs.cc.old 2020-12-02 20:51:40.812686731 +0100',
                        '+++ browser_prefs.cc.new 2020-12-02 20:52:02.936755539 +0100',
                        '@@ -1,2 +1,3 @@',
                        '+prefs->RegisterStringPref("foo", "default");',
                        ' // BEGIN_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                        ' // END_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                    ]
                ),
                action='M',
            ),
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckDeprecationOfPreferences(
            mock_input_api, mock_output_api
        )
        self.assertEqual(1, len(errors))
        self.assertIn(
            'Discovered possible removal of preference registrations',
            errors[0].message,
        )

    # Check that the presubmit fails if a marker line in browser_prefs.cc is
    # deleted.
    def testDeletedMarkerRaisesError(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/browser/prefs/browser_prefs.cc',
                [
                    '// BEGIN_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                    '// END_MIGRATE_OBSOLETE_LOCAL_STATE_PREFS',
                    '// BEGIN_MIGRATE_OBSOLETE_PROFILE_PREFS',
                    # The following line is deleted for this test
                    # '// END_MIGRATE_OBSOLETE_PROFILE_PREFS',
                ],
            )
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckDeprecationOfPreferences(
            mock_input_api, mock_output_api
        )
        self.assertEqual(1, len(errors))
        self.assertEqual(
            'Broken .*MIGRATE_OBSOLETE_.*_PREFS markers in browser_prefs.cc.',
            errors[0].message,
        )


class AssertAshOnlyCodeTest(unittest.TestCase):
    def testErrorsOnlyOnAshDirectories(self):
        files_in_ash = [
            MockFile('ash/BUILD.gn', []),
            MockFile('chrome/browser/ash/BUILD.gn', []),
        ]
        other_files = [
            MockFile('chrome/browser/BUILD.gn', []),
            MockFile('chrome/browser/foo/BUILD.gn', ['assert(is_chromeos)']),
        ]
        input_api = MockInputApi()
        input_api.files = files_in_ash
        errors = PRESUBMIT.CheckAssertAshOnlyCode(input_api, MockOutputApi())
        self.assertEqual(2, len(errors))

        input_api.files = other_files
        errors = PRESUBMIT.CheckAssertAshOnlyCode(input_api, MockOutputApi())
        self.assertEqual(0, len(errors))

    def testDoesNotErrorOnNonGNFiles(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('ash/test.h', ['assert(is_chromeos)']),
            MockFile('chrome/browser/ash/test.cc', ['assert(is_chromeos)']),
        ]
        errors = PRESUBMIT.CheckAssertAshOnlyCode(input_api, MockOutputApi())
        self.assertEqual(0, len(errors))

    def testDeletedFile(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('ash/BUILD.gn', []),
            MockFile('ash/foo/BUILD.gn', [], action='D'),
        ]
        errors = PRESUBMIT.CheckAssertAshOnlyCode(input_api, MockOutputApi())
        self.assertEqual(1, len(errors))

    def testDoesNotErrorWithAssertion(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('ash/BUILD.gn', ['assert(is_chromeos)']),
            MockFile('chrome/browser/ash/BUILD.gn', ['assert(is_chromeos)']),
            MockFile(
                'chrome/browser/ash/3/BUILD.gn', ['assert(is_chromeos, "test")']
            ),
        ]
        errors = PRESUBMIT.CheckAssertAshOnlyCode(input_api, MockOutputApi())
        self.assertEqual(0, len(errors))


class CheckSanitizedObjectUsageTest(unittest.TestCase):
    def testAllowedCases(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            # Non-C++ files are allowed.
            MockAffectedFile('test20/renderer/foo.md', ['SANITIZED_OBJECT()']),
            # Mentions in a comment are allowed.
            MockAffectedFile(
                'test30/renderer/foo.cc', ['//SANITIZED_OBJECT()']
            ),
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSanitizedObjectUsage(
            mock_input_api, mock_output_api
        )
        self.assertFalse(errors)

    def testDisallowedCases(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('test1/foo.h', ['SANITIZED_OBJECT()']),
            MockAffectedFile('test2/foo.cc', ['SANITIZED_OBJECT()']),
        ]
        mock_output_api = MockOutputApi()
        errors = PRESUBMIT.CheckSanitizedObjectUsage(
            mock_input_api, mock_output_api
        )
        self.assertEqual(1, len(errors))
        self.assertIn(
            'SANITIZED_OBJECT() macro is managed by', errors[0].message
        )


class AssertPythonShebangTest(unittest.TestCase):
    def testError(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('ash/test.py', ['#!/usr/bin/python']),
            MockFile('chrome/test.py', ['#!/usr/bin/python2']),
            MockFile('third_party/blink/test.py', ['#!/usr/bin/python3']),
            MockFile('empty.py', []),
        ]
        errors = PRESUBMIT.CheckPythonShebang(input_api, MockOutputApi())
        self.assertEqual(3, len(errors))

    def testNonError(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('chrome/browser/BUILD.gn', ['#!/usr/bin/python']),
            MockFile(
                'third_party/blink/web_tests/external/test.py',
                ['#!/usr/bin/python2'],
            ),
            MockFile('third_party/test/test.py', ['#!/usr/bin/python3']),
        ]
        errors = PRESUBMIT.CheckPythonShebang(input_api, MockOutputApi())
        self.assertEqual(0, len(errors))


class VerifyDcheckParentheses(unittest.TestCase):
    def testPermissibleUsage(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('okay1.cc', ['DCHECK_IS_ON()']),
            MockFile('okay2.cc', ['#if DCHECK_IS_ON()']),
            # Other constructs that aren't exactly `DCHECK_IS_ON()` do their
            # own thing at their own risk.
            MockFile('okay3.cc', ['PA_DCHECK_IS_ON']),
            MockFile('okay4.cc', ['#if PA_DCHECK_IS_ON']),
            MockFile('okay6.cc', ['PA_BUILDFLAG(PA_DCHECK_IS_ON)']),
        ]
        errors = PRESUBMIT.CheckDCHECK_IS_ONHasBraces(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(errors))

    def testMissingParentheses(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('bad1.cc', ['DCHECK_IS_ON']),
            MockFile('bad2.cc', ['#if DCHECK_IS_ON']),
            MockFile('bad3.cc', ['DCHECK_IS_ON && foo']),
        ]
        errors = PRESUBMIT.CheckDCHECK_IS_ONHasBraces(
            input_api, MockOutputApi()
        )
        self.assertEqual(3, len(errors))
        for error in errors:
            self.assertRegex(error.message, r'DCHECK_IS_ON().+parentheses')


class CheckAndroidTestAnnotations(unittest.TestCase):
    """Test the CheckAndroidTestAnnotations presubmit check."""

    def testBatchTruePositives(self):
        """Examples of when there is no @Batch or @DoNotBatch is correctly flagged."""
        mock_input = MockInputApi()
        mock_input.files = [
            MockFile(
                'path/OneTest.java',
                [
                    '@RunWith(ChromeJUnit4ClassRunner.class)',
                    'public class OneTest {',
                ],
            ),
            MockFile(
                'path/TwoTest.java',
                [
                    '@RunWith(BaseJUnit4ClassRunner.class)',
                    'public class TwoTest {',
                ],
            ),
            MockFile(
                'path/ThreeTest.java',
                [
                    '@Batch(Batch.PER_CLASS)',
                    '@RunWith(BaseRobolectricTestRunner.class)',
                    'public class Three {',
                ],
            ),
            MockFile(
                'path/FourTest.java',
                [
                    '@DoNotBatch(reason = "placeholder reason 1")',
                    '@RunWith(BaseRobolectricTestRunner.class)',
                    'public class Four {',
                ],
            ),
        ]
        errors = PRESUBMIT.CheckAndroidTestAnnotations(
            mock_input, MockOutputApi()
        )
        self.assertEqual(2, len(errors))
        self.assertEqual('error', errors[0].type)
        self.assertEqual(2, len(errors[0].items))
        self.assertIn('OneTest.java', errors[0].items[0])
        self.assertIn('TwoTest.java', errors[0].items[1])
        self.assertEqual('error', errors[1].type)
        self.assertEqual(2, len(errors[1].items))
        self.assertIn('ThreeTest.java', errors[1].items[0])
        self.assertIn('FourTest.java', errors[1].items[1])

    def testBatchAnnotationsPresent(self):
        """Examples of when there is @Batch or @DoNotBatch is correctly flagged."""
        mock_input = MockInputApi()
        mock_input.files = [
            MockFile(
                'path/OneTest.java',
                ['@Batch(Batch.PER_CLASS)', 'public class One {'],
            ),
            MockFile(
                'path/TwoTest.java',
                [
                    '@DoNotBatch(reason = "placeholder reasons.")',
                    'public class Two {',
                ],
            ),
            MockFile(
                'path/ThreeTest.java',
                [
                    '@Batch(Batch.PER_CLASS)',
                    'public class Three extends BaseTestA {',
                ],
                [
                    '@Batch(Batch.PER_CLASS)',
                    'public class Three extends BaseTestB {',
                ],
            ),
            MockFile(
                'path/FourTest.java',
                [
                    '@DoNotBatch(reason = "placeholder reason 1")',
                    'public class Four extends BaseTestA {',
                ],
                [
                    '@DoNotBatch(reason = "placeholder reason 2")',
                    'public class Four extends BaseTestB {',
                ],
            ),
            # Standalone UiAutomator smoke test with ChromeUiAutomatorTestRule (exempt from batch)
            MockFile(
                'path/FiveTest.java',
                [
                    '@RunWith(AndroidJUnit4ClassRunner.class)',
                    'public class Five extends BaseTestA {',
                    '    public ChromeUiAutomatorTestRule mRule = new ChromeUiAutomatorTestRule();',
                    '}',
                ],
            ),
            MockFile(
                'path/SixTest.java',
                [
                    '@RunWith(BaseRobolectricTestRunner.class)',
                    'public class Six extends BaseTestA {',
                ],
                [
                    '@RunWith(BaseRobolectricTestRunner.class)',
                    'public class Six extends BaseTestB {',
                ],
            ),
            MockFile(
                'path/SevenTest.java',
                [
                    '@RunWith(BaseRobolectricTestRunner.class)',
                    'public class Seven extends BaseTestA {',
                ],
                [
                    '@RunWith(BaseRobolectricTestRunner.class)',
                    'public class Seven extends BaseTestB {',
                ],
            ),
            MockFile(
                'path/OtherClass.java',
                ['public class OtherClass {'],
            ),
            MockFile(
                'path/PRESUBMIT.py',
                [
                    '@Batch(Batch.PER_CLASS)',
                    '@DoNotBatch(reason = "placeholder reason)',
                ],
            ),
            MockFile(
                'path/AnnotationTest.java',
                ['public @interface SomeAnnotation {'],
            ),
        ]
        errors = PRESUBMIT.CheckAndroidTestAnnotations(
            mock_input, MockOutputApi()
        )
        self.assertEqual(0, len(errors))

    def testRobolectricBatchErrors(self):
        """Tests that Robolectric tests with @Batch or @DoNotBatch are rejected."""
        mock_input = MockInputApi()
        mock_input.files = [
            # @RunWith before @Batch
            MockFile(
                'path/RunnerFirstTest.java',
                [
                    '@RunWith(BaseRobolectricTestRunner.class)',
                    '@Batch(Batch.UNIT_TESTS)',
                    'public class RunnerFirstTest {',
                ],
            ),
            # @RunWith before @DoNotBatch
            MockFile(
                'path/RunnerFirstDoNotBatchTest.java',
                [
                    '@RunWith(BaseRobolectricTestRunner.class)',
                    '@DoNotBatch(reason = "placeholder")',
                    'public class RunnerFirstDoNotBatchTest {',
                ],
            ),
            # ParameterizedRobolectricTestRunner with @Batch
            MockFile(
                'path/ParameterizedRoboTest.java',
                [
                    '@RunWith(ParameterizedRobolectricTestRunner.class)',
                    '@Batch(Batch.UNIT_TESTS)',
                    'public class ParameterizedRoboTest {',
                ],
            ),
            # Modified Robolectric test with @Batch
            MockFile(
                'path/ModifiedRoboTest.java',
                [
                    '@RunWith(BaseRobolectricTestRunner.class)',
                    '@Batch(Batch.UNIT_TESTS)',
                    'public class ModifiedRoboTest {',
                ],
                action='M',
            ),
            # BaseRobolectricTestRule with @Batch
            MockFile(
                'path/RuleTest.java',
                [
                    '@Batch(Batch.UNIT_TESTS)',
                    'public class RuleTest {',
                    '    @Rule public BaseRobolectricTestRule mRule = new BaseRobolectricTestRule();',
                    '}',
                ],
            ),
        ]
        errors = PRESUBMIT.CheckAndroidTestAnnotations(
            mock_input, MockOutputApi()
        )
        self.assertEqual(1, len(errors))
        self.assertEqual('error', errors[0].type)
        self.assertEqual(5, len(errors[0].items))
        self.assertIn('RunnerFirstTest.java', errors[0].items[0])
        self.assertIn('RunnerFirstDoNotBatchTest.java', errors[0].items[1])
        self.assertIn('ParameterizedRoboTest.java', errors[0].items[2])
        self.assertIn('ModifiedRoboTest.java', errors[0].items[3])
        self.assertIn('RuleTest.java', errors[0].items[4])

    def testWrongRobolectricTestRunner(self):
        mock_input = MockInputApi()
        mock_input.files = [
            MockFile(
                'path/OneTest.java',
                [
                    '@RunWith(RobolectricTestRunner.class)',
                    'public class ThreeTest {',
                ],
            ),
            MockFile(
                'path/TwoTest.java',
                [
                    'import org.chromium.base.test.BaseRobolectricTestRule;',
                    '@RunWith(RobolectricTestRunner.class)',
                    'public class TwoTest {',
                ],
            ),
            MockFile(
                'path/ThreeTest.java',
                [
                    '@RunWith(FooRobolectricTestRunner.class)',
                    'public class ThreeTest {',
                ],
            ),
            MockFile(
                'webapks/FourTest.java',
                [
                    '@RunWith(RobolectricTestRunner.class)',
                    'public class ThreeTest {',
                ],
            ),
        ]
        errors = PRESUBMIT.CheckAndroidTestAnnotations(
            mock_input, MockOutputApi()
        )
        self.assertEqual(1, len(errors))
        self.assertEqual(1, len(errors[0].items))
        self.assertIn('OneTest.java', errors[0].items[0])

    def testIgnoreModifiedFiles(self):
        """Examples of when modified files without @Batch or @DoNotBatch are ignored."""
        mock_input = MockInputApi()
        mock_input.files = [
            MockFile('path/OneTest.java', ['public class OneTest'], action='M'),
            MockFile('path/TwoTest.java', ['public class TwoTest'], action='M'),
        ]
        errors = PRESUBMIT.CheckAndroidTestAnnotations(
            mock_input, MockOutputApi()
        )
        self.assertEqual(0, len(errors))


class CheckAndroidNullAwayAnnotatedClasses(unittest.TestCase):
    """Test the _CheckAndroidNullAwayAnnotatedClasses presubmit check."""

    def testDetectsInClasses(self):
        """Tests that missing @NullMarked or @NullUnmarked are correctly flagged in classes."""
        mock_input = MockInputApi()
        mock_input.files = [
            MockFile('path/OneMissing.java', ['public class OneMissing']),
            MockFile(
                'path/TwoMarked.java',
                [
                    '@NullMarked',
                    'public class TwoMarked {',
                ],
            ),
            MockFile(
                'path/ThreeMarked.java',
                [
                    '@NullUnmarked',
                    'public class ThreeMarked {',
                ],
            ),
            MockFile('path/FourMissing.java', ['class FourMissing']),
        ]
        results = PRESUBMIT._CheckAndroidNullAwayAnnotatedClasses(
            mock_input, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual(2, len(results[0].items))
        self.assertIn('OneMissing.java', results[0].items[0])
        self.assertIn('FourMissing.java', results[0].items[1])

    def testDetectsInAnnotations(self):
        """Tests that missing @NullMarked or @NullUnmarked are correctly flagged in annotations."""
        mock_input = MockInputApi()
        mock_input.files = [
            MockFile('path/OneMissing.java', ['@interface OneMissing']),
            MockFile(
                'path/TwoMarked.java',
                [
                    '@NullMarked',
                    '@interface TwoMarked {',
                ],
            ),
        ]
        results = PRESUBMIT._CheckAndroidNullAwayAnnotatedClasses(
            mock_input, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual(1, len(results[0].items))
        self.assertIn('OneMissing.java', results[0].items[0])

    def testDetectsInInterfaces(self):
        """Tests that missing @NullMarked or @NullUnmarked are correctly flagged in interfaces."""
        mock_input = MockInputApi()
        mock_input.files = [
            MockFile('path/OneMissing.java', ['interface OneMissing']),
            MockFile(
                'path/TwoMarked.java',
                [
                    '@NullMarked',
                    'interface TwoMarked {',
                ],
            ),
        ]
        results = PRESUBMIT._CheckAndroidNullAwayAnnotatedClasses(
            mock_input, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual(1, len(results[0].items))
        self.assertIn('OneMissing.java', results[0].items[0])

    def testOnlyChecksAddedFiles(self):
        """Tests that missing @NullMarked or @NullUnmarked is only flagged in newly added files."""
        mock_input = MockInputApi()
        mock_input.files = [
            MockFile(
                'path/OneMissing.java', ['public class OneMissing'], action='M'
            ),
        ]
        results = PRESUBMIT._CheckAndroidNullAwayAnnotatedClasses(
            mock_input, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testExcludesTests(self):
        """Tests that missing @NullMarked or @NullUnmarked are not flagged in tests."""
        mock_input = MockInputApi()
        mock_input.files = [
            MockFile('path/OneTest.java', ['public class OneTest']),
        ]
        results = PRESUBMIT._CheckAndroidNullAwayAnnotatedClasses(
            mock_input, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testExcludesTestSupport(self):
        """Tests that missing @NullMarked or @NullUnmarked are not flagged in test support classes."""
        mock_input = MockInputApi()
        mock_input.files = [
            MockFile('path/test/Two.java', ['public class Two']),
        ]
        results = PRESUBMIT._CheckAndroidNullAwayAnnotatedClasses(
            mock_input, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class AssertNoJsInIosTest(unittest.TestCase):
    def testErrorJs(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('components/feature/ios/resources/script.js', []),
            MockFile('ios/chrome/feature/resources/script.js', []),
        ]
        results = PRESUBMIT.CheckNoJsInIos(input_api, MockOutputApi())
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual(2, len(results[0].items))

    def testNonError(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('chrome/resources/script.js', []),
            MockFile('components/feature/ios/resources/script.ts', []),
            MockFile('ios/chrome/feature/resources/script.ts', []),
            MockFile('ios/web/feature/resources/script.ts', []),
            MockFile('ios/third_party/script.js', []),
            MockFile('third_party/ios/script.js', []),
        ]
        results = PRESUBMIT.CheckNoJsInIos(input_api, MockOutputApi())
        self.assertEqual(0, len(results))

    def testExistingFilesWarningOnly(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('ios/chrome/feature/resources/script.js', [], action='M'),
            MockFile('ios/chrome/feature/resources/script2.js', [], action='D'),
        ]
        results = PRESUBMIT.CheckNoJsInIos(input_api, MockOutputApi())
        self.assertEqual(1, len(results))
        self.assertEqual('warning', results[0].type)
        self.assertEqual(1, len(results[0].items))

    def testMovedScriptWarningOnly(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('ios/chrome/feature/resources/script.js', [], action='D'),
            MockFile(
                'ios/chrome/renamed_feature/resources/script.js', [], action='A'
            ),
        ]
        results = PRESUBMIT.CheckNoJsInIos(input_api, MockOutputApi())
        self.assertEqual(1, len(results))
        self.assertEqual('warning', results[0].type)
        self.assertEqual(1, len(results[0].items))


class CheckNoAbbreviationInPngFileNameTest(unittest.TestCase):
    def testHasAbbreviation(self):
        """test png file names with abbreviation that fails the check"""
        input_api = MockInputApi()
        input_api.files = [
            MockFile('image_a.png', [], action='A'),
            MockFile('image_a_.png', [], action='A'),
            MockFile('image_a_name.png', [], action='A'),
            MockFile(
                'chrome/ui/feature_name/resources/image_a.png', [], action='A'
            ),
            MockFile(
                'chrome/ui/feature_name/resources/image_a_.png', [], action='A'
            ),
            MockFile(
                'chrome/ui/feature_name/resources/image_a_name.png',
                [],
                action='A',
            ),
        ]
        results = PRESUBMIT.CheckNoAbbreviationInPngFileName(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual(len(input_api.files), len(results[0].items))

    def testNoAbbreviation(self):
        """test png file names without abbreviation that passes the check"""
        input_api = MockInputApi()
        input_api.files = [
            MockFile('a.png', [], action='A'),
            MockFile('_a.png', [], action='A'),
            MockFile('image.png', [], action='A'),
            MockFile('image_ab_.png', [], action='A'),
            MockFile('image_ab_name.png', [], action='A'),
            # These paths used to fail because `feature_a_name` matched the regex by mistake.
            # They should pass now because the path components ahead of the file name are ignored in the check.
            MockFile(
                'chrome/ui/feature_a_name/resources/a.png', [], action='A'
            ),
            MockFile(
                'chrome/ui/feature_a_name/resources/_a.png', [], action='A'
            ),
            MockFile(
                'chrome/ui/feature_a_name/resources/image.png', [], action='A'
            ),
            MockFile(
                'chrome/ui/feature_a_name/resources/image_ab_.png',
                [],
                action='A',
            ),
            MockFile(
                'chrome/ui/feature_a_name/resources/image_ab_name.png',
                [],
                action='A',
            ),
        ]
        results = PRESUBMIT.CheckNoAbbreviationInPngFileName(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class CheckDanglingUntriagedTest(unittest.TestCase):
    def testError(self):
        """Test patch adding dangling pointers are reported"""
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.change.DescriptionText = lambda: 'description'
        mock_input_api.files = [
            MockAffectedFile(
                local_path='foo/foo.cc',
                old_contents=['raw_ptr<T>'],
                new_contents=['raw_ptr<T, DanglingUntriaged>'],
            )
        ]
        msgs = PRESUBMIT.CheckDanglingUntriaged(mock_input_api, mock_output_api)
        self.assertEqual(len(msgs), 1)
        self.assertEqual(len(msgs[0].message), 10)
        self.assertEqual(
            msgs[0].message[0],
            'Unexpected new occurrences of `DanglingUntriaged` detected. Please',
        )


class CheckDanglingUntriagedTest(unittest.TestCase):  # noqa: F811
    def testError(self):
        """Test patch adding dangling pointers are reported"""
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.change.DescriptionText = lambda: 'description'
        mock_input_api.files = [
            MockAffectedFile(
                local_path='foo/foo.cc',
                old_contents=['raw_ptr<T>'],
                new_contents=['raw_ptr<T, DanglingUntriaged>'],
            )
        ]
        msgs = PRESUBMIT.CheckDanglingUntriaged(mock_input_api, mock_output_api)
        self.assertEqual(len(msgs), 1)
        self.assertTrue(
            (
                'Unexpected new occurrences of `DanglingUntriaged` detected'
                in msgs[0].message
            )
        )

    def testNonCppFile(self):
        """Test patch adding dangling pointers are not reported in non C++ files"""
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.change.DescriptionText = lambda: 'description'
        mock_input_api.files = [
            MockAffectedFile(
                local_path='foo/README.md',
                old_contents=[''],
                new_contents=['The DanglingUntriaged annotation means'],
            )
        ]
        msgs = PRESUBMIT.CheckDanglingUntriaged(mock_input_api, mock_output_api)
        self.assertEqual(len(msgs), 0)

    def testDeveloperAcknowledgeInCommitDescription(self):
        """Test patch adding dangling pointers, but acknowledged by the developers
        aren't reported"""
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile(
                local_path='foo/foo.cc',
                old_contents=['raw_ptr<T>'],
                new_contents=['raw_ptr<T, DanglingUntriaged>'],
            )
        ]
        mock_input_api.change.DescriptionText = lambda: (
            'DanglingUntriaged-notes: Sorry about this!'
        )
        msgs = PRESUBMIT.CheckDanglingUntriaged(mock_input_api, mock_output_api)
        self.assertEqual(len(msgs), 0)

    def testDeveloperAcknowledgeInCommitFooter(self):
        """Test patch adding dangling pointers, but acknowledged by the developers
        aren't reported"""
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile(
                local_path='foo/foo.cc',
                old_contents=['raw_ptr<T>'],
                new_contents=['raw_ptr<T, DanglingUntriaged>'],
            )
        ]
        mock_input_api.change.DescriptionText = lambda: 'description'
        mock_input_api.change.footers['DanglingUntriaged-notes'] = ['Sorry!']
        msgs = PRESUBMIT.CheckDanglingUntriaged(mock_input_api, mock_output_api)
        self.assertEqual(len(msgs), 0)

    def testCongrats(self):
        """Test the presubmit congrats users removing dangling pointers"""
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile(
                local_path='foo/foo.cc',
                old_contents=['raw_ptr<T, DanglingUntriaged>'],
                new_contents=['raw_ptr<T>'],
            )
        ]
        mock_input_api.change.DescriptionText = lambda: (
            'This patch fixes some DanglingUntriaged pointers!'
        )
        msgs = PRESUBMIT.CheckDanglingUntriaged(mock_input_api, mock_output_api)
        self.assertEqual(len(msgs), 1)
        self.assertIn('DanglingUntriaged pointers removed: 1', msgs[0].message)
        self.assertIn('Thank you!', msgs[0].message)

    def testRenameFile(self):
        """Patch that we do not warn about DanglingUntriaged when moving files"""
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_input_api.files = [
            MockAffectedFile(
                local_path='foo/foo.cc',
                old_contents=['raw_ptr<T, DanglingUntriaged>'],
                new_contents=[''],
                action='D',
            ),
            MockAffectedFile(
                local_path='foo/foo.cc',
                old_contents=[''],
                new_contents=['raw_ptr<T, DanglingUntriaged>'],
                action='A',
            ),
        ]
        mock_input_api.change.DescriptionText = lambda: 'This patch moves files'
        msgs = PRESUBMIT.CheckDanglingUntriaged(mock_input_api, mock_output_api)
        self.assertEqual(len(msgs), 0)

    def testUnmodifiedDiffSkipped(self):
        """Test files without DanglingUntriaged in diff are skipped without reading full contents."""
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_file = MockAffectedFile(
            local_path='foo/foo.cc',
            old_contents=['int a = 1;'],
            new_contents=['int a = 2;'],
        )
        mock_file.OldContents = mock.Mock(
            side_effect=AssertionError(
                'OldContents should not be called when diff lacks DanglingUntriaged'
            )
        )
        mock_file.NewContents = mock.Mock(
            side_effect=AssertionError(
                'NewContents should not be called when diff lacks DanglingUntriaged'
            )
        )

        mock_input_api.files = [mock_file]
        mock_input_api.change.DescriptionText = lambda: 'description'
        msgs = PRESUBMIT.CheckDanglingUntriaged(mock_input_api, mock_output_api)
        self.assertEqual(len(msgs), 0)
        mock_file.OldContents.assert_not_called()
        mock_file.NewContents.assert_not_called()

    def testModifiedDiffCallsContents(self):
        """Test files with DanglingUntriaged in diff do read contents and report violations."""
        mock_input_api = MockInputApi()
        mock_output_api = MockOutputApi()

        mock_file = MockAffectedFile(
            local_path='foo/foo.cc',
            old_contents=['raw_ptr<T>'],
            new_contents=['raw_ptr<T, DanglingUntriaged>'],
        )
        mock_input_api.files = [mock_file]
        mock_input_api.change.DescriptionText = lambda: 'description'
        msgs = PRESUBMIT.CheckDanglingUntriaged(mock_input_api, mock_output_api)
        self.assertEqual(len(msgs), 1)
        self.assertTrue(
            any(
                'Unexpected new occurrences of `DanglingUntriaged`' in m.message
                for m in msgs
            )
        )


class CheckInlineConstexprDefinitionsInHeadersTest(unittest.TestCase):
    def testNoInlineConstexprInHeaderFile(self):
        """Tests that non-inlined constexpr variables in headers fail the test."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('src/constants.h', ['constexpr int kVersion = 5;'])
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))

    def testNoInlineConstexprInHeaderFileInitializedFromFunction(self):
        """Tests that non-inlined constexpr header variables that are initialized from a function fail."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'src/constants.h', ['constexpr int kVersion = GetVersion();']
            )
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))

    def testNoInlineConstexprInHeaderFileInitializedWithExpression(self):
        """Tests that non-inlined constexpr header variables initialized with an expression fail."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'src/constants.h', ['constexpr int kVersion = (4 + 5)*3;']
            )
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))

    def testNoInlineConstexprInHeaderFileBraceInitialized(self):
        """Tests that non-inlined constexpr header variables that are brace-initialized fail."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('src/constants.h', ['constexpr int kVersion{5};'])
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))

    def testNoInlineConstexprInHeaderWithAttribute(self):
        """Tests that non-inlined constexpr header variables that have compiler attributes fail."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'src/constants.h',
                ['constexpr [[maybe_unused]] int kVersion{5};'],
            )
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))

    def testInlineConstexprInHeaderWithAttribute(self):
        """Tests that inlined constexpr header variables that have compiler attributes pass."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'src/constants.h',
                ['inline constexpr [[maybe_unused]] int kVersion{5};'],
            ),
            MockAffectedFile(
                'src/constants.h',
                ['constexpr inline [[maybe_unused]] int kVersion{5};'],
            ),
            MockAffectedFile(
                'src/constants.h',
                ['inline constexpr [[maybe_unused]] inline int kVersion{5};'],
            ),
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testNoInlineConstexprInHeaderFileMultipleLines(self):
        """Tests that non-inlined constexpr header variable definitions spanning multiple lines fail."""
        input_api = MockInputApi()
        lines = [
            'constexpr char kLongName =',
            '    "This is a very long name of something.";',
        ]
        input_api.files = [MockAffectedFile('src/constants.h', lines)]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))

    def testNoInlineConstexprInCCFile(self):
        """Tests that non-inlined constexpr variables in .cc files pass the test."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'src/implementation.cc', ['constexpr int kVersion = 5;']
            )
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testInlineConstexprInHeaderFile(self):
        """Tests that inlined constexpr variables in header files pass the test."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'src/constants.h', ['constexpr inline int kX = 5;']
            ),
            MockAffectedFile(
                'src/version.h', ['inline constexpr float kY = 5.0f;']
            ),
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testConstexprStandaloneFunctionInHeaderFile(self):
        """Tests that non-inlined constexpr functions in headers pass the test."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('src/helpers.h', ['constexpr int GetVersion();'])
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testConstexprWithAbseilAttributeInHeader(self):
        """Tests that non-inlined constexpr variables with Abseil-type prefixes in headers fail."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'src/helpers.h', ['ABSL_FOOFOO constexpr int i = 5;']
            )
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))

    def testInlineConstexprWithAbseilAttributeInHeader(self):
        """Tests that inlined constexpr variables with Abseil-type prefixes in headers pass."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'src/helpers.h', ['constexpr ABSL_FOO inline int i = 5;']
            )
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testConstexprWithClangAttributeInHeader(self):
        """Tests that non-inlined constexpr variables with attributes with colons in headers fail."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'src/helpers.h',
                ['[[clang::someattribute]] constexpr int i = 5;'],
            )
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(warnings))

    def testInlineConstexprWithClangAttributeInHeader(self):
        """Tests that inlined constexpr variables with attributes with colons in headers pass."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'src/helpers.h',
                ['constexpr [[clang::someattribute]] inline int i = 5;'],
            )
        ]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testNoExplicitInlineConstexprInsideClassInHeaderFile(self):
        """Tests that non-inlined constexpr class members pass the test."""
        input_api = MockInputApi()
        lines = [
            'class SomeClass {',
            ' public:',
            '  static constexpr kVersion = 5;',
            '};',
        ]
        input_api.files = [MockAffectedFile('src/class.h', lines)]
        warnings = PRESUBMIT.CheckInlineConstexprDefinitionsInHeaders(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(warnings))

    def testTodoBugReferencesWithOldBugId(self):
        """Tests that an old monorail bug ID in a TODO fails."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('src/helpers.h', ['// TODO(crbug.com/12345)'])
        ]
        warnings = PRESUBMIT.CheckTodoBugReferences(input_api, MockOutputApi())
        self.assertEqual(1, len(warnings))

    def testTodoBugReferencesWithUpdatedBugId(self):
        """Tests that a new issue tracker bug ID in a TODO passes."""
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('src/helpers.h', ['// TODO(crbug.com/40781525)'])
        ]
        warnings = PRESUBMIT.CheckTodoBugReferences(input_api, MockOutputApi())
        self.assertEqual(0, len(warnings))


class CheckDeprecatedSyncConsentFunctionsTest(unittest.TestCase):
    class Result(enum.Enum):
        OK = 1
        WARNING = 2
        ERROR = 3

    @dataclasses.dataclass(frozen=True)
    class TestCase:
        path: str
        content: str
        expected_result: Result  # noqa: F821

    """Test the presubmit for deprecated ConsentLevel::kSync functions."""

    def testCppPath(self):
        TestCase = self.TestCase
        Result = self.Result
        test_cases = (
            TestCase(
                'chrome/browser/android/file.cc', 'OtherFunction()', Result.OK
            ),
            TestCase(
                'chrome/browser/sync/test/integration/sync_test_utils_android'
                '.cc',
                'ConsentLevel::kSync',
                Result.WARNING,
            ),
            TestCase(
                'chrome/android/file.cc', 'ConsentLevel::kSync', Result.ERROR
            ),
            TestCase('ios/file.mm', 'CanSyncFeatureStart()', Result.ERROR),
            TestCase('ios/file.h', 'CanSyncFeatureStart()', Result.ERROR),
            TestCase(
                'components/mac/foo.mm', 'CanSyncFeatureStart()', Result.WARNING
            ),
            TestCase(
                'components/foo/ios/file.cc',
                'IsSyncFeatureEnabled()',
                Result.ERROR,
            ),
            TestCase(
                'components/foo/delegate_android.cc',
                'IsSyncFeatureActive()',
                Result.ERROR,
            ),
            TestCase(
                'components/foo/delegate_ios.cc',
                'IsSyncFeatureActive()',
                Result.ERROR,
            ),
            TestCase(
                'components/foo/android_delegate.cc',
                'IsSyncFeatureActive()',
                Result.ERROR,
            ),
            TestCase(
                'components/foo/ios_delegate.cc',
                'IsSyncFeatureActive()',
                Result.ERROR,
            ),
            TestCase(
                'chrome/browser/file.cc', 'HasSyncConsent()', Result.WARNING
            ),
            TestCase('bios/file.cc', 'HasSyncConsent()', Result.WARNING),
            TestCase(
                'components/kiosk/file.cc', 'HasSyncConsent()', Result.WARNING
            ),
        )
        input_api = MockInputApi()
        input_api.files = [MockFile(t.path, [t.content]) for t in test_cases]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        i = 0
        for t in test_cases:
            if t.expected_result == Result.ERROR:
                self.assertLess(i, len(results))
                self.assertIn(t.path, results[i].message)
                self.assertEqual('error', results[i].type)
                i += 1
        for t in test_cases:
            if t.expected_result == Result.WARNING:
                self.assertLess(i, len(results))
                self.assertIn(t.path, results[i].message)
                self.assertEqual('warning', results[i].type)
                i += 1
        self.assertEqual(i, len(results))


class CheckAnonymousNamespaceTest(unittest.TestCase):
    """Test the presubmit for anonymous namespaces."""

    def testAnonymousNamespace(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('chrome/test.h', ['namespace {']),
            MockFile('chrome/test.cc', ['namespace {']),
            MockFile('chrome/test.java', ['namespace {']),
            MockFile('chrome/test.cpp', ['namespace {']),
            MockFile('chrome/test.txt', ['namespace {']),
        ]

        results = PRESUBMIT.CheckNoBannedPatterns(input_api, MockOutputApi())

        self.assertEqual(1, len(results))
        self.assertIn('chrome/test.h', results[0].message)
        self.assertNotIn('chrome/test.cc', results[0].message)
        self.assertNotIn('chrome/test.java', results[0].message)
        self.assertNotIn('chrome/test.cpp', results[0].message)
        self.assertNotIn('chrome/test.txt', results[0].message)


class CheckBaseFeatureMacroTest(unittest.TestCase):
    def testBaseFeatureMacro(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            # #################################################################
            # Valid cases (no warnings)
            # #################################################################
            MockAffectedFile(
                'valid1.cc',
                ['BASE_FEATURE(kMyToggle, base::FEATURE_ENABLED_BY_DEFAULT);'],
            ),
            MockAffectedFile(
                'valid_multiline.cc',
                [
                    'BASE_FEATURE(kMyMultilineToggle,',
                    '    base::FEATURE_ENABLED_BY_DEFAULT);',
                ],
            ),
            MockAffectedFile(
                'valid_complex_arg.cc',
                [
                    '#if BUILDFLAG(IS_ANDROID)',
                    'BASE_FEATURE(kMyToggle, '
                    'base::FEATURE_ENABLED_BY_DEFAULT);',
                    '#else',
                    'BASE_FEATURE(kMyToggle, '
                    'base::FEATURE_DISABLED_BY_DEFAULT);',
                    '#endif',
                    'BASE_FEATURE(kMyConditionalToggle,',
                    '    BUILDFLAG(IS_ANDROID) ? '
                    'base::FEATURE_ENABLED_BY_DEFAULT',
                    '                          : '
                    'base::FEATURE_DISABLED_BY_DEFAULT);',
                ],
            ),
            MockAffectedFile(
                'valid_comment.cc',
                [
                    '// BASE_FEATURE(invalidToggle, '
                    'base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            MockAffectedFile(
                'valid_3param_comment.cc',
                [
                    '// BASE_FEATURE(kMyToggle, "MyToggle", '
                    'base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            MockAffectedFile(
                'valid1_runtime_mutable.cc',
                [
                    'BASE_RUNTIME_MUTABLE_FEATURE(kMyToggle,'
                    ' base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            MockAffectedFile(
                'valid_multiline_runtime_mutable.cc',
                [
                    'BASE_RUNTIME_MUTABLE_FEATURE(',
                    '    kMyMultilineToggle,',
                    '    base::FEATURE_ENABLED_BY_DEFAULT);',
                ],
            ),
            MockAffectedFile(
                'valid_complex_arg_runtime_mutable.cc',
                [
                    '#if BUILDFLAG(IS_ANDROID)',
                    'BASE_RUNTIME_MUTABLE_FEATURE(kMyToggle,'
                    ' base::FEATURE_ENABLED_BY_DEFAULT);',
                    '#else',
                    'BASE_RUNTIME_MUTABLE_FEATURE(kMyToggle,'
                    ' base::FEATURE_DISABLED_BY_DEFAULT);',
                    '#endif',
                ],
            ),
            MockAffectedFile(
                'valid_comment_runtime_mutable.cc',
                [
                    '// BASE_RUNTIME_MUTABLE_FEATURE(invalidToggle, '
                    'base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            MockAffectedFile(
                'valid_3param_comment_runtime_mutable.cc',
                [
                    '// BASE_RUNTIME_MUTABLE_FEATURE(kMyToggle, "MyToggle", '
                    'base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            # #################################################################
            # Cases that should produce errors (3-arg where C++ identifier
            # matches 'k' + string literal).
            # #################################################################
            MockAffectedFile(
                'error_3param.cc',
                [
                    'BASE_FEATURE(kMyToggle, "MyToggle", '
                    'base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            MockAffectedFile(
                'error_3param_multiline.cc',
                [
                    'BASE_FEATURE(kMyToggle,',
                    '             "MyToggle",',
                    '             base::FEATURE_ENABLED_BY_DEFAULT);',
                ],
            ),
            MockAffectedFile(
                'error_3param_runtime_mutable.cc',
                [
                    'BASE_RUNTIME_MUTABLE_FEATURE(kMyToggle, "MyToggle", '
                    'base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            MockAffectedFile(
                'error_3param_multiline_runtime_mutable.cc',
                [
                    'BASE_RUNTIME_MUTABLE_FEATURE(',
                    '    kMyToggle,',
                    '    "MyToggle",',
                    '    base::FEATURE_ENABLED_BY_DEFAULT);',
                ],
            ),
            # #################################################################
            # Cases that should produce warnings.
            # #################################################################
            MockAffectedFile(
                'warning_3param_mismatch.cc',
                [
                    'BASE_FEATURE(kMyToggle, "OtherToggleName", '
                    'base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            MockAffectedFile(
                'warning_no_k.cc',
                ['BASE_FEATURE(MyToggle, base::FEATURE_ENABLED_BY_DEFAULT);'],
            ),
            MockAffectedFile(
                'warning_lowercase_after_k.cc',
                ['BASE_FEATURE(kmyToggle, base::FEATURE_ENABLED_BY_DEFAULT);'],
            ),
            MockAffectedFile(
                'warning_3param_multiline_mismatch.cc',
                [
                    'BASE_FEATURE(kMyToggle,',
                    '             "OtherToggleName",',
                    '             base::FEATURE_ENABLED_BY_DEFAULT);',
                ],
            ),
            MockAffectedFile(
                'warning_3param_runtime_mutable_mismatch.cc',
                [
                    'BASE_RUNTIME_MUTABLE_FEATURE(kMyToggle, "OtherToggleName", '
                    'base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            MockAffectedFile(
                'warning_no_k_runtime_mutable.cc',
                [
                    'BASE_RUNTIME_MUTABLE_FEATURE('
                    'MyToggle, base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            MockAffectedFile(
                'warning_lowercase_after_k_runtime_mutable.cc',
                [
                    'BASE_RUNTIME_MUTABLE_FEATURE(kmyToggle, '
                    'base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            MockAffectedFile(
                'warning_3param_multiline_runtime_mutable_mismatch.cc',
                [
                    'BASE_RUNTIME_MUTABLE_FEATURE(',
                    '    kMyToggle,',
                    '    "OtherToggleName",',
                    '    base::FEATURE_ENABLED_BY_DEFAULT);',
                ],
            ),
        ]
        results = PRESUBMIT.CheckBaseFeatureMacro(
            mock_input_api, MockOutputApi()
        )

        self.assertEqual(2, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual('BASE_FEATURE() macro naming:', results[0].message)
        errors = results[0].items

        expected_errors = [
            '    error_3param.cc:1: Use of the 3-argument BASE_FEATURE and '
            'BASE_RUNTIME_MUTABLE_FEATURE macros where the C++ identifier '
            'matches the string literal is not allowed. Use the 2-argument '
            'version instead.',
            '    error_3param_multiline.cc:1: Use of the 3-argument '
            'BASE_FEATURE and BASE_RUNTIME_MUTABLE_FEATURE macros where the '
            'C++ identifier matches the string literal is not allowed. Use '
            'the 2-argument version instead.',
            '    error_3param_runtime_mutable.cc:1: Use of the 3-argument '
            'BASE_FEATURE and BASE_RUNTIME_MUTABLE_FEATURE macros where the '
            'C++ identifier matches the string literal is not allowed. Use '
            'the 2-argument version instead.',
            '    error_3param_multiline_runtime_mutable.cc:1: Use of the '
            '3-argument BASE_FEATURE and BASE_RUNTIME_MUTABLE_FEATURE macros '
            'where the C++ identifier matches the string literal is not '
            'allowed. Use the 2-argument version instead.',
        ]

        self.maxDiff = None
        self.assertEqual(len(expected_errors), len(errors))
        self.assertCountEqual(expected_errors, errors)

        self.assertEqual('warning', results[1].type)
        self.assertEqual('BASE_FEATURE() macro naming:', results[1].message)
        warnings = results[1].items

        expected_warnings = [
            '    warning_3param_mismatch.cc:1: Use of the 3-argument '
            'BASE_FEATURE and BASE_RUNTIME_MUTABLE_FEATURE macros with a '
            'string literal is discouraged. Prefer using an identical '
            'spelling for the feature constant and the string literal '
            'identifying it, and using the 2-argument version instead.',
            '    warning_3param_multiline_mismatch.cc:1: Use of the '
            '3-argument BASE_FEATURE and BASE_RUNTIME_MUTABLE_FEATURE macros '
            'with a string literal is discouraged. Prefer using an identical '
            'spelling for the feature constant and the string literal '
            'identifying it, and using the 2-argument version instead.',
            '    warning_no_k.cc:1: Feature identifier "MyToggle" should start '
            'with "k" followed by an uppercase letter.',
            '    warning_lowercase_after_k.cc:1: Feature identifier "kmyToggle"'
            ' should start with "k" followed by an uppercase letter.',
            '    warning_3param_runtime_mutable_mismatch.cc:1: Use of the '
            '3-argument BASE_FEATURE and BASE_RUNTIME_MUTABLE_FEATURE macros '
            'with a string literal is discouraged. Prefer using an identical '
            'spelling for the feature constant and the string literal '
            'identifying it, and using the 2-argument version instead.',
            '    warning_3param_multiline_runtime_mutable_mismatch.cc:1: Use '
            'of the 3-argument BASE_FEATURE and BASE_RUNTIME_MUTABLE_FEATURE '
            'macros with a string literal is discouraged. Prefer using an '
            'identical spelling for the feature constant and the string '
            'literal identifying it, and using the 2-argument version '
            'instead.',
            '    warning_no_k_runtime_mutable.cc:1: Feature identifier '
            '"MyToggle" should start with "k" followed by an uppercase letter.',
            '    warning_lowercase_after_k_runtime_mutable.cc:1: Feature '
            'identifier "kmyToggle" should start with "k" followed by an '
            'uppercase letter.',
        ]

        self.assertEqual(len(expected_warnings), len(warnings))
        self.assertCountEqual(expected_warnings, warnings)

    def testBaseFeatureMacroInvalidState(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'invalid_ternary.cc',
                [
                    'BASE_FEATURE(kMyToggle,',
                    '    BUILDFLAG(IS_UNSUPPORTED_PLATFORM) ? '
                    'base::FEATURE_DISABLED_BY_DEFAULT',
                    '                                       : '
                    'base::FEATURE_ENABLED_BY_DEFAULT);',
                ],
            ),
            MockAffectedFile(
                'invalid_function.cc',
                ['BASE_FEATURE(kMyToggle, GetDefaultState(vector<int>(1)));'],
            ),
        ]
        results = PRESUBMIT.CheckBaseFeatureMacro(
            mock_input_api, MockOutputApi()
        )

        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual('BASE_FEATURE() default state:', results[0].message)
        errors = results[0].items

        expected_errors = [
            '    invalid_ternary.cc:1: Unable to parse default state for '
            'feature "MyToggle". Default state must be a literal constant '
            '(e.g. base::FEATURE_ENABLED_BY_DEFAULT or '
            'base::FEATURE_DISABLED_BY_DEFAULT); use #if/#else preprocessor '
            'blocks instead of ternary or helper expressions.',
            '    invalid_function.cc:1: Unable to parse default state for '
            'feature "MyToggle". Default state must be a literal constant '
            '(e.g. base::FEATURE_ENABLED_BY_DEFAULT or '
            'base::FEATURE_DISABLED_BY_DEFAULT); use #if/#else preprocessor '
            'blocks instead of ternary or helper expressions.',
        ]
        self.assertEqual(expected_errors, errors)

    def testBaseFeatureMacroInvalidStateExistingFeature(self):
        # Editing an existing feature that the parser can't read only warns,
        # while adding a new one in the same file is an error.
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'existing.cc',
                [
                    'BASE_FEATURE(kOldToggle, GetDefaultState(2));',
                    'BASE_FEATURE(kNewToggle, GetDefaultState(1));',
                ],
                old_contents=['BASE_FEATURE(kOldToggle, GetDefaultState(1));'],
            ),
        ]
        results = PRESUBMIT.CheckBaseFeatureMacro(
            mock_input_api, MockOutputApi()
        )

        self.assertEqual(2, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual('BASE_FEATURE() default state:', results[0].message)
        self.assertEqual(1, len(results[0].items))
        self.assertIn('existing.cc:2:', results[0].items[0])
        self.assertIn('"NewToggle"', results[0].items[0])
        self.assertEqual('warning', results[1].type)
        self.assertEqual('BASE_FEATURE() default state:', results[1].message)
        self.assertEqual(1, len(results[1].items))
        self.assertIn('existing.cc:1:', results[1].items[0])
        self.assertIn('"OldToggle"', results[1].items[0])

    def testBaseFeatureMacroInvalidStateInTestFileSkipped(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'base/feature_list_unittest.cc',
                ['BASE_FEATURE(kMyToggle, GetDefaultState(vector<int>(1)));'],
            ),
            MockAffectedFile(
                'chrome/browser/foo/test/fake_features.cc',
                ['BASE_FEATURE(kMyToggle, kTestDefaultState);'],
            ),
        ]
        results = PRESUBMIT.CheckBaseFeatureMacro(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual([], results)

    def testNoBaseFeatureInContents(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'valid_no_macro.cc', ['int x = 42;', 'void helper() {}']
            ),
        ]
        results = PRESUBMIT.CheckBaseFeatureMacro(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testBaseRuntimeMutableFeatureErrorAndWarning(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'error_3param_runtime_mutable.cc',
                [
                    'BASE_RUNTIME_MUTABLE_FEATURE(kMyToggle, "MyToggle", '
                    'base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
            MockAffectedFile(
                'warning_3param_runtime_mutable.cc',
                [
                    'BASE_RUNTIME_MUTABLE_FEATURE(kMyToggle, "OtherToggle", '
                    'base::FEATURE_ENABLED_BY_DEFAULT);'
                ],
            ),
        ]
        results = PRESUBMIT.CheckBaseFeatureMacro(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(2, len(results))
        self.assertEqual('error', results[0].type)
        self.assertIn(
            'Use of the 3-argument BASE_FEATURE and '
            'BASE_RUNTIME_MUTABLE_FEATURE macros where the C++ identifier '
            'matches the string literal is not allowed.',
            results[0].items[0],
        )
        self.assertEqual('warning', results[1].type)
        self.assertIn(
            'Use of the 3-argument BASE_FEATURE and '
            'BASE_RUNTIME_MUTABLE_FEATURE macros with a string literal is '
            'discouraged.',
            results[1].items[0],
        )


class CheckBaseFeatureParamMacroTest(unittest.TestCase):
    def testBaseFeatureParamMacro(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            # #################################################################
            # Valid cases (no warnings)
            # #################################################################
            # 4-arg BASE_FEATURE_PARAM (short form, preferred).
            MockAffectedFile(
                'valid_4arg.cc',
                ['BASE_FEATURE_PARAM(int, kMyParam, &kMyFeature, 42);'],
            ),
            # 4-arg BASE_FEATURE_PARAM multiline.
            MockAffectedFile(
                'valid_4arg_multiline.cc',
                [
                    'BASE_FEATURE_PARAM(int,',
                    '                   kMyParam,',
                    '                   &kMyFeature,',
                    '                   42);',
                ],
            ),
            # 4-arg BASE_FEATURE_PARAM with std::string default (string
            # literal is the default value, not a name).
            MockAffectedFile(
                'valid_string_default.cc',
                [
                    'BASE_FEATURE_PARAM(std::string, kMyStringParam, '
                    '&kMyFeature, "default_value");'
                ],
            ),
            # 4-arg BASE_FEATURE_PARAM with a template type containing a
            # comma inside angle brackets. The regex should treat the whole
            # template as one argument.
            MockAffectedFile(
                'valid_template_type.cc',
                [
                    'BASE_FEATURE_PARAM(std::map<int, std::string>, '
                    'kMyMapParam, &kMyFeature, {});'
                ],
            ),
            # 4-arg BASE_FEATURE_PARAM with a default value that is a
            # function call containing commas. The regex should treat the
            # whole call as one argument.
            MockAffectedFile(
                'valid_nested_call.cc',
                [
                    'BASE_FEATURE_PARAM(base::TimeDelta, kMyTimeParam, '
                    '&kMyFeature, base::Seconds(30, 0));'
                ],
            ),
            # 5-arg BASE_FEATURE_ENUM_PARAM (short form, preferred).
            MockAffectedFile(
                'valid_enum_5arg.cc',
                [
                    'BASE_FEATURE_ENUM_PARAM(MyEnum, kMyEnumParam, &kMyFeature,',
                    '    MyEnum::kFirst, &kOptions);',
                ],
            ),
            # Commented out macro (should be ignored).
            MockAffectedFile(
                'valid_comment.cc',
                [
                    '// BASE_FEATURE_PARAM(int, kMyParam, &kMyFeature, '
                    '"MyParam", 42);',
                ],
            ),
            # #################################################################
            # Cases that should produce errors (where C++ identifier matches
            # 'k' + string literal).
            # #################################################################
            # 5-arg BASE_FEATURE_PARAM with matching name.
            MockAffectedFile(
                'error_5arg_param.cc',
                [
                    'BASE_FEATURE_PARAM(int, kMyParam, &kMyFeature, '
                    '"MyParam", 42);',
                ],
            ),
            # 5-arg BASE_FEATURE_PARAM multiline with matching name.
            MockAffectedFile(
                'error_5arg_multiline.cc',
                [
                    'BASE_FEATURE_PARAM(int,',
                    '                   kMyParam,',
                    '                   &kMyFeature,',
                    '                   "MyParam",',
                    '                   42);',
                ],
            ),
            # 6-arg BASE_FEATURE_ENUM_PARAM with matching name.
            MockAffectedFile(
                'error_6arg_enum.cc',
                [
                    'BASE_FEATURE_ENUM_PARAM(MyEnum, kMyEnumParam, &kMyFeature,',
                    '    "MyEnumParam", MyEnum::kFirst, &kOptions);',
                ],
            ),
            # #################################################################
            # Cases that should produce warnings.
            # #################################################################
            # 5-arg BASE_FEATURE_PARAM (mismatched explicit string name).
            MockAffectedFile(
                'warning_5arg_param_mismatch.cc',
                [
                    'BASE_FEATURE_PARAM(int, kMyParam, &kMyFeature, '
                    '"my_param", 42);',
                ],
            ),
            # 5-arg BASE_FEATURE_PARAM multiline (mismatched explicit name).
            MockAffectedFile(
                'warning_5arg_multiline_mismatch.cc',
                [
                    'BASE_FEATURE_PARAM(int,',
                    '                   kMyParam,',
                    '                   &kMyFeature,',
                    '                   "my_param",',
                    '                   42);',
                ],
            ),
            # 6-arg BASE_FEATURE_ENUM_PARAM (mismatched explicit string name).
            MockAffectedFile(
                'warning_6arg_enum.cc',
                [
                    'BASE_FEATURE_ENUM_PARAM(MyEnum, kMyEnumParam, &kMyFeature,',
                    '    "my_enum_param", MyEnum::kFirst, &kOptions);',
                ],
            ),
            # Identifier without 'k' prefix.
            MockAffectedFile(
                'warning_no_k.cc',
                ['BASE_FEATURE_PARAM(int, MyParam, &kMyFeature, 42);'],
            ),
            # Identifier with lowercase after 'k'.
            MockAffectedFile(
                'warning_lowercase.cc',
                ['BASE_FEATURE_PARAM(int, kmyParam, &kMyFeature, 42);'],
            ),
            # Enum param identifier without 'k' prefix.
            MockAffectedFile(
                'warning_enum_no_k.cc',
                [
                    'BASE_FEATURE_ENUM_PARAM(MyEnum, MyEnumParam, &kMyFeature,',
                    '    MyEnum::kFirst, &kOptions);',
                ],
            ),
        ]
        results = PRESUBMIT.CheckBaseFeatureParamMacro(
            mock_input_api, MockOutputApi()
        )

        self.assertEqual(2, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual(
            'BASE_FEATURE_PARAM()/BASE_FEATURE_ENUM_PARAM() macro naming:',
            results[0].message,
        )
        errors = results[0].items

        expected_errors = [
            '    error_5arg_param.cc:1: The 5-argument BASE_FEATURE_PARAM '
            'macro where the C++ identifier matches the string literal is not '
            'allowed. Use the 4-argument version instead.',
            '    error_5arg_multiline.cc:1: The 5-argument BASE_FEATURE_PARAM '
            'macro where the C++ identifier matches the string literal is not '
            'allowed. Use the 4-argument version instead.',
            '    error_6arg_enum.cc:1: The 6-argument BASE_FEATURE_ENUM_PARAM '
            'macro where the C++ identifier matches the string literal is not '
            'allowed. Use the 5-argument version instead.',
        ]

        self.maxDiff = None
        self.assertEqual(len(expected_errors), len(errors))
        self.assertCountEqual(expected_errors, errors)

        self.assertEqual('warning', results[1].type)
        self.assertEqual(
            'BASE_FEATURE_PARAM()/BASE_FEATURE_ENUM_PARAM() macro naming:',
            results[1].message,
        )
        warnings = results[1].items

        expected_warnings = [
            '    warning_5arg_param_mismatch.cc:1: The 5-argument '
            'BASE_FEATURE_PARAM macro with a string literal name is '
            'discouraged. Prefer using an identical spelling for the param '
            'constant and the string literal identifying it, and using the '
            '4-argument version instead.',
            '    warning_5arg_multiline_mismatch.cc:1: The 5-argument '
            'BASE_FEATURE_PARAM macro with a string literal name is '
            'discouraged. Prefer using an identical spelling for the param '
            'constant and the string literal identifying it, and using the '
            '4-argument version instead.',
            '    warning_6arg_enum.cc:1: The 6-argument '
            'BASE_FEATURE_ENUM_PARAM macro with a string literal name is '
            'discouraged. Prefer using an identical spelling for the param '
            'constant and the string literal identifying it, and using the '
            '5-argument version instead.',
            '    warning_no_k.cc:1: Feature param identifier "MyParam" should '
            'start with "k" followed by an uppercase letter.',
            '    warning_lowercase.cc:1: Feature param identifier "kmyParam" '
            'should start with "k" followed by an uppercase letter.',
            '    warning_enum_no_k.cc:1: Feature param identifier '
            '"MyEnumParam" should start with "k" followed by an uppercase '
            'letter.',
        ]

        self.assertEqual(len(expected_warnings), len(warnings))
        self.assertCountEqual(expected_warnings, warnings)

    def testNoBaseFeatureParamInContents(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'valid_no_param.cc', ['int x = 42;', 'void helper() {}']
            ),
        ]
        results = PRESUBMIT.CheckBaseFeatureParamMacro(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testEnumParamErrorAndWarning(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'error_6arg_enum.cc',
                [
                    'BASE_FEATURE_ENUM_PARAM(MyEnum, kMyEnumParam, &kMyFeature,',
                    '    "MyEnumParam", MyEnum::kFirst, &kOptions);',
                ],
            ),
            MockAffectedFile(
                'warning_6arg_enum.cc',
                [
                    'BASE_FEATURE_ENUM_PARAM(MyEnum, kMyEnumParam, &kMyFeature,',
                    '    "my_enum_param", MyEnum::kFirst, &kOptions);',
                ],
            ),
        ]
        results = PRESUBMIT.CheckBaseFeatureParamMacro(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(2, len(results))
        self.assertEqual('error', results[0].type)
        self.assertIn(
            'The 6-argument BASE_FEATURE_ENUM_PARAM macro where the C++ '
            'identifier matches the string literal is not allowed.',
            results[0].items[0],
        )
        self.assertEqual('warning', results[1].type)
        self.assertIn(
            'The 6-argument BASE_FEATURE_ENUM_PARAM macro with a string '
            'literal name is discouraged.',
            results[1].items[0],
        )


class CheckNoMojomDataViewIncludesTest(unittest.TestCase):
    def testPositive(self):
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('foo.cc', ['#include "foo.mojom-data-view.h"']),
        ]
        results = PRESUBMIT.CheckNoMojomDataViewIncludes(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual(
            'Do not #include <...>.mojom-data-view.h; #include <...>.mojom-shared.h instead.',
            results[0].message,
        )

    def testNegative(self):
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile('foo.cc', ['#include "foo.mojom-shared.h"']),
        ]
        results = PRESUBMIT.CheckNoMojomDataViewIncludes(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testTraitsExcluded(self):
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'foo_traits.cc', ['#include "foo.mojom-data-view.h"']
            ),
        ]
        results = PRESUBMIT.CheckNoMojomDataViewIncludes(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testSpecificFileExcluded(self):
        input_api = MockInputApi()
        input_api.files = [
            MockAffectedFile(
                'services/network/url_loader.cc',
                ['#include "foo.mojom-data-view.h"'],
            ),
        ]
        results = PRESUBMIT.CheckNoMojomDataViewIncludes(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class TestFileNamesTest(unittest.TestCase):
    def testInvalidTestNames(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('path/to/foo_unittests.cc', []),
            MockFile('path/to/bar_browsertests.cc', []),
            MockFile('path/to/baz_unittest.cc', []),
            MockFile('path/to/qux_browsertest.cc', []),
            MockFile('third_party/blink/renderer/core/foo_unittests.cc', []),
        ]
        results = PRESUBMIT.CheckTestFileNamesOnUpload(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual(3, len(results[0].items))
        self.assertIn(
            'path/to/foo_unittests.cc (should be path/to/foo_unittest.cc)',
            results[0].items,
        )
        self.assertIn(
            'path/to/bar_browsertests.cc (should be path/to/bar_browsertest.cc)',
            results[0].items,
        )
        self.assertIn(
            'third_party/blink/renderer/core/foo_unittests.cc (should be third_party/blink/renderer/core/foo_unittest.cc)',
            results[0].items,
        )

    def testNoInvalidTestNames(self):
        input_api = MockInputApi()
        input_api.files = [
            MockFile('path/to/baz_unittest.cc', []),
            MockFile('path/to/qux_browsertest.cc', []),
            MockFile('path/to/run_all_unittests.cc', []),
            MockFile('third_party/foo/bar_unittests.cc', []),
        ]
        results = PRESUBMIT.CheckTestFileNamesOnUpload(
            input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class CheckNoMainLayoutSwitcherTest(unittest.TestCase):
    def testPositive(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('some/other/File.java', ['something']),
        ]
        results = PRESUBMIT.CheckNoMainLayoutSwitcher(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testNoDiffs(self):
        mock_input_api = MockInputApi()
        mock_input_api.no_diffs = True
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/android/java/src/org/chromium/chrome/browser/app/MainLayoutSwitcher.java',
                ['something'],
            ),
        ]
        results = PRESUBMIT.CheckNoMainLayoutSwitcher(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testNegative(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/android/java/src/org/chromium/chrome/browser/app/MainLayoutSwitcher.java',
                ['something'],
            ),
        ]
        results = PRESUBMIT.CheckNoMainLayoutSwitcher(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)

    def testNegativeWithWindowsPath(self):
        # Simulate Windows path with backslashes
        windows_path = 'chrome\\android\\java\\src\\org\\chromium\\chrome\\browser\\app\\MainLayoutSwitcher.java'

        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(windows_path, ['something']),
        ]
        results = PRESUBMIT.CheckNoMainLayoutSwitcher(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)

    def testBypassTagTrue(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/android/java/src/org/chromium/chrome/browser/app/MainLayoutSwitcher.java',
                ['something'],
            ),
        ]
        mock_input_api.change.footers = {
            'Allow-Mainlayoutswitcher-Changes': ['true']
        }
        results = PRESUBMIT.CheckNoMainLayoutSwitcher(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testBypassTagFalse(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/android/java/src/org/chromium/chrome/browser/app/MainLayoutSwitcher.java',
                ['something'],
            ),
        ]
        mock_input_api.change.footers = {
            'Allow-Mainlayoutswitcher-Changes': ['false']
        }
        results = PRESUBMIT.CheckNoMainLayoutSwitcher(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))

    def testDelete(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/android/java/src/org/chromium/chrome/browser/app/MainLayoutSwitcher.java',
                ['something'],
                action='D',
            ),
        ]
        results = PRESUBMIT.CheckNoMainLayoutSwitcher(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))


class CheckNoDirectRefToAndroidSidePanelCachedFlagTest(unittest.TestCase):
    def testPositive(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'some/other/File.java',
                ['ChromeFeatures.EnableAndroidSidePanel.isEnabled()'],
            ),
        ]
        results = PRESUBMIT.CheckNoDirectRefToAndroidSidePanelCachedFlag(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))

    def testAllowedFiles(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'chrome/browser/ui/side_panel/android/java/src/org/chromium/chrome/browser/ui/side_panel/AndroidSidePanelEnabledFn.java',
                ['ChromeFeatures.EnableAndroidSidePanel.isEnabled()'],
            ),
            MockAffectedFile(
                (
                    'chrome/browser/ui/side_panel/android/java/src/org/chromium/'
                    'chrome/browser/ui/side_panel/AndroidSidePanelEnabledFn.kt'
                ),
                ['ChromeFeatures.EnableAndroidSidePanel.isEnabled()'],
            ),
            MockAffectedFile(
                'PRESUBMIT.py', ['ChromeFeatures.EnableAndroidSidePanel']
            ),
            MockAffectedFile(
                'PRESUBMIT_test.py', ['ChromeFeatures.EnableAndroidSidePanel']
            ),
        ]
        results = PRESUBMIT.CheckNoDirectRefToAndroidSidePanelCachedFlag(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testSimilarFeatureFlag(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'some/other/File.java',
                ['ChromeFeatures.EnableAndroidSidePanelDevFeature.isEnabled()'],
            ),
        ]
        results = PRESUBMIT.CheckNoDirectRefToAndroidSidePanelCachedFlag(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testNegative(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile('some/other/File.java', ['other code']),
        ]
        results = PRESUBMIT.CheckNoDirectRefToAndroidSidePanelCachedFlag(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testBypassTagTrue(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'some/other/File.java',
                ['ChromeFeatures.EnableAndroidSidePanel'],
            ),
        ]
        mock_input_api.change.footers = {
            'No-Direct-Ref-To-Android-Side-Panel-Cached-Flag-False-Alarm': [
                'true'
            ]
        }
        results = PRESUBMIT.CheckNoDirectRefToAndroidSidePanelCachedFlag(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testBypassTagFalse(self):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockAffectedFile(
                'some/other/File.java',
                ['ChromeFeatures.EnableAndroidSidePanel'],
            ),
        ]
        mock_input_api.change.footers = {
            'No-Direct-Ref-To-Android-Side-Panel-Cached-Flag-False-Alarm': [
                'false'
            ]
        }
        results = PRESUBMIT.CheckNoDirectRefToAndroidSidePanelCachedFlag(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))

    def testKotlinFile(self):
        mock_output_api = MockOutputApi()
        mock_input_api = MockInputApi()
        mock_file = MockFile(
            'chrome/android/java/src/org/chromium/Panel.kt',
            ['ChromeFeatures.EnableAndroidSidePanel.isEnabled()'],
        )
        mock_input_api.files = [mock_file]
        res = PRESUBMIT.CheckNoDirectRefToAndroidSidePanelCachedFlag(
            mock_input_api, mock_output_api
        )
        self.assertEqual(len(res), 1)
        self.assertIn('ChromeFeatures.EnableAndroidSidePanel', res[0].message)


class CheckUnwantedDependenciesTest(unittest.TestCase):
    def testNoAddedIncludesOrImports(self):
        """Files modified without adding #include or import statements should
        return immediately.
        """
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('some/path/foo.cc', ['int x = 42;', 'void bar() {}']),
            MockFile(
                'some/path/foo.proto', ['syntax = "proto3";', 'message Foo {}']
            ),
            MockFile(
                'some/path/Foo.java',
                ['public class Foo {', '  void bar() {}', '}'],
            ),
        ]
        with mock.patch.object(checkdeps, 'DepsChecker') as mock_checker:
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            mock_checker.assert_not_called()
            self.assertEqual(0, len(results))

    def testJavaFileNoImportsSkipsCheckdeps(self):
        """Java files modified without adding import statements should not
        invoke checkdeps.
        """
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'android_webview/glue/java/src/com/android/webview/chromium/'
                'WebViewChromiumFactoryProvider.java',
                [
                    '// Modified Java code without import statements',
                    'class FactoryProvider {}',
                ],
            ),
        ]
        with mock.patch.object(checkdeps, 'DepsChecker') as mock_checker:
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            mock_checker.assert_not_called()
            self.assertEqual(0, len(results))

    def testNonRelevantFiles(self):
        """Non C++/Proto/Java files should exit early."""
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile('some/path/script.py', ['import os']),
            MockFile('docs/README.md', ['# Documentation']),
        ]
        with mock.patch.object(checkdeps, 'DepsChecker') as mock_checker:
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            mock_checker.assert_not_called()
            self.assertEqual(0, len(results))

    def testDisallowedCppInclude(self):
        """Adding a disallowed #include statement should still trigger a
        presubmit error.
        """
        mock_input_api = MockInputApi()
        mock_input_api.is_committing = True
        mock_input_api.files = [
            MockFile('base/foo.cc', ['#include "chrome/browser/foo.h"']),
        ]
        results = PRESUBMIT.CheckUnwantedDependencies(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)

    def testIndentedCppInclude(self):
        """Indented or spaced preprocessor directives should still be
        detected.
        """
        mock_input_api = MockInputApi()
        mock_input_api.is_committing = True
        mock_input_api.files = [
            MockFile(
                'base/foo.cc',
                [
                    '   #include "chrome/browser/foo.h"',
                    '   #  include "chrome/browser/bar.h"',
                ],
            ),
        ]
        results = PRESUBMIT.CheckUnwantedDependencies(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)

    def testAllowedCppInclude(self):
        """Adding an allowed #include statement should pass cleanly."""
        mock_input_api = MockInputApi()
        mock_input_api.is_committing = True
        mock_input_api.files = [
            MockFile('base/foo.cc', ['#include "base/memory/raw_ptr.h"']),
        ]
        results = PRESUBMIT.CheckUnwantedDependencies(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(0, len(results))

    def testAllowedJavaImport(self):
        """Adding a standard Java import statement should pass cleanly
        through checkdeps.
        """
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'base/android/java/src/org/chromium/base/Foo.java',
                ['import java.util.List;'],
            ),
        ]
        with mock.patch.object(
            checkdeps.DepsChecker, 'CheckAddedJavaImports', return_value=[]
        ) as mock_check:
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            mock_check.assert_called_once_with(
                [
                    [
                        mock_input_api.files[0].AbsoluteLocalPath(),
                        mock_input_api.files[0].NewContents(),
                    ]
                ],
                PRESUBMIT._JAVA_MULTIPLE_DEFINITION_EXCLUDED_PATHS,
            )
            self.assertEqual(0, len(results))

    def testProtoImportQuotes(self):
        """Proto import statements with single quotes should be recognized
        and passed to checkdeps.
        """
        mock_input_api = MockInputApi()
        mock_input_api.is_committing = True
        mock_input_api.files = [
            MockFile(
                'base/foo.proto',
                ['import \'chrome/browser/sync_entity.proto\';'],
            ),
        ]
        disallow_rule = [
            (
                'base/foo.proto',
                Rule.DISALLOW,
                'Illegal include: chrome/browser/sync_entity.proto',
            )
        ]
        with mock.patch.object(
            checkdeps.DepsChecker,
            'CheckAddedProtoImports',
            return_value=disallow_rule,
        ) as mock_check:
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            mock_check.assert_called_once()
            self.assertEqual(1, len(results))
            self.assertEqual('error', results[0].type)

    def testIncludeNext(self):
        """#include_next directives should be recognized as candidate
        includes and passed to checkdeps.
        """
        mock_input_api = MockInputApi()
        mock_input_api.is_committing = True
        mock_input_api.files = [
            MockFile('base/foo.cc', ['#include_next "chrome/browser/foo.h"']),
        ]
        disallow_rule = [
            (
                'base/foo.cc',
                Rule.DISALLOW,
                'Illegal include: chrome/browser/foo.h',
            )
        ]
        with mock.patch.object(
            checkdeps.DepsChecker,
            'CheckAddedCppIncludes',
            return_value=disallow_rule,
        ) as mock_check:
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            mock_check.assert_called_once()
            self.assertEqual(1, len(results))
            self.assertEqual('error', results[0].type)

    def testProtoImportPublicWithoutSpace(self):
        """Proto imports without whitespace before quotes (e.g.
        import public"foo.proto") should match.
        """
        mock_input_api = MockInputApi()
        mock_input_api.is_committing = True
        mock_input_api.files = [
            MockFile(
                'base/foo.proto', ['import public"chrome/browser/foo.proto";']
            ),
        ]
        disallow_rule = [
            (
                'base/foo.proto',
                Rule.DISALLOW,
                'Illegal include: chrome/browser/foo.proto',
            )
        ]
        with mock.patch.object(
            checkdeps.DepsChecker,
            'CheckAddedProtoImports',
            return_value=disallow_rule,
        ) as mock_check:
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            mock_check.assert_called_once()
            self.assertEqual(1, len(results))
            self.assertEqual('error', results[0].type)

    def testProtoImportWithoutSpace(self):
        """Proto imports without whitespace directly after import (e.g.
        import"foo.proto") should match.
        """
        mock_input_api = MockInputApi()
        mock_input_api.is_committing = True
        mock_input_api.files = [
            MockFile('base/foo.proto', ['import"chrome/browser/foo.proto";']),
        ]
        disallow_rule = [
            (
                'base/foo.proto',
                Rule.DISALLOW,
                'Illegal include: chrome/browser/foo.proto',
            )
        ]
        with mock.patch.object(
            checkdeps.DepsChecker,
            'CheckAddedProtoImports',
            return_value=disallow_rule,
        ) as mock_check:
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            mock_check.assert_called_once()
            self.assertEqual(1, len(results))
            self.assertEqual('error', results[0].type)

    def testDisallowedProtoImport(self):
        """Adding a disallowed proto import statement should trigger a
        presubmit error.
        """
        mock_input_api = MockInputApi()
        mock_input_api.is_committing = True
        mock_input_api.files = [
            MockFile('base/foo.proto', ['import "chrome/browser/foo.proto";']),
        ]
        results = PRESUBMIT.CheckUnwantedDependencies(
            mock_input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)

    def testDisallowedJavaImport(self):
        """Adding a disallowed Java import statement should trigger a
        presubmit error.
        """
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'android_webview/glue/java/src/com/android/webview/chromium/'
                'WebViewChromiumFactoryProvider.java',
                ['import org.chromium.content.app.ContentMain;'],
            ),
        ]
        disallow_rule = [
            (
                'android_webview/glue/java/src/com/android/webview/chromium/'
                'WebViewChromiumFactoryProvider.java',
                Rule.DISALLOW,
                'Illegal import: org.chromium.content.app.ContentMain',
            )
        ]
        with mock.patch.object(
            checkdeps.DepsChecker,
            'CheckAddedJavaImports',
            return_value=disallow_rule,
        ) as mock_check:
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            mock_check.assert_called_once_with(
                [
                    [
                        mock_input_api.files[0].AbsoluteLocalPath(),
                        mock_input_api.files[0].NewContents(),
                    ]
                ],
                PRESUBMIT._JAVA_MULTIPLE_DEFINITION_EXCLUDED_PATHS,
            )
            self.assertEqual(1, len(results))
            self.assertEqual('error', results[0].type)

    def testJavaImportWithDollar(self):
        """Java imports referencing identifiers with $ should be recognized
        and passed to checkdeps.
        """
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            MockFile(
                'base/android/java/src/org/chromium/base/Foo.java',
                [
                    'import org.chromium.chrome.browser.Foo$Bar;',
                    'import $Inner;',
                ],
            ),
        ]
        disallow_rule = [
            (
                'base/android/java/src/org/chromium/base/Foo.java',
                Rule.DISALLOW,
                'Illegal import: org.chromium.chrome.browser.Foo$Bar',
            )
        ]
        with mock.patch.object(
            checkdeps.DepsChecker,
            'CheckAddedJavaImports',
            return_value=disallow_rule,
        ) as mock_check:
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            mock_check.assert_called_once_with(
                [
                    [
                        mock_input_api.files[0].AbsoluteLocalPath(),
                        mock_input_api.files[0].NewContents(),
                    ]
                ],
                PRESUBMIT._JAVA_MULTIPLE_DEFINITION_EXCLUDED_PATHS,
            )
            self.assertEqual(1, len(results))
            self.assertEqual('error', results[0].type)

    def testJavaImportEndToEnd(self):
        """End-to-end test verifying CheckUnwantedDependencies with real
        DepsChecker on Java files using an isolated directory.
        """
        git_cmd = 'git.bat' if os.name == 'nt' else 'git'
        with tempfile.TemporaryDirectory() as temp_dir:
            subprocess.run([git_cmd, 'init', '-q', temp_dir], check=True)

            with open(os.path.join(temp_dir, 'DEPS'), 'w') as f:
                f.write('include_rules = ["-bad", "+good"]\n')

            bad_dir = os.path.join(temp_dir, 'bad')
            os.mkdir(bad_dir)
            with open(os.path.join(bad_dir, 'Bad.java'), 'w') as f:
                f.write('package bad;\npublic class Bad {}\n')

            good_dir = os.path.join(temp_dir, 'good')
            os.mkdir(good_dir)
            with open(os.path.join(good_dir, 'Good.java'), 'w') as f:
                f.write('package good;\npublic class Good {}\n')

            subprocess.run([git_cmd, '-C', temp_dir, 'add', '.'], check=True)

            # Place consumers in a separate package ('client') so that
            # checkdeps' implicit same-directory allow rule (+good) does not
            # match good.Good, ensuring DEPS rules ("+good", "-bad") are truly
            # evaluated.
            client_dir = os.path.join(temp_dir, 'client')
            os.mkdir(client_dir)

            # Allowed import passes cleanly end-to-end via "+good" in DEPS.
            mock_input_api = MockInputApi()
            mock_input_api.PresubmitLocalPath = lambda: temp_dir
            mock_input_api.files = [
                MockAffectedFile(
                    os.path.join('client', 'ConsumerAllowed.java'),
                    ['package client;', 'import good.Good;'],
                    local_root=temp_dir,
                ),
            ]
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            self.assertEqual(0, len(results))

            # Disallowed import triggers error end-to-end via "-bad" in DEPS.
            mock_input_api = MockInputApi()
            mock_input_api.PresubmitLocalPath = lambda: temp_dir
            mock_input_api.files = [
                MockAffectedFile(
                    os.path.join('client', 'ConsumerDisallowed.java'),
                    ['package client;', 'import bad.Bad;'],
                    local_root=temp_dir,
                ),
            ]
            results = PRESUBMIT.CheckUnwantedDependencies(
                mock_input_api, MockOutputApi()
            )
            self.assertEqual(1, len(results))
            self.assertEqual('error', results[0].type)

    def testFullCheckdepsUploadSkipsDuplicateCppAndProtoErrors(self):
        """When full checkdeps runs on upload (Linux by default, or
        Windows/macOS opted in via PRESUBMIT_SKIP_FULL_CHECKDEPS=0), C++/Proto
        DISALLOW errors are delegated to CheckFullCheckdepsOnUpload, while
        TEMP_ALLOW warnings and Java errors are still reported here.
        """
        cases = (
            ('linux', {}),
            ('win32', {'PRESUBMIT_SKIP_FULL_CHECKDEPS': '0'}),
            ('darwin', {'PRESUBMIT_SKIP_FULL_CHECKDEPS': '0'}),
        )
        cpp_violations = [
            ('base/foo.cc', Rule.DISALLOW, 'Illegal include: chrome/browser'),
            ('base/foo.cc', Rule.TEMP_ALLOW, 'Temp allow: temp/bar.h'),
        ]
        proto_violations = [
            ('base/foo.proto', Rule.DISALLOW, 'Illegal import: chrome/browser'),
            ('base/foo.proto', Rule.TEMP_ALLOW, 'Temp allow: temp/bar.proto'),
        ]
        java_violations = [
            ('base/Foo.java', Rule.DISALLOW, 'Illegal import: bad.Bad'),
        ]
        for platform, environ in cases:
            mock_input_api = MockInputApi()
            mock_input_api.platform = platform
            mock_input_api.is_committing = False
            mock_input_api.cpu_count = 8
            mock_input_api.environ = dict(environ)
            mock_input_api.files = [
                MockFile(
                    'base/foo.cc',
                    [
                        '#include "chrome/browser/foo.h"',
                        '#include "temp/bar.h"',
                    ],
                ),
                MockFile(
                    'base/foo.proto',
                    [
                        'import "chrome/browser/foo.proto";',
                        'import "temp/bar.proto";',
                    ],
                ),
                MockFile('base/Foo.java', ['import bad.Bad;']),
            ]
            with mock.patch.object(
                checkdeps.DepsChecker,
                'CheckAddedCppIncludes',
                return_value=cpp_violations,
            ):
                with mock.patch.object(
                    checkdeps.DepsChecker,
                    'CheckAddedProtoImports',
                    return_value=proto_violations,
                ):
                    with mock.patch.object(
                        checkdeps.DepsChecker,
                        'CheckAddedJavaImports',
                        return_value=java_violations,
                    ):
                        results = PRESUBMIT.CheckUnwantedDependencies(
                            mock_input_api, MockOutputApi()
                        )

            errors = [r for r in results if r.type == 'error']
            warnings = [r for r in results if r.type == 'promptOrNotify']
            self.assertEqual(1, len(errors), (platform, environ))
            self.assertEqual(1, len(errors[0].items), (platform, environ))
            self.assertIn(
                os.path.join('base', 'Foo.java'),
                errors[0].items[0],
                (platform, environ),
            )
            self.assertEqual(1, len(warnings), (platform, environ))
            self.assertEqual(2, len(warnings[0].items), (platform, environ))

    def testFallbackUploadCasesKeepCppErrors(self):
        """Non-Linux uploads (unless opted in with 0), sub-repository uploads,
        Cog/non-git checkouts, single-CPU hosts, and opted-out Linux uploads do
        not run full checkdeps.py, so CheckUnwantedDependencies still reports
        C++ errors.
        """
        cases = (
            ('win32', False, {}, 8, False, True),
            (
                'win32',
                False,
                {'PRESUBMIT_SKIP_FULL_CHECKDEPS': 'false'},
                8,
                False,
                True,
            ),
            ('darwin', False, {}, 8, False, True),
            (
                'darwin',
                False,
                {'PRESUBMIT_SKIP_FULL_CHECKDEPS': 'false'},
                8,
                False,
                True,
            ),
            ('linux', True, {}, 8, False, True),
            (
                'linux',
                False,
                {'PRESUBMIT_SKIP_FULL_CHECKDEPS': '1'},
                8,
                False,
                True,
            ),
            ('linux', False, {}, 1, False, True),
            ('linux', False, {}, 8, True, True),
            ('linux', False, {}, 8, False, False),
        )
        for platform, subrepo, environ, cpu_count, is_cog, has_git in cases:
            mock_input_api = MockInputApi()
            mock_input_api.platform = platform
            mock_input_api.is_committing = False
            mock_input_api.environ = environ
            mock_input_api.cpu_count = cpu_count
            if subrepo:
                mock_input_api.change.RepositoryRoot = lambda: os.path.join(
                    mock_input_api.PresubmitLocalPath(), 'clank'
                )
            elif is_cog:
                cog_root = '/google/cog/cloud/user/ws/src'
                mock_input_api.PresubmitLocalPath = lambda: cog_root
                mock_input_api.change.RepositoryRoot = lambda: cog_root
                mock_input_api.os_path.exists = lambda _: True
            elif not has_git:
                orig_exists = mock_input_api.os_path.exists
                mock_input_api.os_path.exists = lambda p, _orig=orig_exists: (
                    False if os.path.basename(p) == '.git' else _orig(p)
                )
            mock_input_api.files = [
                MockFile('base/foo.cc', ['#include "chrome/browser/foo.h"']),
            ]
            # For the fake Cog path, mock DepsChecker so we don't try to read
            # DEPS under /google/cog/cloud.
            if is_cog:
                disallow_rule = [
                    (
                        os.path.join(
                            '/google/cog/cloud/user/ws/src', 'base', 'foo.cc'
                        ),
                        Rule.DISALLOW,
                        'Illegal include: chrome/browser/foo.h',
                    )
                ]
                with mock.patch.object(checkdeps, 'DepsChecker') as mock_cls:
                    mock_cls.return_value.CheckAddedCppIncludes.return_value = (
                        disallow_rule
                    )
                    results = PRESUBMIT.CheckUnwantedDependencies(
                        mock_input_api, MockOutputApi()
                    )
            else:
                results = PRESUBMIT.CheckUnwantedDependencies(
                    mock_input_api, MockOutputApi()
                )
            case = (platform, subrepo, environ, cpu_count, is_cog, has_git)
            self.assertEqual(1, len(results), case)
            self.assertEqual('error', results[0].type, case)


class CheckFullCheckdepsOnUploadTest(unittest.TestCase):
    def _MakeInputApi(
        self,
        files,
        platform='linux',
        is_committing=False,
        subrepo=False,
        environ=None,
        cpu_count=8,
        is_cog=False,
        has_git=True,
    ):
        mock_input_api = MockInputApi()
        mock_input_api.platform = platform
        mock_input_api.is_committing = is_committing
        mock_input_api.cpu_count = cpu_count
        if environ:
            mock_input_api.environ = dict(environ)
        if subrepo:
            mock_input_api.change.RepositoryRoot = lambda: os.path.join(
                mock_input_api.PresubmitLocalPath(), 'clank'
            )
        if is_cog:
            cog_root = '/google/cog/cloud/user/ws/src'
            mock_input_api.PresubmitLocalPath = lambda: cog_root
            mock_input_api.change.RepositoryRoot = lambda: cog_root
            mock_input_api.os_path.exists = lambda _: True
        elif not has_git:
            mock_input_api.os_path.exists = lambda _: False
        mock_input_api.files = files
        return mock_input_api

    def testTriggerConditions(self):
        should_run = [
            ('edited DEPS', self._MakeInputApi([MockFile('ash/DEPS', [])])),
            ('root DEPS', self._MakeInputApi([MockFile('DEPS', [])])),
            (
                'deleted DEPS',
                self._MakeInputApi([MockFile('ash/DEPS', [], action='D')]),
            ),
            (
                'C++ without includes',
                self._MakeInputApi([MockFile('base/foo.cc', ['int x = 1;'])]),
            ),
            (
                'header file',
                self._MakeInputApi([MockFile('base/foo.h', ['int x;'])]),
            ),
            (
                'proto without imports',
                self._MakeInputApi(
                    [MockFile('base/foo.proto', ['message M {}'])]
                ),
            ),
            (
                'opt-out env set to 0',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': '0'},
                ),
            ),
            (
                'opt-out env set to false',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': 'false'},
                ),
            ),
            (
                'Windows upload opted in with 0',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    platform='win32',
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': '0'},
                ),
            ),
            (
                'macOS upload opted in with 0',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    platform='darwin',
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': '0'},
                ),
            ),
        ]
        for label, mock_input_api in should_run:
            with mock.patch.object(
                mock_input_api, 'RunTests', return_value=[]
            ) as mock_run:
                PRESUBMIT.CheckFullCheckdepsOnUpload(
                    mock_input_api, MockOutputApi()
                )
                mock_run.assert_called_once()
                cmds = mock_run.call_args[0][0]
                self.assertEqual(1, len(cmds), label)
                self.assertEqual('checkdeps', cmds[0].name, label)
                root = mock_input_api.PresubmitLocalPath()
                self.assertEqual(
                    [
                        mock_input_api.python3_executable,
                        os.path.join(
                            root, 'buildtools', 'checkdeps', 'checkdeps.py'
                        ),
                        '--root',
                        root,
                    ],
                    cmds[0].cmd,
                    label,
                )

        should_skip = [
            (
                'committing on Linux',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])], is_committing=True
                ),
            ),
            (
                'opted out with 1',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': '1'},
                ),
            ),
            (
                'opted out with true',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': 'true'},
                ),
            ),
            (
                'Windows upload',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])], platform='win32'
                ),
            ),
            (
                'Windows upload with empty env',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    platform='win32',
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': ''},
                ),
            ),
            (
                'Windows upload with false',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    platform='win32',
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': 'false'},
                ),
            ),
            (
                'Windows commit even with 0',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    platform='win32',
                    is_committing=True,
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': '0'},
                ),
            ),
            (
                'Windows single-CPU even with 0',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    platform='win32',
                    cpu_count=1,
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': '0'},
                ),
            ),
            (
                'macOS upload',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])], platform='darwin'
                ),
            ),
            (
                'macOS upload with false',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    platform='darwin',
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': 'false'},
                ),
            ),
            (
                'macOS commit even with 0',
                self._MakeInputApi(
                    [MockFile('ash/DEPS', [])],
                    platform='darwin',
                    is_committing=True,
                    environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': '0'},
                ),
            ),
            (
                'sub-repository upload',
                self._MakeInputApi([MockFile('ash/DEPS', [])], subrepo=True),
            ),
            (
                'single-CPU host',
                self._MakeInputApi([MockFile('ash/DEPS', [])], cpu_count=1),
            ),
            (
                'Cog workspace',
                self._MakeInputApi([MockFile('ash/DEPS', [])], is_cog=True),
            ),
            (
                'non-git checkout',
                self._MakeInputApi([MockFile('ash/DEPS', [])], has_git=False),
            ),
            (
                'non-relevant files',
                self._MakeInputApi(
                    [
                        MockFile('foo.py', ['import os']),
                        MockFile('README.md', ['hi']),
                        MockFile('Foo.java', ['import a.B;']),
                    ]
                ),
            ),
            (
                'deleted C++ and proto only',
                self._MakeInputApi(
                    [
                        MockFile('base/foo.cc', [], action='D'),
                        MockFile('base/foo.proto', [], action='D'),
                    ]
                ),
            ),
        ]
        for label, mock_input_api in should_skip:
            with mock.patch.object(mock_input_api, 'RunTests') as mock_run:
                results = PRESUBMIT.CheckFullCheckdepsOnUpload(
                    mock_input_api, MockOutputApi()
                )
                mock_run.assert_not_called()
                self.assertEqual([], results, label)

    def testEndToEnd(self):
        """Verifies CheckFullCheckdepsOnUpload runs checkdeps.py against an
        isolated git repository and catches DEPS edits, deletions, and syntax
        errors.
        """
        git_cmd = 'git.bat' if os.name == 'nt' else 'git'
        with tempfile.TemporaryDirectory() as temp_dir:
            subprocess.run([git_cmd, 'init', '-q', temp_dir], check=True)
            with open(os.path.join(temp_dir, 'DEPS'), 'w') as f:
                f.write('include_rules = ["-disallowed", "+allowed"]\n')
            os.makedirs(os.path.join(temp_dir, 'sub'))
            with open(os.path.join(temp_dir, 'sub', 'a.cc'), 'w') as f:
                f.write('#include "allowed/x.h"\n')
            subprocess.run([git_cmd, '-C', temp_dir, 'add', '.'], check=True)

            # Copy checkdeps scripts untracked so CheckFullCheckdepsOnUpload
            # invokes checkdeps.py from PresubmitLocalPath() without scanning
            # them.
            dst_checkdeps = os.path.join(temp_dir, 'buildtools', 'checkdeps')
            os.makedirs(dst_checkdeps)
            for name in os.listdir(_CHECKDEPS_PATH):
                if name.endswith('.py'):
                    shutil.copy2(
                        os.path.join(_CHECKDEPS_PATH, name),
                        os.path.join(dst_checkdeps, name),
                    )

            def RunOnFiles(files, platform='linux', environ=None):
                mock_input_api = MockInputApi()
                mock_input_api.platform = platform
                mock_input_api.is_committing = False
                mock_input_api.cpu_count = 8
                if environ:
                    mock_input_api.environ = dict(environ)
                mock_input_api.PresubmitLocalPath = lambda: temp_dir
                mock_input_api.change.RepositoryRoot = lambda: temp_dir
                mock_input_api.files = files
                return PRESUBMIT.CheckFullCheckdepsOnUpload(
                    mock_input_api, MockOutputApi()
                )

            # Clean tree passes quietly without emitting a notification.
            self.assertEqual(
                [],
                RunOnFiles([MockAffectedFile('DEPS', [], local_root=temp_dir)]),
            )

            # Tightening DEPS without touching sub/a.cc fails and explains the
            # default and opt-out.
            with open(os.path.join(temp_dir, 'DEPS'), 'w') as f:
                f.write('include_rules = ["-disallowed", "-allowed"]\n')
            results = RunOnFiles(
                [MockAffectedFile('DEPS', [], local_root=temp_dir)]
            )
            self.assertEqual(1, len(results))
            self.assertEqual('error', results[0].type)
            self.assertIn(
                'runs by default on Linux uploads', results[0].message
            )
            self.assertIn('PRESUBMIT_SKIP_FULL_CHECKDEPS=1', results[0].message)
            self.assertIn('allowed/x.h', results[0].long_text)

            # Opted-in non-Linux uploads explain how to disable via unsetting.
            results = RunOnFiles(
                [MockAffectedFile('DEPS', [], local_root=temp_dir)],
                platform='win32',
                environ={'PRESUBMIT_SKIP_FULL_CHECKDEPS': '0'},
            )
            self.assertEqual(1, len(results))
            self.assertEqual('error', results[0].type)
            self.assertIn('PRESUBMIT_SKIP_FULL_CHECKDEPS=0', results[0].message)
            self.assertIn('unset it', results[0].message)
            self.assertIn('allowed/x.h', results[0].long_text)

            # Adding sub/DEPS to allow it passes; deleting sub/DEPS fails.
            sub_deps = os.path.join(temp_dir, 'sub', 'DEPS')
            with open(sub_deps, 'w') as f:
                f.write('include_rules = ["+allowed"]\n')
            subprocess.run(
                [git_cmd, '-C', temp_dir, 'add', 'sub/DEPS'], check=True
            )
            self.assertEqual(
                [],
                RunOnFiles(
                    [MockAffectedFile('sub/DEPS', [], local_root=temp_dir)]
                ),
            )

            os.remove(sub_deps)
            results = RunOnFiles(
                [
                    MockAffectedFile(
                        'sub/DEPS', [], action='D', local_root=temp_dir
                    )
                ]
            )
            self.assertEqual(1, len(results))
            self.assertEqual('error', results[0].type)
            self.assertIn('allowed/x.h', results[0].long_text)

            # Syntax error in DEPS fails cleanly.
            with open(os.path.join(temp_dir, 'DEPS'), 'w') as f:
                f.write('include_rules = [\n')
            results = RunOnFiles(
                [MockAffectedFile('DEPS', [], local_root=temp_dir)]
            )
            self.assertEqual(1, len(results))
            self.assertEqual('error', results[0].type)
            self.assertIn('Error:', results[0].long_text)


class ExtensionFastPathsTest(unittest.TestCase):
    def _make_input(self, *files):
        mock_input_api = MockInputApi()
        mock_input_api.files = [
            f
            if isinstance(f, (MockFile, MockAffectedFile))
            else MockFile(f, [])
            for f in files
        ]
        return mock_input_api

    def testHasFileHelpers(self):
        inp = self._make_input('assets/logo.png')
        self.assertFalse(PRESUBMIT._HasCPlusPlusFiles(inp))
        self.assertFalse(PRESUBMIT._HasCPlusPlusHeaderFiles(inp))
        self.assertFalse(PRESUBMIT._HasJavaFiles(inp))
        self.assertFalse(PRESUBMIT._HasPythonFiles(inp))
        self.assertFalse(PRESUBMIT._HasGnFiles(inp))
        self.assertFalse(PRESUBMIT._HasMojomFiles(inp))
        self.assertFalse(PRESUBMIT._HasPotentialMacroFiles(inp))

        inp_md = self._make_input('docs/readme.md')
        self.assertFalse(PRESUBMIT._HasCPlusPlusFiles(inp_md))
        self.assertFalse(PRESUBMIT._HasPotentialMacroFiles(inp_md))

        inp_cc = self._make_input('base/foo.cc')
        self.assertTrue(PRESUBMIT._HasCPlusPlusFiles(inp_cc))
        self.assertFalse(PRESUBMIT._HasCPlusPlusHeaderFiles(inp_cc))
        self.assertTrue(PRESUBMIT._HasPotentialMacroFiles(inp_cc))

        inp_h = self._make_input('base/foo.h')
        self.assertTrue(PRESUBMIT._HasCPlusPlusFiles(inp_h))
        self.assertTrue(PRESUBMIT._HasCPlusPlusHeaderFiles(inp_h))

        inp_java = self._make_input('base/Foo.java')
        self.assertTrue(PRESUBMIT._HasJavaFiles(inp_java))

        inp_py = self._make_input('base/script.py')
        self.assertTrue(PRESUBMIT._HasPythonFiles(inp_py))
        self.assertFalse(PRESUBMIT._HasPotentialMacroFiles(inp_py))

        inp_gn = self._make_input('base/BUILD.gn')
        self.assertTrue(PRESUBMIT._HasGnFiles(inp_gn))

        inp_mojom = self._make_input('base/foo.mojom')
        self.assertTrue(PRESUBMIT._HasMojomFiles(inp_mojom))

    def testHasPotentialMacroFilesPositiveAllowlist(self):
        # Code files that can contain macros
        inp_cc = self._make_input('base/foo.cc')
        self.assertTrue(PRESUBMIT._HasPotentialMacroFiles(inp_cc))
        inp_mojom = self._make_input('base/foo.mojom')
        self.assertTrue(PRESUBMIT._HasPotentialMacroFiles(inp_mojom))
        inp_asm = self._make_input('base/crc32c.s')
        self.assertTrue(PRESUBMIT._HasPotentialMacroFiles(inp_asm))
        inp_asm2 = self._make_input('base/crc32c.asm')
        self.assertTrue(PRESUBMIT._HasPotentialMacroFiles(inp_asm2))
        inp_rs = self._make_input('base/lib.rs')
        self.assertTrue(PRESUBMIT._HasPotentialMacroFiles(inp_rs))

        # Non-macro files must NOT trigger macro checks
        inp_gn = self._make_input('base/BUILD.gn')
        self.assertFalse(PRESUBMIT._HasPotentialMacroFiles(inp_gn))
        inp_png = self._make_input('assets/logo.png')
        self.assertFalse(PRESUBMIT._HasPotentialMacroFiles(inp_png))
        inp_json = self._make_input('data/test.json')
        self.assertFalse(PRESUBMIT._HasPotentialMacroFiles(inp_json))
        inp_deps = self._make_input('DEPS')
        self.assertFalse(PRESUBMIT._HasPotentialMacroFiles(inp_deps))
        inp_owners = self._make_input('OWNERS')
        self.assertFalse(PRESUBMIT._HasPotentialMacroFiles(inp_owners))
        inp_md = self._make_input('docs/README.md')
        self.assertFalse(PRESUBMIT._HasPotentialMacroFiles(inp_md))

    def testCppIncludeExtensionHandled(self):
        mock_input_api = self._make_input('base/win/windows_defines.inc')
        self.assertTrue(PRESUBMIT._HasCPlusPlusFiles(mock_input_api))
        self.assertTrue(PRESUBMIT._HasCPlusPlusHeaderFiles(mock_input_api))

    def testHasKotlinFiles(self):
        inp_kt = self._make_input('chrome/android/Panel.kt')
        self.assertTrue(PRESUBMIT._HasKotlinFiles(inp_kt))
        self.assertFalse(PRESUBMIT._HasJavaFiles(inp_kt))

        inp_java = self._make_input('chrome/android/Panel.java')
        self.assertFalse(PRESUBMIT._HasKotlinFiles(inp_java))
        self.assertTrue(PRESUBMIT._HasJavaFiles(inp_java))

    def testDeprecatedOSMacrosInCode(self):
        mock_output_api = MockOutputApi()
        for path in (
            'base/foo.cc',
            'base/test.mojom',
            'base/crc32c.s',
            'base/crc32c.asm',
        ):
            mock_input_api = self._make_input(
                MockFile(path, ['#if defined(OS_WIN)'])
            )
            res = PRESUBMIT.CheckForDeprecatedOSMacros(
                mock_input_api, mock_output_api
            )
            self.assertEqual(len(res), 1, f'Failed for {path}')
            self.assertIn('defined(OS_WIN)', res[0].items[0])

    def testDeprecatedOSMacrosSkipsPython(self):
        mock_output_api = MockOutputApi()
        mock_input_api = self._make_input(
            MockFile('base/script.py', ['# defined(OS_WIN)'])
        )
        res = PRESUBMIT.CheckForDeprecatedOSMacros(
            mock_input_api, mock_output_api
        )
        self.assertEqual(res, [])

        mock_input_api = self._make_input(
            MockFile('base/style.css', ['/* #if defined(OS_WIN) */'])
        )
        res = PRESUBMIT.CheckForDeprecatedOSMacros(
            mock_input_api, mock_output_api
        )
        self.assertEqual(res, [])

    def testCPlusPlusCheckEarlyExitOnJavaFile(self):
        mock_input_api = self._make_input('base/Foo.java')
        mock_output_api = MockOutputApi()
        self.assertEqual(
            PRESUBMIT.CheckNoIOStreamInHeaders(mock_input_api, mock_output_api),
            [],
        )
        self.assertEqual(
            PRESUBMIT.CheckNoUNIT_TESTInSourceFiles(
                mock_input_api, mock_output_api
            ),
            [],
        )
        self.assertEqual(
            PRESUBMIT.CheckNoDISABLETypoInTests(
                mock_input_api, mock_output_api
            ),
            [],
        )
        self.assertEqual(
            PRESUBMIT.CheckForgettingMAYBEInTests(
                mock_input_api, mock_output_api
            ),
            [],
        )

    def testCheckNoStrCatRedefinesGuards(self):
        mock_output_api = MockOutputApi()
        mock_inp_java = self._make_input(
            MockFile('base/Foo.java', ['#include <shlwapi.h>'])
        )
        self.assertEqual(
            PRESUBMIT.CheckNoStrCatRedefines(mock_inp_java, mock_output_api), []
        )

        mock_inp_cc = self._make_input(
            MockFile('base/foo.cc', ['#include <shlwapi.h>'])
        )
        res = PRESUBMIT.CheckNoStrCatRedefines(mock_inp_cc, mock_output_api)
        self.assertEqual(len(res), 1)

    def testCheckForIPCRulesGuards(self):
        mock_output_api = MockOutputApi()
        mock_inp_cc = self._make_input(
            MockFile('base/foo.cc', ['IPC_ENUM_TRAITS(Foo)'])
        )
        self.assertEqual(
            PRESUBMIT.CheckForIPCRules(mock_inp_cc, mock_output_api), []
        )

        mock_inp_h = self._make_input(
            MockFile('base/foo.h', ['IPC_ENUM_TRAITS(Foo)'])
        )
        res = PRESUBMIT.CheckForIPCRules(mock_inp_h, mock_output_api)
        self.assertEqual(len(res), 1)

    def testNewLLVMStyleFuzzersOnUploadGuards(self):
        mock_output_api = MockOutputApi()
        mock_inp_java = self._make_input(
            MockFile('base/Foo.java', ['fuzzer_test("my_fuzzer") {'])
        )
        self.assertEqual(
            PRESUBMIT.CheckNewLLVMStyleFuzzersOnUpload(
                mock_inp_java, mock_output_api
            ),
            [],
        )

        mock_inp_gn = self._make_input(
            MockFile('base/BUILD.gn', ['  fuzzer_test("my_fuzzer") {'])
        )
        res = PRESUBMIT.CheckNewLLVMStyleFuzzersOnUpload(
            mock_inp_gn, mock_output_api
        )
        self.assertEqual(len(res), 1)

        mock_inp_cc = self._make_input(
            MockFile('base/foo.cc', ['LLVMFuzzerTestOneInput'])
        )
        res = PRESUBMIT.CheckNewLLVMStyleFuzzersOnUpload(
            mock_inp_cc, mock_output_api
        )
        self.assertEqual(len(res), 1)

    def testJavaCheckEarlyExitOnCPlusPlusFile(self):
        mock_input_api = self._make_input('base/foo.cc')
        mock_output_api = MockOutputApi()
        self.assertEqual(
            PRESUBMIT.CheckNoProductionCodeUsingTestOnlyFunctionsJava(
                mock_input_api, mock_output_api
            ),
            [],
        )
        self.assertEqual(
            PRESUBMIT.CheckFlakyTestUsage(mock_input_api, mock_output_api), []
        )

    def testRootDotfileGnHandling(self):
        mock_input_api = self._make_input('.gn')
        self.assertTrue(PRESUBMIT._HasGnFiles(mock_input_api))

    def testHccAndInlExtensions(self):
        mock_inp_hcc = self._make_input('base/fuzz.hcc')
        self.assertTrue(PRESUBMIT._HasCPlusPlusFiles(mock_inp_hcc))

        mock_inp_inl = self._make_input('base/inline.inl')
        self.assertTrue(PRESUBMIT._HasCPlusPlusFiles(mock_inp_inl))
        self.assertTrue(PRESUBMIT._HasCPlusPlusHeaderFiles(mock_inp_inl))


class CheckWATCHLISTSTest(unittest.TestCase):
    def _run_check(self, lines):
        mock_input_api = MockInputApi()
        mock_input_api.files = [MockFile('WATCHLISTS', lines)]
        return PRESUBMIT.CheckWATCHLISTS(mock_input_api, MockOutputApi())

    def testValidWatchlists(self):
        lines = [
            '{',
            '  "WATCHLIST_DEFINITIONS": {',
            '    "alpha": {"filepath": "alpha/"},',
            '    "beta": {"filepath": "beta/"},',
            '  },',
            '  "WATCHLISTS": {',
            '    "alpha": ["alice@chromium.org"],',
            '    "beta": ["bob@chromium.org"],',
            '  },',
            '}',
        ]
        self.assertEqual([], self._run_check(lines))

    def testNonStringTopLevelKey(self):
        lines = [
            '{',
            '  123: {},',
            '  "WATCHLISTS": {},',
            '}',
        ]
        results = self._run_check(lines)
        self.assertEqual(1, len(results))
        self.assertIn('WATCHLIST_DEFINITIONS', results[0].message)

    def testNonStringDefinitionKey(self):
        lines = [
            '{',
            '  "WATCHLIST_DEFINITIONS": {',
            '    123: {"filepath": "alpha/"},',
            '  },',
            '  "WATCHLISTS": {',
            '    "alpha": ["alice@chromium.org"],',
            '  },',
            '}',
        ]
        results = self._run_check(lines)
        self.assertEqual(1, len(results))
        self.assertIn('string literal', results[0].message)

    def testInvalidEmailInWatchlist(self):
        lines = [
            '{',
            '  "WATCHLIST_DEFINITIONS": {',
            '    "alpha": {"filepath": "alpha/"},',
            '  },',
            '  "WATCHLISTS": {',
            '    "alpha": ["not-an-email"],',
            '  },',
            '}',
        ]
        results = self._run_check(lines)
        self.assertEqual(1, len(results))
        self.assertIn('valid email', results[0].message)

    def testUnsortedKeys(self):
        lines = [
            '{',
            '  "WATCHLIST_DEFINITIONS": {',
            '    "beta": {"filepath": "beta/"},',
            '    "alpha": {"filepath": "alpha/"},',
            '  },',
            '  "WATCHLISTS": {',
            '    "beta": ["bob@chromium.org"],',
            '    "alpha": ["alice@chromium.org"],',
            '  },',
            '}',
        ]
        results = self._run_check(lines)
        self.assertEqual(1, len(results))
        self.assertIn('not sorted lexicographically', results[0].message)


if __name__ == '__main__':
    unittest.main()
