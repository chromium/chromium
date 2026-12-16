#!/usr/bin/env python3
# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import sys
import unittest

import PRESUBMIT

sys.path.append(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from PRESUBMIT_test_mocks import MockFile, MockInputApi, MockOutputApi


class DisallowedBuildFlagsTest(unittest.TestCase):
  def testChromeDoesNotUseISAPPLE(self):
    lines = ['#if BUILDFLAG(IS_APPLE)', '#error IS_APPLE not allowed', '#endif']
    errors = PRESUBMIT._CheckNoIsAppleBuildFlagsInChromeFile(
      MockInputApi(), MockFile('chrome/path/foo_platform.cc', lines)
    )
    self.assertEqual(1, len(errors))
    self.assertEqual('    chrome/path/foo_platform.cc:1', errors[0])

  def testChromeDoesNotUseISIOS(self):
    lines = ['#if BUILDFLAG(IS_IOS)', '#error IS_IOS not allowed', '#endif']
    errors = PRESUBMIT._CheckNoIsIOSBuildFlagsInChromeFile(
      MockInputApi(), MockFile('chrome/path/foo_platform.cc', lines)
    )
    self.assertEqual(1, len(errors))
    self.assertEqual('    chrome/path/foo_platform.cc:1', errors[0])

  def testChromeDoesNotUseISFUCHSIA(self):
    lines = [
      '#if BUILDFLAG(IS_FUCHSIA)',
      '#error IS_FUCHSIA not allowed',
      '#endif',
    ]
    errors = PRESUBMIT._CheckNoIsFuchsiaBuildFlagsInChromeFile(
      MockInputApi(), MockFile('chrome/path/foo_platform.cc', lines)
    )
    self.assertEqual(1, len(errors))
    self.assertEqual('    chrome/path/foo_platform.cc:1', errors[0])


class NoDirectCreateBrowserWindowInTestsTest(unittest.TestCase):
  def _RunCheck(self, files):
    input_api = MockInputApi()
    input_api.files = files
    return PRESUBMIT._CheckNoDirectCreateBrowserWindowInTests(
      input_api, MockOutputApi()
    )

  def testFlagsDirectCallsInCppAndObjCppTests(self):
    results = self._RunCheck(
      [
        MockFile(
          'chrome/browser/foo/foo_browsertest.cc',
          [
            '#include "chrome/browser/ui/browser_window/public/create_browser_window.h"',
            'auto* b = CreateBrowserWindow(params);',
          ],
        ),
        MockFile(
          'chrome/browser/ui/cocoa/foo_browsertest.mm',
          [
            '#include "chrome/browser/ui/browser_window/public/create_browser_window.h"',
            'auto* b = ::CreateBrowserWindow(params);',
          ],
        ),
        MockFile(
          'chrome/browser/foo/bar_unittest.cc',
          [
            '#include "chrome/browser/ui/browser.h"',
            'BrowserWindowCreateParams params(profile, false);',
            'CreateBrowserWindow(std::move(params));',
          ],
        ),
      ]
    )
    self.assertEqual(1, len(results))
    self.assertEqual('error', results[0].type)
    self.assertEqual(
      [
        '    chrome/browser/foo/foo_browsertest.cc:2',
        '    chrome/browser/ui/cocoa/foo_browsertest.mm:2',
        '    chrome/browser/foo/bar_unittest.cc:3',
      ],
      results[0].items,
    )

  def testAllowsTestingWrapperProdAndAllowlistedFiles(self):
    results = self._RunCheck(
      [
        MockFile(
          'chrome/browser/foo/foo_browsertest.cc',
          [
            '#include "chrome/browser/ui/browser_window/public/create_browser_window.h"',
            'auto* b = CreateBrowserWindowForTesting(params);',
            'auto* c = chrome_test_utils::CreateBrowserWindowForTesting(params);',
            '// Do not call CreateBrowserWindow() directly.',
          ],
        ),
        MockFile(
          'chrome/browser/foo/foo.cc',
          [
            '#include "chrome/browser/ui/browser_window/public/create_browser_window.h"',
            'auto* b = CreateBrowserWindow(params);',
          ],
        ),
        MockFile(
          'chrome/browser/ash/attestation/attestation.cc',
          [
            '#include "chrome/browser/ui/browser_window/public/create_browser_window.h"',
            'auto* b = CreateBrowserWindow(params);',
          ],
        ),
        MockFile(
          'chrome/browser/ui/browser_window/internal/create_browser_window_browsertest.cc',
          [
            '#include "chrome/browser/ui/browser_window/public/create_browser_window.h"',
            'auto* b = CreateBrowserWindow(params);',
          ],
        ),
        MockFile(
          'chrome/browser/ui/browser_window/internal/android/create_browser_window_android_browsertest.cc',
          [
            '#include "chrome/browser/ui/browser_window/public/create_browser_window.h"',
            'auto* b = CreateBrowserWindow(params);',
          ],
        ),
        MockFile(
          'chrome/test/base/chrome_test_utils.cc',
          [
            '#include "chrome/browser/ui/browser_window/public/create_browser_window.h"',
            'return CreateBrowserWindow(std::move(params));',
          ],
        ),
      ]
    )
    self.assertEqual([], results)

  def testAllowsUnrelatedHelpersAndQualifiedCalls(self):
    results = self._RunCheck(
      [
        MockFile(
          'chrome/browser/ash/foo_interactive_uitest.cc',
          [
            'CreateBrowserWindow(GURL("chrome://newtab"));',
          ],
        ),
        MockFile(
          'chrome/browser/glic/foo_browsertest.cc',
          [
            '#include "chrome/browser/ui/browser_window/public/create_browser_window.h"',
            'glic::CreateBrowserWindow(profile);',
            'helper.CreateBrowserWindow(profile);',
            'helper->CreateBrowserWindow(profile);',
          ],
        ),
        MockFile(
          'chrome/browser/glic/test_support/helper.cc',
          [
            '#include "chrome/browser/ui/browser_window/public/create_browser_window.h"',
            'BrowserWindowInterface* CreateBrowserWindow(Profile* profile) {',
            '  return CreateBrowserWindowForTesting(params);',
            '}',
          ],
        ),
      ]
    )
    self.assertEqual([], results)


if __name__ == '__main__':
  unittest.main()
