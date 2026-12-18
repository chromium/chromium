#!/usr/bin/env python
# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.


import os
import sys
import tempfile
import unittest

import PRESUBMIT

sys.path.append(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import PRESUBMIT_test_mocks


class CheckTODOFormatTest(unittest.TestCase):
    """Test the _CheckBugInToDo presubmit check."""

    def testTODOs(self):
        bad_lines = [
            'TODO(ldap): fix this',
            'TODO(ladp): see crbug.com/8675309',
            'TODO(8675309): fix this',
            'TODO(http://crbug.com/8675309): fix this',
            'TODO( crbug.com/8675309): fix this',
            'TODO(crbug/8675309): fix this',
            'TODO(crbug.com): fix this',
            'TODO(inccrbug.com): fix this',
        ]
        deprecated_lines = ['TODO(b/8675309): fix this']
        good_lines = [
            'TODO(crbug.com/8675309): fix this',
            'TODO(crbug.com/8675309): fix this (please)',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        lines = bad_lines + deprecated_lines + good_lines
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile('ios/path/foo_controller.mm', lines),
            PRESUBMIT_test_mocks.MockFile('ios/path/README.md', lines),
            PRESUBMIT_test_mocks.MockFile('ios/PRESUBMIT_test.py', lines),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        results = PRESUBMIT._CheckBugInToDo(mock_input, mock_output)
        # Expect one error result and one warning result.
        self.assertEqual(len(results), 2)
        self.assertEqual('error', results[0].type)
        self.assertEqual('warning', results[1].type)
        self.assertTrue('without bug numbers' in results[0].message)
        self.assertTrue('with a deprecated bug link' in results[1].message)
        self.assertFalse('ios/path/README.md' in results[0].message)
        self.assertFalse('ios/path/README.md' in results[1].message)
        self.assertFalse('ios/PRESUBMIT_test.py' in results[0].message)
        self.assertFalse('ios/PRESUBMIT_test.py' in results[1].message)
        error_lines = results[0].message.split('\n')
        self.assertEqual(len(error_lines), len(bad_lines) + 2)
        warning_lines = results[1].message.split('\n')
        self.assertEqual(len(warning_lines), len(deprecated_lines) + 2)


class CheckNullabilityAnnotationsTest(unittest.TestCase):
    """Test the _CheckNullabilityAnnotations presubmit check."""

    def testNullabilityAnnotations(self):
        bad_lines = [
            '- (nullable NSString*)foo;',
            '- (nonnull NSString*)bar;',
            '@property(nonatomic, strong, _Nullable) UIView* view;',
            'void Foo(NSString* _Nonnull arg);',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo_controller.h', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/web_view/public/cwv_foo.h', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/third_party/bar/bar.h', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile('ios/path/README.md', bad_lines),
            PRESUBMIT_test_mocks.MockFile('ios/PRESUBMIT_test.py', bad_lines),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        results = PRESUBMIT._CheckNullabilityAnnotations(
            mock_input, mock_output
        )
        self.assertEqual(len(results), 1)
        self.assertEqual('warning', results[0].type)
        self.assertIn(
            'Found Nullability annotations. '
            'These should only be used when needed for Swift interop.',
            results[0].message,
        )
        self.assertEqual(
            [
                f'ios/path/foo_controller.h:{i}'
                for i in range(1, len(bad_lines) + 1)
            ],
            results[0].items,
        )


class CheckNoTearDownEGTest(unittest.TestCase):
    """Test the _CheckNoTearDownEGTest presubmit check."""

    def testTearDownInEGTest(self):
        lines = [
            '- (void)setUp {',
            '- (void)tearDown {',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile('ios/path/foo_egtest.mm', lines),
            PRESUBMIT_test_mocks.MockFile('ios/path/foo_unittest.mm', lines),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckNoTearDownEGTest(mock_input, mock_output)
        self.assertEqual(len(errors), 1)
        self.assertEqual('error', errors[0].type)
        self.assertIn('addTeardownBlock:', errors[0].message)
        self.assertIn('setTearDownHandler:', errors[0].message)
        self.assertIn('ios/path/foo_egtest.mm:2', errors[0].message)
        self.assertNotIn('foo_unittest.mm', errors[0].message)


class CheckHasNoBoxedBOOLTest(unittest.TestCase):
    """Test the _CheckHasNoBoxedBOOL presubmit check."""

    def testBoxedBOOL(self):
        bad_lines = [
            'NSNumber* a = @(YES);',
            'NSNumber* b = @(NO);',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo_controller.mm', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile('ios/path/README.md', bad_lines),
            PRESUBMIT_test_mocks.MockFile('ios/PRESUBMIT_test.py', bad_lines),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        results = PRESUBMIT._CheckHasNoBoxedBOOL(mock_input, mock_output)
        self.assertEqual(len(results), 1)
        self.assertEqual('warning', results[0].type)
        self.assertTrue('ios/path/foo_controller.mm:1' in results[0].items)
        self.assertTrue('ios/path/foo_controller.mm:2' in results[0].items)
        self.assertFalse(
            any('ios/path/README.md' in item for item in results[0].items)
        )
        self.assertFalse(
            any('ios/PRESUBMIT_test.py' in item for item in results[0].items)
        )


class CheckHasNoIncludeDirectivesTest(unittest.TestCase):
    """Test the _CheckHasNoIncludeDirectives presubmit check."""

    def testFindsIncludeDirectives(self):
        good_lines = [
            '#import <system>',
            '#import "my/path/my/header.h"',
            '#import "my/path/my/source.mm"',
            '#import "my/path/my/source.m"',
        ]
        bad_lines = [
            '#include <system>',
            '#import <system>',
            '#include "my/path/my/header.h"',
            '#include "my/path/my/source.mm"',
            '#import "my/path/my/header.h"',
            '#include "my/path/my/source.m"',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo_controller.mm', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo_controller_2.mm', good_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/bar_controller.h', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/bar_controller.m', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/bar_controller.cc', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'chrome/path/foo_controller.mm', bad_lines
            ),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckHasNoIncludeDirectives(mock_input, mock_output)
        self.assertEqual(len(errors), 1)
        self.assertEqual('error', errors[0].type)
        self.assertTrue('ios/path/foo_controller.mm:1' in errors[0].message)
        self.assertTrue('ios/path/foo_controller.mm:3' in errors[0].message)
        self.assertTrue('ios/path/foo_controller.mm:4' in errors[0].message)
        self.assertTrue('ios/path/foo_controller.mm:6' in errors[0].message)


class CheckHasNoPipeInCommentTest(unittest.TestCase):
    """Test the _CheckHasNoPipeInComment presubmit check."""

    def testFindsIncludeDirectives(self):
        good_lines = [
            '#if !defined(a) || !defined(b)',
            '// This does A || B',
            '// `MySymbol` is correct',
            'bitVariable1 | bitVariable2',
        ]
        bad_lines = [
            '// |MySymbol| is wrong',
            '// What is wrong is: |MySymbol|',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo_controller.mm', good_lines + bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo_controller.h', bad_lines + good_lines
            ),
            PRESUBMIT_test_mocks.MockFile('ios/path/README.md', bad_lines),
            PRESUBMIT_test_mocks.MockFile('ios/PRESUBMIT_test.py', bad_lines),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckHasNoPipeInComment(mock_input, mock_output)
        self.assertEqual(len(errors), 1)
        self.assertEqual('warning', errors[0].type)
        self.assertTrue('ios/path/foo_controller.mm:5' in errors[0].message)
        self.assertTrue('ios/path/foo_controller.mm:6' in errors[0].message)
        self.assertTrue('ios/path/foo_controller.h:1' in errors[0].message)
        self.assertTrue('ios/path/foo_controller.h:2' in errors[0].message)
        self.assertFalse('ios/path/README.md' in errors[0].message)
        self.assertFalse('ios/PRESUBMIT_test.py' in errors[0].message)
        error_lines = errors[0].message.split('\n')
        self.assertEqual(len(error_lines), len(bad_lines) * 2 + 3)


class _CheckCanImproveTestUsingExpectNSEQ(unittest.TestCase):
    """Test the _CheckCanImproveTestUsingExpectNSEQ presubmit."""

    def testFindImprovableTestUsingExpectNSEQ(self):
        good_lines = [
            'EXPECT_TRUE(a == b);',
            'if (a isEqualToString:b) {',
            'if (a isEqualToData:b) {',
        ]
        bad_lines = [
            'EXPECT_TRUE(a ',
            ' isEqualToString:b);',
            'EXPECT_TRUE(@"example" isEqualToString:@"example");',
            'EXPECT_FALSE(@"example" isEqualToData:@"example");',
            'EXPECT_TRUE(@"example" isEqualToArray:@"example");',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo_unittest.mm', good_lines + bad_lines
            ),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckCanImproveTestUsingExpectNSEQ(
            mock_input, mock_output
        )
        self.assertEqual(len(errors), 1)
        self.assertEqual('warning', errors[0].type)
        self.assertFalse('ios/path/foo_unittest.mm:1' in errors[0].message)
        self.assertFalse('ios/path/foo_unittest.mm:2' in errors[0].message)
        self.assertFalse('ios/path/foo_unittest.mm:3' in errors[0].message)
        self.assertTrue('ios/path/foo_unittest.mm:4' in errors[0].message)
        self.assertFalse('ios/path/foo_unittest.mm:5' in errors[0].message)
        self.assertTrue('ios/path/foo_unittest.mm:6' in errors[0].message)
        self.assertTrue('ios/path/foo_unittest.mm:7' in errors[0].message)
        self.assertTrue('ios/path/foo_unittest.mm:8' in errors[0].message)


class _CheckNotUsingNSUserDefaults(unittest.TestCase):
    """Test the _CheckNotUsingNSUserDefaults presubmit."""

    def testFindImprovableTestUsingExpectNSEQ(self):
        good_lines = [
            '[defaults dictionaryForKey:key_name];',
        ]
        bad_lines = [
            '[[NSUserDefaults standardUserDefaults]',
            'NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];',
            '[[NSUserDefaults standardUserDefaults] setObject:object_name',
        ]

        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/defaults_unittest.mm', good_lines + bad_lines
            ),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckNotUsingNSUserDefaults(mock_input, mock_output)
        self.assertEqual(len(errors), 1)
        self.assertEqual('warning', errors[0].type)
        self.assertFalse('ios/path/defaults_unittest.mm:1' in errors[0].message)
        self.assertTrue('ios/path/defaults_unittest.mm:2' in errors[0].message)
        self.assertTrue('ios/path/defaults_unittest.mm:3' in errors[0].message)
        self.assertTrue('ios/path/defaults_unittest.mm:4' in errors[0].message)


class _CheckUIGraphicsBeginImageContextWithOptions(unittest.TestCase):
    """Test the _CheckUIGraphicsBeginImageContextWithOptions presubmit."""

    def testFindUsesOfDeprecatedAPIs(self):
        good_lines = [
            '// Update UIGraphicsBeginImageContextWithOptions',
            '// Update UIGraphicsBeginImageContext',
        ]
        bad_lines = [
            'UIGraphicsBeginImageContextWithOptions(',
            'UIGraphicsBeginImageContext(',
        ]

        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/deprecated.mm', good_lines + bad_lines
            ),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckUIGraphicsBeginImageContextWithOptions(
            mock_input, mock_output
        )
        self.assertEqual(len(errors), 1)
        self.assertEqual('error', errors[0].type)
        self.assertFalse('ios/path/deprecated.mm:1' in errors[0].message)
        self.assertFalse('ios/path/deprecated.mm:2' in errors[0].message)
        self.assertTrue('ios/path/deprecated.mm:3' in errors[0].message)
        self.assertTrue('ios/path/deprecated.mm:4' in errors[0].message)


class CheckNewColorIntroductionTest(unittest.TestCase):
    """Test the _CheckNewColorIntroduction presubmit check."""

    def setUp(self):
        self.mock_input = PRESUBMIT_test_mocks.MockInputApi()
        self.mock_output = PRESUBMIT_test_mocks.MockOutputApi()

    def testNoColorChanges(self):
        """Test when there are no color file changes."""
        self.mock_input.files = [
            PRESUBMIT_test_mocks.MockFile('ios/path/some_controller.mm', [])
        ]
        results = PRESUBMIT._CheckNewColorIntroduction(
            self.mock_input, self.mock_output
        )
        self.assertEqual(len(results), 0)

    def testNewColorInSharedDirectory(self):
        """Test adding a new color in the shared directory."""
        self.mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/common/ui/colors/resources/Assets.xcassets/'
                'test_color.colorset/Contents.json',
                [],
                action='A',
            )
        ]
        results = PRESUBMIT._CheckNewColorIntroduction(
            self.mock_input, self.mock_output
        )
        self.assertEqual(len(results), 1)
        self.assertEqual('warning', results[0].type)
        self.assertTrue('New color(s) added in' in results[0].message)
        self.assertTrue(
            'ensure the color does not already exist' in results[0].message
        )

    def testNewColorOutsideSharedDirectory(self):
        """Test adding a new color outside the shared directory."""
        self.mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/safety_check/resources/Assets.xcassets/'
                'test_color.colorset/Contents.json',
                [],
                action='A',
            )
        ]
        results = PRESUBMIT._CheckNewColorIntroduction(
            self.mock_input, self.mock_output
        )
        self.assertEqual(len(results), 1)
        self.assertEqual('error', results[0].type)
        self.assertTrue(
            'New color(s) must be added to the' in results[0].message
        )
        self.assertTrue('ios/chrome/common/ui/colors' in results[0].message)

    def testModifiedColorInSharedDirectory(self):
        """Test modifying an existing color in the shared directory."""
        self.mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/common/ui/colors/resources/Assets.xcassets/'
                'test_color.colorset/Contents.json',
                [],
                action='M',
            )
        ]
        results = PRESUBMIT._CheckNewColorIntroduction(
            self.mock_input, self.mock_output
        )
        self.assertEqual(len(results), 1)
        self.assertEqual('warning', results[0].type)
        self.assertTrue('Color(s) modified in' in results[0].message)
        self.assertTrue(
            'ensure the color does not already exist' in results[0].message
        )

    def testModifiedColorOutsideSharedDirectory(self):
        """Test modifying an existing color outside the shared directory."""
        self.mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/safety_check/resources/Assets.xcassets/'
                'test_color.colorset/Contents.json',
                [],
                action='M',
            )
        ]
        results = PRESUBMIT._CheckNewColorIntroduction(
            self.mock_input, self.mock_output
        )
        self.assertEqual(len(results), 1)
        self.assertEqual('warning', results[0].type)
        self.assertTrue('Color(s) modified' in results[0].message)
        self.assertTrue(
            'ensure the color does not already exist' in results[0].message
        )

    def testMultipleColorChanges(self):
        """Test multiple color changes in different locations."""
        self.mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/common/ui/colors/resources/Assets.xcassets/'
                'color1.colorset/Contents.json',
                [],
                action='A',
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/safety_check/resources/Assets.xcassets/'
                'color2.colorset/Contents.json',
                [],
                action='A',
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/common/ui/colors/resources/Assets.xcassets/'
                'color3.colorset/Contents.json',
                [],
                action='M',
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/safety_check/resources/Assets.xcassets/'
                'color4.colorset/Contents.json',
                [],
                action='M',
            ),
        ]
        results = PRESUBMIT._CheckNewColorIntroduction(
            self.mock_input, self.mock_output
        )
        self.assertEqual(len(results), 4)
        # Check for error about new color outside shared directory
        self.assertEqual('error', results[0].type)
        self.assertTrue(
            'New color(s) must be added to the' in results[0].message
        )
        # Check for warning about new color in shared directory
        self.assertEqual('warning', results[1].type)
        self.assertTrue('New color(s) added in' in results[1].message)
        # Check for warning about modified color in shared directory
        self.assertEqual('warning', results[2].type)
        self.assertTrue('Color(s) modified in' in results[2].message)
        # Check for warning about modified color outside shared directory
        self.assertEqual('warning', results[3].type)
        self.assertTrue('Color(s) modified' in results[3].message)

    def testNonColorsetFiles(self):
        """Test that non-colorset files are ignored."""
        self.mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/common/ui/colors/resources/Assets.xcassets/'
                'test_file.json',
                [],
                action='A',
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/colors/ui_bundled/test_file.mm',
                [],
                action='M',
            ),
        ]
        results = PRESUBMIT._CheckNewColorIntroduction(
            self.mock_input, self.mock_output
        )
        self.assertEqual(len(results), 0)


class CheckUmbrellaHeaderUsageTest(unittest.TestCase):
    """Test the _CheckUmbrellaHeaderUsage presubmit check."""

    def testNonFrameworkHeadersExempted(self):
        good_lines = [
            '#import <Foundation/Foundation.h>',
            '#import <objc/runtime.h>',
            '#import <sys/sysctl.h>',
            '#import <os/log.h>',
            '#import <CommonCrypto/CommonDigest.h>',
        ]
        bad_lines = [
            '#import <Foundation/NSString.h>',
            '#import <UIKit/UIView.h>',
        ]

        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo.mm', good_lines + bad_lines
            ),
        ]

        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckUmbrellaHeaderUsage(mock_input, mock_output)

        self.assertEqual(len(errors), 1)
        self.assertEqual('warning', errors[0].type)
        self.assertEqual(len(errors[0].items), 2)
        self.assertTrue(any('ios/path/foo.mm:6' in e for e in errors[0].items))
        self.assertTrue(any('ios/path/foo.mm:7' in e for e in errors[0].items))


def testUmbrellaHeaderUsage(self):
    good_lines = [
        '#import <Foundation/Foundation.h>',
        '#import <memory>',
        '#import "MyLocalFile.h"',
        '#import <CustomFramework/CustomFramework.h>',
    ]
    bad_lines = [
        '#import <Foundation/NSString.h>',
        '#import <UIKit/UIView.h>',
        '#import <CoreLocation/CLLocationManager.h>',
    ]

    mock_input = PRESUBMIT_test_mocks.MockInputApi()
    mock_input.files = [
        PRESUBMIT_test_mocks.MockFile(
            'ios/path/foo.mm', good_lines + bad_lines
        ),
    ]

    mock_output = PRESUBMIT_test_mocks.MockOutputApi()
    errors = PRESUBMIT._CheckUmbrellaHeaderUsage(mock_input, mock_output)

    self.assertEqual(len(errors), 1)
    self.assertEqual('warning', errors[0].type)

    for i in range(1, 5):
        self.assertFalse(f'ios/path/foo.mm:{i}' in errors[0].items)

    self.assertTrue(any('ios/path/foo.mm:5' in e for e in errors[0].items))
    self.assertTrue(any('ios/path/foo.mm:6' in e for e in errors[0].items))
    self.assertTrue(any('ios/path/foo.mm:7' in e for e in errors[0].items))


class CheckNoFlakyUnitTest(unittest.TestCase):
    """Test the _CheckNoFlakyUnitTest presubmit check."""

    def testFindsFlakyTests(self):
        bad_lines = [
            'TEST_F(MyTest, FLAKY_MyFlakyTest) {',
            'TEST(MyTestSuite, FLAKY_AnotherFlakyTest)',
            '#define MAYBE_Test FLAKY_Test',
        ]
        good_lines = [
            'TEST_F(MyTest, MyGoodTest) {',
            'TEST(MyTestSuite, DISABLED_MyDisabledTest)',
            '// This is a comment about FLAKY_ tests',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo_unittests.mm', bad_lines + good_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo_unittests.cc', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo_unittest.mm', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo_unittest.cc', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile('ios/path/foo_egtest.mm', bad_lines),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckNoFlakyUnitTest(mock_input, mock_output)
        self.assertEqual(len(errors), 1)
        self.assertEqual('error', errors[0].type)
        self.assertTrue('ios/path/foo_unittests.mm:1' in errors[0].message)
        self.assertTrue('ios/path/foo_unittests.mm:2' in errors[0].message)
        self.assertTrue('ios/path/foo_unittests.mm:3' in errors[0].message)
        self.assertTrue('ios/path/foo_unittests.cc:1' in errors[0].message)
        self.assertTrue('ios/path/foo_unittest.mm:1' in errors[0].message)
        self.assertTrue('ios/path/foo_unittest.cc:1' in errors[0].message)
        self.assertFalse('ios/path/foo_unittests.mm:4' in errors[0].message)
        self.assertFalse('ios/path/foo_unittests.mm:5' in errors[0].message)
        self.assertFalse('ios/path/foo_unittests.mm:6' in errors[0].message)
        # Should not find errors in _egtest.mm
        self.assertFalse('ios/path/foo_egtest.mm' in errors[0].message)


class CheckChromeCoordinatorSubclassingHeaderNotImportedInHeadersTest(
    unittest.TestCase
):
    """Test the _CheckChromeCoordinatorSubclassingHeaderNotImportedInHeaders
    presubmit check."""

    def testFindsImportsInHeadersOnly(self):
        lines = [
            '#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/'
            'chrome_coordinator+subclassing.h"',
            '#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/'
            'chrome_coordinator.h"',
            '// See chrome_coordinator+subclassing.h for details.',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile('ios/path/foo_coordinator.h', lines),
            PRESUBMIT_test_mocks.MockFile('ios/path/foo_coordinator.mm', lines),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckChromeCoordinatorSubclassingHeaderNotImportedInHeaders(
            mock_input, mock_output
        )
        self.assertEqual(len(errors), 1)
        self.assertEqual('error', errors[0].type)
        self.assertIn('ios/path/foo_coordinator.h:1', errors[0].message)
        self.assertNotIn('ios/path/foo_coordinator.h:2', errors[0].message)
        self.assertNotIn('ios/path/foo_coordinator.h:3', errors[0].message)
        self.assertNotIn('foo_coordinator.mm', errors[0].message)

    def testNoErrorsForImplementationFiles(self):
        lines = [
            '#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/'
            'chrome_coordinator+subclassing.h"',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile('ios/path/foo_coordinator.mm', lines),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckChromeCoordinatorSubclassingHeaderNotImportedInHeaders(
            mock_input, mock_output
        )
        self.assertEqual(errors, [])


class CheckSystemColorUsageTest(unittest.TestCase):
    """Test the _CheckUsageOfSystemColors presubmit check."""

    def testForbiddenUseOfSystemColors(self):
        bad_lines = [
            '[UIColor redColor]',
            '[UIColor blueColor]',
            'UIColor.blueColor;',
            'auto myArray = @[[UIColor blueColor], [UIColor redColor]];',
            '  [[UIColor tertiaryLabelColor]',
            '                          [UIColor tertiarySystemFillColor];'
            'Foo(UIColor.yellowColor)',
            'Foo(UIColor.yellowColor)',
            'Bar([UIColor yellowColor])',
            '    return UIColor.quaternarySystemFillColor;',
            'NSForegroundColorAttributeName : UIColor.systemIndigoColor,',
        ]

        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile('ios/path/foo.mm', bad_lines),
        ]

        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckUsageOfSystemColors(mock_input, mock_output)

        self.assertEqual(len(errors), 1)
        self.assertEqual('warning', errors[0].type)
        self.assertIn(
            'Found forbidden usage of system colors. '
            'Only white, black and clear colors are accepted. '
            'Prefer semantic colors in ios code instead of the system ones:',
            errors[0].message,
        )

        for i in range(1, len(bad_lines)):
            self.assertTrue(f'ios/path/foo.mm:{i}' in errors[0].items)

    def testExemptedUsagesOfSystemColors(self):
        allowed_usage_lines = [
            '[UIColor whiteColor]',
            '[UIColor blackColor]',
            'UIColor* testColor = [UIColor clearColor]',
            'UIColor.whiteColor',
            'UIColor.blackColor',
            'UIColor.clearColor',
            'Foo(UIColor.whiteColor)',
            '#import <UIKit/UIKit.h>',
            '#import "ios/chrome/uicolors/MyColor.h"',
            'UIColor* GetBackgroundColor() {',
            'void prepareBackground(UIColor* backgroundColor) {',
            'auto color = (UIColor*)previousColor',
            'self.backgroundDimmerView.backgroundColor = UIColor.clearColor;',
        ]

        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/foo.mm', allowed_usage_lines
            ),
        ]

        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckUsageOfSystemColors(mock_input, mock_output)

        self.assertEqual(len(errors), 0)

    def testSkipsNonObjectiveCFiles(self):
        bad_lines = [
            '[UIColor redColor]',
            'UIColor.blueColor;',
        ]

        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile('ios/path/bar.py', bad_lines),
        ]

        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckUsageOfSystemColors(mock_input, mock_output)

        self.assertEqual(len(errors), 0)


class CheckLargeImagesetsTest(unittest.TestCase):
    """Test the _CheckLargeImagesets presubmit check."""

    def testValidImagesets(self):
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/icon.imageset/test.svg',
                ['<svg viewBox="0 0 50 50"></svg>'],
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/icon.imageset/test.pdf',
                ['%PDF-1.4', '/MediaBox [0 0 100 100]'],
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/icon.imageset/test.png', ['not-a-vector-file']
            ),
        ]

        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckLargeImagesets(mock_input, mock_output)
        self.assertEqual(len(errors), 0)

    def testInvalidImagesets(self):
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/icon.imageset/test1.svg',
                ['<svg viewBox="0 0 150 50"></svg>'],
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/path/icon.imageset/test2.pdf',
                ['%PDF-1.4', '/MediaBox [0 0 101 101]'],
            ),
        ]

        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckLargeImagesets(mock_input, mock_output)
        self.assertEqual(len(errors), 1)
        self.assertEqual('error', errors[0].type)
        self.assertTrue('test1.svg' in str(errors[0].items))
        self.assertTrue('test2.pdf' in str(errors[0].items))


class CheckEarlGreyHeaderDocstringsTest(unittest.TestCase):
    """Test the _CheckEarlGreyHeaderDocstrings presubmit check."""

    def testValidDocstrings(self):
        lines = [
            '@interface FooAppInterface : NSObject',
            '// Clears the current browsing history.',
            '+ (void)clearHistory;',
            '// Loads `URL` in the current tab and waits `timeout` seconds.',
            '+ (void)loadURL:(NSString*)URL timeout:(NSTimeInterval)timeout;',
            '// Returns YES if `featureName` is enabled.',
            '+ (BOOL)isFeatureEnabled:(NSString*)featureName;',
            '// Returns a matcher for a button with `label`.',
            '+ (id<GREYMatcher>)buttonWithLabel:(NSString*)label',
            '                             error:(NSError**)error;',
            '- (instancetype)init NS_UNAVAILABLE;',
            '@end',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/test/earl_grey/foo_app_interface.h', lines
            )
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckEarlGreyHeaderDocstrings(
            mock_input, mock_output
        )
        self.assertEqual(len(errors), 0)

    def testDetectsMissingDocstringsArgsAndReturn(self):
        lines = [
            '@interface FooAppInterface : NSObject',
            '+ (void)undocumentedMethod;',
            '// Loads the specified URL in the current tab.',
            '+ (void)loadURL:(NSString*)targetURL;',
            '// Saves a test passport entity.',
            '+ (BOOL)savePassportEntity;',
            '@end',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/test/earl_grey/foo_app_interface.h', lines
            )
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckEarlGreyHeaderDocstrings(
            mock_input, mock_output
        )
        self.assertEqual(len(errors), 1)
        self.assertEqual('error', errors[0].type)
        items_str = '\n'.join(errors[0].items)
        self.assertIn(
            'undocumentedMethod: Missing docstring describing method '
            'functionality',
            items_str,
        )
        self.assertIn(
            'loadURL:: Undocumented parameter `targetURL`',
            items_str,
        )
        self.assertIn(
            'savePassportEntity: Missing return value description for `BOOL`',
            items_str,
        )

    def testRejectsBlockComments(self):
        lines = [
            '@interface FooAppInterface : NSObject',
            '/*',
            ' * Clears the browsing history.',
            ' */',
            '+ (void)clearHistory;',
            '@end',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/test/earl_grey/foo_app_interface.h', lines
            )
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckEarlGreyHeaderDocstrings(
            mock_input, mock_output
        )
        self.assertEqual(len(errors), 1)
        self.assertEqual('error', errors[0].type)
        self.assertIn(
            'Missing docstring describing method functionality '
            '(use `//` comments, not `/* ... */` comment blocks)',
            errors[0].items[0],
        )

    def testIgnoresNonEarlGreyHeaders(self):
        lines = [
            '@interface RegularCoordinator : NSObject',
            '+ (BOOL)undocumentedMethod:(NSString*)arg;',
            '@end',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/regular_coordinator.h', lines
            )
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckEarlGreyHeaderDocstrings(
            mock_input, mock_output
        )
        self.assertEqual(len(errors), 0)

    def testMatchesTestingAndFeatureEarlGreyHeaders(self):
        lines = [
            '@interface FooEarlGreyImpl : NSObject',
            '- (void)undocumentedHelper;',
            '@end',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/testing/earl_grey/app_launch_manager.h', lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/bookmarks/test/bookmark_earl_grey_ui.h',
                lines,
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/test/earl_grey/chrome_actions_app_interface.h',
                lines,
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/test/earl_grey/chrome_earl_grey.h',
                lines,
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/test/earl_grey/chrome_earl_grey_app_interface.h',
                lines,
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/test/earl_grey/chrome_test_case.h',
                lines,
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/web/shell/test/earl_grey/shell_earl_grey.h',
                lines,
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/web/shell/test/earl_grey/shell_earl_grey_app_interface.h',
                lines,
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/web/shell/test/earl_grey/web_shell_test_case.h',
                lines,
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/test/earl_grey/'
                'earl_grey_scoped_block_swizzler_app_interface.h',
                lines,
            ),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        errors = PRESUBMIT._CheckEarlGreyHeaderDocstrings(
            mock_input, mock_output
        )
        self.assertEqual(len(errors), 1)
        self.assertEqual(len(errors[0].items), 5)


class CheckSvgHasUpdatedPngTest(unittest.TestCase):
    """Test the _CheckSvgHasUpdatedPng presubmit check.

    Each test builds a real source tree in a temporary directory, because the
    check decides whether an SVG is a documentation diagram by looking at its
    neighboring PNG and Markdown files on disk.
    """

    def setUp(self):
        self.mock_input = PRESUBMIT_test_mocks.MockInputApi()
        self.mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        temp_dir = tempfile.TemporaryDirectory()
        self.addCleanup(temp_dir.cleanup)
        self.src_root = temp_dir.name

    def _WriteFile(self, local_path, contents=''):
        """Creates `local_path` under the temporary source root."""
        abs_path = os.path.join(self.src_root, local_path)
        os.makedirs(os.path.dirname(abs_path), exist_ok=True)
        with open(abs_path, 'w') as f:
            f.write(contents)

    def _ChangedFile(self, local_path, action):
        """Returns a change entry for `local_path` in the temporary root."""
        return PRESUBMIT_test_mocks.MockFile(
            local_path, [], action=action, local_root=self.src_root
        )

    def testDocSvgModifiedWithoutPngReportsErrorWithFixCommand(self):
        self._WriteFile(
            'ios/docs/README.md',
            '![Diagram](diagram.png)\n[SVG source](diagram.svg)\n',
        )
        self._WriteFile('ios/docs/diagram.svg')
        self._WriteFile('ios/docs/diagram.png')
        self.mock_input.files = [self._ChangedFile('ios/docs/diagram.svg', 'M')]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(len(results), 1)
        self.assertEqual('error', results[0].type)
        self.assertIn(
            'rsvg-convert --background-color=white '
            'ios/docs/diagram.svg | '
            'magick - -strip -depth 8 ios/docs/diagram.png',
            results[0].message,
        )

    def testSvgWithExistingSiblingPngModifiedWithoutPngReportsError(self):
        self._WriteFile('ios/docs/diagram.svg')
        self._WriteFile('ios/docs/diagram.png')
        self.mock_input.files = [self._ChangedFile('ios/docs/diagram.svg', 'M')]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(len(results), 1)
        self.assertIn('ios/docs/diagram.png', results[0].message)

    def testNewSvgReferencedFromSameDirectoryMarkdownReportsError(self):
        self._WriteFile('ios/docs/README.md', '![Diagram](new_diagram.svg)\n')
        self._WriteFile('ios/docs/new_diagram.svg')
        self.mock_input.files = [
            self._ChangedFile('ios/docs/new_diagram.svg', 'A')
        ]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(len(results), 1)
        self.assertIn('ios/docs/new_diagram.png', results[0].message)

    def testNewSvgReferencedFromParentDirectoryMarkdownReportsError(self):
        self._WriteFile('ios/docs/README.md', '![Diagram](images/flow.svg)\n')
        self._WriteFile('ios/docs/images/flow.svg')
        self.mock_input.files = [
            self._ChangedFile('ios/docs/images/flow.svg', 'A')
        ]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(len(results), 1)
        self.assertIn('ios/docs/images/flow.png', results[0].message)

    def testDocSvgModifiedWithModifiedPngPasses(self):
        self._WriteFile('ios/docs/diagram.svg')
        self._WriteFile('ios/docs/diagram.png')
        self.mock_input.files = [
            self._ChangedFile('ios/docs/diagram.svg', 'M'),
            self._ChangedFile('ios/docs/diagram.png', 'M'),
        ]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(results, [])

    def testDocSvgAddedWithAddedPngPasses(self):
        self._WriteFile('ios/docs/README.md', '![Diagram](diagram.png)\n')
        self._WriteFile('ios/docs/diagram.svg')
        self._WriteFile('ios/docs/diagram.png')
        self.mock_input.files = [
            self._ChangedFile('ios/docs/diagram.svg', 'A'),
            self._ChangedFile('ios/docs/diagram.png', 'A'),
        ]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(results, [])

    def testUnreferencedAssetSvgOutsideAssetCatalogPasses(self):
        self._WriteFile(
            'ios/chrome/browser/foo/resources/README.md',
            'Resources for the foo feature.\n',
        )
        self._WriteFile('ios/chrome/browser/foo/resources/logo.svg')
        self.mock_input.files = [
            self._ChangedFile('ios/chrome/browser/foo/resources/logo.svg', 'M')
        ]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(results, [])

    def testMarkdownMentioningLongerFileNameDoesNotMakeSvgADocSvg(self):
        self._WriteFile('ios/docs/README.md', '![Diagram](big_logo.svg)\n')
        self._WriteFile('ios/docs/logo.svg')
        self.mock_input.files = [self._ChangedFile('ios/docs/logo.svg', 'M')]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(results, [])

    def testAssetCatalogSvgIsExemptEvenWhenReferencedFromMarkdown(self):
        symbol_dir = (
            'ios/chrome/browser/shared/ui/symbols/resources/'
            'Assets.xcassets/foo.symbolset'
        )
        self._WriteFile(symbol_dir + '/README.md', '![Foo](foo.cr.svg)\n')
        self._WriteFile(symbol_dir + '/foo.cr.svg')
        self._WriteFile(symbol_dir + '/foo.cr.png')
        self.mock_input.files = [
            self._ChangedFile(symbol_dir + '/foo.cr.svg', 'M')
        ]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(results, [])

    def testThirdPartySvgIsExemptEvenWhenReferencedFromMarkdown(self):
        self._WriteFile(
            'ios/third_party/some_lib/README.md', '![Logo](logo.svg)\n'
        )
        self._WriteFile('ios/third_party/some_lib/logo.svg')
        self.mock_input.files = [
            self._ChangedFile('ios/third_party/some_lib/logo.svg', 'M')
        ]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(results, [])

    def testPngWithSameNameInOtherDirectoryDoesNotSatisfyCheck(self):
        self._WriteFile('ios/docs/diagram.svg')
        self._WriteFile('ios/docs/diagram.png')
        self._WriteFile('ios/other/diagram.png')
        self.mock_input.files = [
            self._ChangedFile('ios/docs/diagram.svg', 'M'),
            self._ChangedFile('ios/other/diagram.png', 'M'),
        ]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(len(results), 1)
        self.assertIn('ios/docs/diagram.png', results[0].message)

    def testDeletedPngDoesNotSatisfyCheck(self):
        self._WriteFile('ios/docs/README.md', '![Diagram](diagram.svg)\n')
        self._WriteFile('ios/docs/diagram.svg')
        self.mock_input.files = [
            self._ChangedFile('ios/docs/diagram.svg', 'M'),
            self._ChangedFile('ios/docs/diagram.png', 'D'),
        ]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(len(results), 1)

    def testDeletedSvgPasses(self):
        self._WriteFile('ios/docs/diagram.png')
        self.mock_input.files = [self._ChangedFile('ios/docs/diagram.svg', 'D')]

        results = PRESUBMIT._CheckSvgHasUpdatedPng(
            self.mock_input, self.mock_output
        )

        self.assertEqual(results, [])


class CheckRemovedTestsInExpectationsTest(unittest.TestCase):
    """Tests `_CheckRemovedTestsInExpectations`."""

    def setUp(self):
        self.mock_input = PRESUBMIT_test_mocks.MockInputApi()
        self.mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        self.temp_dir = tempfile.TemporaryDirectory()
        self.mock_input.PresubmitLocalPath = lambda: os.path.dirname(
            os.path.abspath(__file__)
        )
        self.mock_input.change.RepositoryRoot = lambda: self.temp_dir.name
        self.mock_input.ReadFile = lambda p, mode='r': open(p, mode).read()

        exp_path = os.path.join(
            self.temp_dir.name, 'ios', 'testing', 'test_expectations.txt'
        )
        os.makedirs(os.path.dirname(exp_path), exist_ok=True)
        with open(exp_path, 'w') as f:
            f.write('crbug.com/1 FooTestCase/testAlpha [ Pass Failure ]\n')

    def tearDown(self):
        self.temp_dir.cleanup()

    def testRemovedTestMethodWarns(self):
        old = ['@implementation FooTestCase', '- (void)testAlpha {}', '@end']
        new = ['@implementation FooTestCase', '@end']
        self.mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/foo_egtest.mm', new, old_contents=old, action='M'
            )
        ]
        results = PRESUBMIT._CheckRemovedTestsInExpectations(
            self.mock_input, self.mock_output
        )
        self.assertEqual(len(results), 1)
        self.assertEqual('warning', results[0].type)
        self.assertIn('FooTestCase/testAlpha', results[0].message)

    def testRemovedTestAndExpectationPasses(self):
        old = ['@implementation FooTestCase', '- (void)testAlpha {}', '@end']
        new = ['@implementation FooTestCase', '@end']
        self.mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/foo_egtest.mm', new, old_contents=old, action='M'
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/testing/test_expectations.txt',
                [],
                old_contents=[
                    'crbug.com/1 FooTestCase/testAlpha [ Pass Failure ]'
                ],
                action='M',
            ),
        ]
        results = PRESUBMIT._CheckRemovedTestsInExpectations(
            self.mock_input, self.mock_output
        )
        self.assertEqual(results, [])


class CheckGrandCentralDispatchUsageTest(unittest.TestCase):
    """Test the _CheckGrandCentralDispatchUsage presubmit check."""

    def testFlagsRawGcdCallsInObjCAndSwift(self):
        objc_lines = [
            'dispatch_async(dispatch_get_main_queue(), ^{',
            '  // Comment mentioning dispatch_after(foo, bar, ^{});',
            '});',
            'dispatch_after(when, queue, block);',
            'dispatch_sync(queue, block);',
            'dispatch_barrier_async_f(queue, ctx, fn);',
            'dispatch_group_notify_f(group, queue, ctx, fn);',
            'TracedDispatchAsync(FROM_HERE, queue, block);',
        ]
        swift_lines = [
            'DispatchQueue.main.async {',
            '  // DispatchQueue.main.sync { }',
            '}',
            'DispatchQueue.global().asyncAfter(deadline: .now()) { }',
            'group.notify(queue: DispatchQueue.main) { }',
            'group.notify(qos: .userInitiated, queue: DispatchQueue.main) { }',
            'queue.async { }',
            'backgroundTaskQueue.async(group: group) { }',
            'queue.tracedAsync { }',
            'queue.tracedAsyncAfter(deadline: .now()) { }',
            'DispatchQueue.tracedMainAsync { }',
            'DispatchQueue.tracedMainSync { }',
            'group.tracedNotify(queue: DispatchQueue.main) { }',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/app/foo.mm', [objc_lines[0]]
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/baz.swift', swift_lines
            ),
            # Exempt paths should not warn.
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/shared/public/tracing/traced_dispatch.mm',
                objc_lines,
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/common/ui/foo.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/share_extension/foo.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/credential_provider_extension/foo.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/components/credential_provider_extension/foo.mm',
                objc_lines,
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/components/order_file/foo.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/web_view/shell/foo.m', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/test/earl_grey/foo.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/testing/earl_grey/foo.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar_app_interface.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar_unittest.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar_unittests.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar_unittest_helper.swift', swift_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/web/web_state/foo_inttest.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/third_party/foo/bar.mm', objc_lines
            ),
            PRESUBMIT_test_mocks.MockFile('ios/docs/README.md', objc_lines),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        results = PRESUBMIT._CheckGrandCentralDispatchUsage(
            mock_input, mock_output
        )
        self.assertEqual(len(results), 1)
        self.assertEqual('warning', results[0].type)
        self.assertIn(
            'ios/chrome/browser/shared/public/tracing/traced_dispatch.h',
            results[0].message,
        )
        self.assertEqual(
            [
                'ios/chrome/browser/foo/bar.mm:1',
                'ios/chrome/browser/foo/bar.mm:4',
                'ios/chrome/browser/foo/bar.mm:5',
                'ios/chrome/browser/foo/bar.mm:6',
                'ios/chrome/browser/foo/bar.mm:7',
                'ios/chrome/app/foo.mm:1',
                'ios/chrome/browser/foo/baz.swift:1',
                'ios/chrome/browser/foo/baz.swift:4',
                'ios/chrome/browser/foo/baz.swift:5',
                'ios/chrome/browser/foo/baz.swift:6',
                'ios/chrome/browser/foo/baz.swift:7',
                'ios/chrome/browser/foo/baz.swift:8',
            ],
            results[0].items,
        )

    def testNonChromePathsNotifyWithoutSuggestingTracedDispatch(self):
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/web/navigation/foo.mm',
                ['dispatch_async(dispatch_get_main_queue(), ^{});'],
            ),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        results = PRESUBMIT._CheckGrandCentralDispatchUsage(
            mock_input, mock_output
        )
        self.assertEqual(len(results), 1)
        self.assertEqual('notify', results[0].type)
        self.assertNotIn('traced_dispatch', results[0].message)
        self.assertEqual(['ios/web/navigation/foo.mm:1'], results[0].items)

    def testAllowsTracedWrappersAndComments(self):
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar.mm',
                [
                    '// Avoid dispatch_async(queue, block);',
                    'TracedDispatchAsync(FROM_HERE, queue, block);',
                ],
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/baz.swift',
                [
                    '// Avoid DispatchQueue.main.async { }',
                    'DispatchQueue.main.tracedAsync { }',
                    'DispatchQueue.tracedMainAsync { }',
                ],
            ),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        results = PRESUBMIT._CheckGrandCentralDispatchUsage(
            mock_input, mock_output
        )
        self.assertEqual(results, [])


class CheckExpectOCMockVerifyTest(unittest.TestCase):
    """Test the _CheckExpectOCMockVerify presubmit check."""

    def testFlagsBareVerifyAndOCMVerifyAll(self):
        bad_lines = [
            '[mock verify];',
            '[mock verify ];',
            '  [mock_delegate_ verify];',
            '[(OCMockObject*)mock verify];',
            '[mock_scene_commands_handler() verify];',
            '[[self getMock] verify];',
            '[mock verify];  // trailing comment',
            '[mock verify]; /* trailing comment */',
            'void TearDown() final { [mock_ verify]; }',
            '  verify];',
            'OCMVerifyAll(mock);',
            'OCMVerifyAll(mock_handler_);  // trailing comment',
        ]
        good_lines = [
            'EXPECT_OCMOCK_VERIFY(mock);',
            'ASSERT_OCMOCK_VERIFY(mock);',
            '[[task_mock_ verify] setTaskCompletedWithSuccess:completed];',
            '[[[task_scheduler_mock_ verify] '
            'withQuantifier:[OCMQuantifier never]]',
            '[mock verifyWithDelay:1.0];',
            'OCMVerifyAllWithDelay(mock, 1.0);',
            '[obj setSomething:verify];',
            '// [mock verify];',
            '// OCMVerifyAll(mock);',
            '/* [mock verify]; */',
            ' * [mock verify];',
            'NSString* s = @"[mock verify];";',
            'foo();  // Replaces [mock verify]; and OCMVerifyAll(mock);',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar_unittest.mm',
                bad_lines + good_lines,
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar_unittests.mm',
                ['[mock verify];'],
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar_inttest.mm',
                ['[mock verify];'],
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar_inttests.mm',
                ['OCMVerifyAll(mock);'],
            ),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        results = PRESUBMIT._CheckExpectOCMockVerify(mock_input, mock_output)
        self.assertEqual(len(results), 1)
        self.assertEqual('error', results[0].type)
        self.assertIn('EXPECT_OCMOCK_VERIFY', results[0].message)
        self.assertIn('ASSERT_OCMOCK_VERIFY', results[0].message)
        self.assertIn('third_party/ocmock/gtest_support.h', results[0].message)
        expected_items = [
            f'ios/chrome/browser/foo/bar_unittest.mm:{i}'
            for i in range(1, len(bad_lines) + 1)
        ] + [
            'ios/chrome/browser/foo/bar_unittests.mm:1',
            'ios/chrome/browser/foo/bar_inttest.mm:1',
            'ios/chrome/browser/foo/bar_inttests.mm:1',
        ]
        self.assertEqual(results[0].items, expected_items)

    def testIgnoresExemptAndNonUnitTestFiles(self):
        bad_lines = [
            '[mock verify];',
            'OCMVerifyAll(mock);',
        ]
        mock_input = PRESUBMIT_test_mocks.MockInputApi()
        mock_input.files = [
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar_egtest.mm', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/testing/ocmock_complex_type_helper.mm', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/third_party/foo/bar_unittest.mm', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile(
                'ios/chrome/browser/foo/bar.mm', bad_lines
            ),
            PRESUBMIT_test_mocks.MockFile('ios/best_practices.md', bad_lines),
            PRESUBMIT_test_mocks.MockFile('ios/PRESUBMIT_test.py', bad_lines),
            PRESUBMIT_test_mocks.MockFile(
                'chrome/browser/foo/bar_unittest.mm', bad_lines
            ),
        ]
        mock_output = PRESUBMIT_test_mocks.MockOutputApi()
        results = PRESUBMIT._CheckExpectOCMockVerify(mock_input, mock_output)
        self.assertEqual(results, [])


if __name__ == '__main__':
    unittest.main()
