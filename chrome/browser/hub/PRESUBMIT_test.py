#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests for Java User Action and button click metric checks."""

import importlib.util
import os
import sys
import unittest

import PRESUBMIT

_FILE_DIR = os.path.dirname(os.path.abspath(__file__))
_REPO_ROOT = os.path.abspath(os.path.join(_FILE_DIR, '..', '..', '..'))
sys.path.insert(0, _REPO_ROOT)
from PRESUBMIT_test_mocks import MockAffectedFile, MockChange  # noqa: E402
from PRESUBMIT_test_mocks import MockInputApi, MockOutputApi  # noqa: E402
from chrome.browser.hub import user_action_presubmit  # noqa: E402

_ACTIONS_XML = 'tools/metrics/actions/actions.xml'
_HUB_DIR = os.path.join(_REPO_ROOT, 'chrome', 'browser', 'hub')
_TAB_UI_DIR = os.path.join(_REPO_ROOT, 'chrome', 'browser', 'tab_ui')
_FEATURES_TAB_UI_DIR = os.path.join(
  _REPO_ROOT, 'chrome', 'android', 'features', 'tab_ui'
)

_BASE_ACTIONS_XML = [
  '<actions>',
  '<action name="Hub.ExistingAction">',
  '  <owner>dev@chromium.org</owner>',
  '  <description>Existing Hub action.</description>',
  '</action>',
  '</actions>',
]


def _ActionsXmlWithExtra(*extra_blocks):
  lines = list(_BASE_ACTIONS_XML[:-1])
  for block in extra_blocks:
    lines.extend(block)
  lines.append('</actions>')
  return lines


def _MakeMockInput(files, local_path=_HUB_DIR, no_diffs=False):
  mock_input = MockInputApi()
  mock_input.presubmit_local_path = local_path
  mock_input.no_diffs = no_diffs
  norm_dir = os.path.normcase(os.path.normpath(local_path))
  dir_prefix = norm_dir + os.sep
  mock_input.files = [
    f
    for f in files
    if os.path.normcase(os.path.normpath(f.AbsoluteLocalPath())).startswith(
      dir_prefix
    )
  ]
  mock_input.change = MockChange(list(files))
  return mock_input


def _LoadPresubmitModule(rel_path, module_name):
  abs_path = os.path.join(_REPO_ROOT, rel_path)
  spec = importlib.util.spec_from_file_location(module_name, abs_path)
  module = importlib.util.module_from_spec(spec)
  spec.loader.exec_module(module)
  return module


_TAB_UI_PRESUBMIT = _LoadPresubmitModule(
  'chrome/browser/tab_ui/PRESUBMIT.py', 'tab_ui_presubmit'
)
_FEATURES_TAB_UI_PRESUBMIT = _LoadPresubmitModule(
  'chrome/android/features/tab_ui/PRESUBMIT.py', 'features_tab_ui_presubmit'
)


def _MakeModifiedFile(path, new_contents, old_contents):
  return MockAffectedFile(
    path, new_contents, old_contents=old_contents, action='M'
  )


def _RunPresubmitTestsCheck(module, files, local_path=_HUB_DIR, no_diffs=False):
  get_calls = []
  run_calls = []
  sentinel_result = [MockOutputApi.PresubmitNotifyResult('ran')]

  def fake_get_tests(input_api, output_api, directory, files_to_check=None):
    get_calls.append((directory, files_to_check))
    return ['fake_cmd']

  def fake_run_tests(tests):
    run_calls.append(tests)
    return sentinel_result

  mock_input = _MakeMockInput(files, local_path=local_path, no_diffs=no_diffs)
  mock_input.canned_checks.GetUnitTestsInDirectory = fake_get_tests
  mock_input.RunTests = fake_run_tests
  result = module.CheckUserActionPresubmitTests(mock_input, MockOutputApi())
  return result, sentinel_result, get_calls, run_calls


class _StrictReadFile(MockAffectedFile):
  """MockAffectedFile that raises if disallowed content reads occur."""

  def __init__(
    self,
    local_path,
    new_contents,
    old_contents=None,
    action='A',
    forbid_old=False,
    forbid_new=False,
  ):
    super().__init__(
      local_path, new_contents, old_contents=old_contents, action=action
    )
    self._forbid_old = forbid_old
    self._forbid_new = forbid_new

  def OldContents(self):
    if self._forbid_old:
      raise RuntimeError(f'Unexpected OldContents() on {self.LocalPath()}')
    return super().OldContents()

  def NewContents(self):
    if self._forbid_new:
      raise RuntimeError(f'Unexpected NewContents() on {self.LocalPath()}')
    return super().NewContents()


class UserActionPresubmitTest(unittest.TestCase):
  def testNoDiffsReturnsEmptyWithoutReadingFiles(self):
    files = [
      _StrictReadFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.MissingAction");'],
        action='M',
        forbid_old=True,
        forbid_new=True,
      ),
    ]
    results = PRESUBMIT.CheckUserActions(
      _MakeMockInput(files, no_diffs=True), MockOutputApi()
    )
    self.assertEqual([], results)

  def testUnrelatedBinaryAndNonLocalFilesSkipUnneededReads(self):
    files = [
      _StrictReadFile(
        'chrome/browser/hub/icon.png',
        [],
        action='M',
        forbid_old=True,
        forbid_new=True,
      ),
      _StrictReadFile(
        'chrome/browser/hub/BUILD.gn',
        ['# edit'],
        action='M',
        forbid_old=True,
        forbid_new=True,
      ),
      _StrictReadFile(
        'chrome/browser/hub/DeletedUnitTest.java',
        [],
        action='D',
        forbid_old=True,
        forbid_new=True,
      ),
      _StrictReadFile(
        'chrome/browser/hub/AddedHelper.java',
        ['class AddedHelper {}'],
        action='A',
        forbid_old=True,
      ),
      _StrictReadFile(
        'chrome/browser/hub/ModifiedNoAction.java',
        ['class ModifiedNoAction {}'],
        action='M',
        forbid_old=True,
      ),
      _StrictReadFile(
        'chrome/browser/hub/res/values/strings.xml',
        ['<resources/>'],
        action='M',
        forbid_old=True,
        forbid_new=True,
      ),
      _StrictReadFile(
        'chrome/browser/hub/res/layout/new_bar.xml',
        ['<LinearLayout/>'],
        action='A',
        forbid_old=True,
      ),
      _StrictReadFile(
        'chrome/browser/hub/res/layout/modified_bar.xml',
        ['<LinearLayout/>'],
        action='M',
        forbid_old=True,
      ),
      _StrictReadFile(
        'chrome/browser/other/Unrelated.java',
        ['RecordUserAction.record("Other.Missing");'],
        action='M',
        forbid_old=True,
        forbid_new=True,
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testNonLocalAndSiblingPrefixFilesAreIgnored(self):
    files = [
      MockAffectedFile(
        'chrome/browser/other/Other.java',
        ['RecordUserAction.record("Other.Missing");'],
        action='A',
      ),
      MockAffectedFile(
        'chrome/browser/hub_extra/Sibling.java',
        ['RecordUserAction.record("HubExtra.Missing");'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, _BASE_ACTIONS_XML, _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testRepoRootPresubmitLocalPathMatchesAllFiles(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.MissingAction");'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, _BASE_ACTIONS_XML, _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(
      _MakeMockInput(files, local_path=_REPO_ROOT), MockOutputApi()
    )
    self.assertEqual(1, len(results))
    self.assertIn('Hub.MissingAction', results[0].items[0])

  def testNormalizeUnixPathHandlesDotAndDotfiles(self):
    normalize = user_action_presubmit._NormalizeUnixPath
    self.assertEqual('.', normalize('.'))
    self.assertEqual('chrome/browser/hub', normalize('./chrome/browser/hub'))
    self.assertEqual(
      'chrome/browser/hub', normalize('././chrome\\browser\\hub')
    )
    self.assertEqual('.hidden/file.java', normalize('.hidden/file.java'))
    self.assertEqual('.hidden/file.java', normalize('./.hidden/file.java'))

  def testOldContentsRuntimeErrorDegradesToNotify(self):
    files = [
      _StrictReadFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.NewAction");'],
        action='M',
        forbid_old=True,
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertEqual('notify', results[0].type)
    self.assertIsInstance(results[0], MockOutputApi.PresubmitNotifyResult)
    self.assertIn('failed to read old contents', results[0].message)

  def testActionsXmlNotParsedWhenNoLocalLiteralsAdded(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubRefactor.java',
        ['// Comment edit only.'],
        action='A',
      ),
      _StrictReadFile(
        _ACTIONS_XML,
        ['<malformed'],
        action='M',
        forbid_old=True,
        forbid_new=True,
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testMissingActionCheckedAgainstOnDiskActionsXmlWhenUnmodified(self):
    read_paths = []

    def fake_read_file(path):
      read_paths.append(path)
      return '\n'.join(_BASE_ACTIONS_XML)

    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.MissingAction");'],
        action='A',
      ),
    ]
    mock_input = _MakeMockInput(files)
    mock_input.ReadFile = fake_read_file
    results = PRESUBMIT.CheckUserActions(mock_input, MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertIsInstance(results[0], MockOutputApi.PresubmitPromptOrNotify)
    self.assertIn('Hub.MissingAction', results[0].items[0])
    self.assertEqual(1, len(read_paths))
    self.assertTrue(read_paths[0].endswith(_ACTIONS_XML))

  def testOldActionsXmlNotParsedWhenNoLocalLiteralMatches(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.MissingAction");'],
        action='A',
      ),
      _StrictReadFile(
        _ACTIONS_XML,
        _BASE_ACTIONS_XML,
        action='M',
        forbid_old=True,
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertIsInstance(results[0], MockOutputApi.PresubmitPromptOrNotify)
    self.assertIn('Hub.MissingAction', results[0].items[0])

  def testUnreadableOldActionsXmlStillRunsRegistrationCheck(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        [
          'RecordUserAction.record("Hub.MissingAction");',
          'RecordUserAction.record("Hub.ExistingAction");',
        ],
        action='A',
      ),
      _StrictReadFile(
        _ACTIONS_XML,
        _BASE_ACTIONS_XML,
        action='M',
        forbid_old=True,
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(2, len(results))
    self.assertIsInstance(results[0], MockOutputApi.PresubmitPromptOrNotify)
    self.assertIn('Hub.MissingAction', results[0].items[0])
    self.assertIsInstance(results[1], MockOutputApi.PresubmitNotifyResult)
    self.assertIn('failed to read old', results[1].message)

  def testUnreadableOldActionsXmlSkipsButtonMetricNotice(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/java/res/layout/hub_bar.xml',
        ['<Button android:id="@+id/new_btn" />'],
        action='A',
      ),
      _StrictReadFile(
        _ACTIONS_XML,
        _BASE_ACTIONS_XML,
        action='M',
        forbid_old=True,
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertIsInstance(results[0], MockOutputApi.PresubmitNotifyResult)
    self.assertIn(
      'Skipped User Action and button metric checks: failed to read old',
      results[0].message,
    )

  def testMalformedActionsXmlNotifiesWithoutError(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.NewAction");'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, ['<malformed'], _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertEqual('notify', results[0].type)
    self.assertIsInstance(results[0], MockOutputApi.PresubmitNotifyResult)
    self.assertIn('failed to parse', results[0].message)

  def testNewJavaActionMissingFromActionsXmlPromptsOrNotifies(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.MissingAction");'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, _BASE_ACTIONS_XML, _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertEqual('promptOrNotify', results[0].type)
    self.assertIsInstance(results[0], MockOutputApi.PresubmitPromptOrNotify)
    self.assertIn('Hub.MissingAction', results[0].items[0])

  def testMultilineJavaActionLiteralDetected(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        [
          'RecordUserAction.record(',
          '    "Hub.MultilineAction" // trailing comment',
          ');',
        ],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, _BASE_ACTIONS_XML, _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertIsInstance(results[0], MockOutputApi.PresubmitPromptOrNotify)
    self.assertIn('Hub.MultilineAction', results[0].items[0])

  def testStringsWithCommentTokensDoNotSwallowProductionCode(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        [
          'String mime = "image/*";',
          'RecordUserAction.record("Hub.AfterMime");',
          '/* Next block comment */',
          'doWork(); // RecordUserAction.record("Hub.InlineComment");',
        ],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, _BASE_ACTIONS_XML, _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertEqual(
      ['chrome/browser/hub/HubFoo.java: "Hub.AfterMime"'], results[0].items
    )

  def testActionWithMatchingActionsXmlAndUserActionTesterPasses(self):
    new_actions_xml = _ActionsXmlWithExtra(
      [
        '<action name="Hub.NewButtonClicked">',
        '  <owner>dev@chromium.org</owner>',
        '  <description>New button clicked.</description>',
        '</action>',
      ]
    )
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.NewButtonClicked");'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, new_actions_xml, _BASE_ACTIONS_XML),
      _MakeModifiedFile(
        'chrome/browser/hub/HubFooUnitTest.java',
        [
          'UserActionTester mActionTester = new UserActionTester();',
          'assertEquals(1, mActionTester.getActionCount('
          '"Hub.NewButtonClicked"));',
        ],
        ['UserActionTester mActionTester = new UserActionTester();'],
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testExistingActionNotFlaggedWhenActionsXmlHasUnrelatedEdit(self):
    new_actions_xml = _ActionsXmlWithExtra(
      [
        '<action name="Hub.UnrelatedNewAction">',
        '  <owner>dev@chromium.org</owner>',
        '  <description>Unrelated.</description>',
        '</action>',
      ]
    )
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.ExistingAction");'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, new_actions_xml, _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testEmptyOldActionsXmlDoesNotTreatExistingActionsAsAdded(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.ExistingAction");'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, _BASE_ACTIONS_XML, []),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testExistingTestAssertionCountUnchangedStillNotifies(self):
    new_actions_xml = _ActionsXmlWithExtra(
      [
        '<action name="Hub.UntestedAction">',
        '  <owner>dev@chromium.org</owner>',
        '  <description>Untested action.</description>',
        '</action>',
      ]
    )
    test_lines = [
      'UserActionTester tester = new UserActionTester();',
      'assertEquals(1, tester.getActionCount("Hub.UntestedAction"));',
    ]
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.UntestedAction");'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, new_actions_xml, _BASE_ACTIONS_XML),
      _MakeModifiedFile(
        'chrome/browser/hub/HubFooUnitTest.java', test_lines, test_lines
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertEqual(['Hub.UntestedAction'], results[0].items)

  def testTestHelpersUnderJavatestsAndJunitTreatedAsTests(self):
    new_actions_xml = _ActionsXmlWithExtra(
      [
        '<action name="Hub.HelperTestedAction">',
        '  <owner>dev@chromium.org</owner>',
        '  <description>Tested in helper.</description>',
        '</action>',
      ]
    )
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.HelperTestedAction");'],
        action='A',
      ),
      MockAffectedFile(
        'chrome/browser/hub/javatests/src/HubRobot.java',
        ['RecordUserAction.record("Hub.FakeTestOnlyAction");'],
        action='A',
      ),
      MockAffectedFile(
        'chrome/browser/hub/junit/src/HubActionAssertHelper.java',
        [
          'UserActionTester tester = new UserActionTester();',
          'assertEquals(1, tester.getActionCount("Hub.HelperTestedAction"));',
        ],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, new_actions_xml, _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testVariantExpandedActionPassesRegistrationAndTestChecks(self):
    new_actions_xml = _ActionsXmlWithExtra(
      [
        '<action name="Hub.{Pane}.Opened">',
        '  <owner>dev@chromium.org</owner>',
        '  <description>Opened pane.</description>',
        '  <token key="Pane">',
        '    <variant name="History" summary="History pane"/>',
        '  </token>',
        '</action>',
      ]
    )
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.History.Opened");'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, new_actions_xml, _BASE_ACTIONS_XML),
      MockAffectedFile(
        'chrome/browser/hub/HubFooTests.java',
        [
          'UserActionTester tester = new UserActionTester();',
          'assertEquals(1, tester.getActionCount("Hub.History.Opened"));',
        ],
        action='A',
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testNewVariantOnExistingActionWithoutUserActionTesterNotifies(self):
    old_actions_xml = _ActionsXmlWithExtra(
      [
        '<action name="Hub.{Pane}.Opened">',
        '  <owner>dev@chromium.org</owner>',
        '  <description>Opened pane.</description>',
        '  <token key="Pane">',
        '    <variant name="History" summary="History pane"/>',
        '  </token>',
        '</action>',
      ]
    )
    new_actions_xml = _ActionsXmlWithExtra(
      [
        '<action name="Hub.{Pane}.Opened">',
        '  <owner>dev@chromium.org</owner>',
        '  <description>Opened pane.</description>',
        '  <token key="Pane">',
        '    <variant name="History" summary="History pane"/>',
        '    <variant name="TabGroups" summary="Tab groups pane"/>',
        '  </token>',
        '</action>',
      ]
    )
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.TabGroups.Opened");'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, new_actions_xml, old_actions_xml),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertEqual('notify', results[0].type)
    self.assertIsInstance(results[0], MockOutputApi.PresubmitNotifyResult)
    self.assertEqual(['Hub.TabGroups.Opened'], results[0].items)

  def testNewActionsXmlWithoutUserActionTesterNotifies(self):
    new_actions_xml = _ActionsXmlWithExtra(
      [
        '<action name="Hub.UntestedAction">',
        '  <owner>dev@chromium.org</owner>',
        '  <description>Untested action.</description>',
        '</action>',
      ]
    )
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['RecordUserAction.record("Hub.UntestedAction");'],
        action='A',
      ),
      _MakeModifiedFile(
        'chrome/browser/hub/HubFooUnitTest.java',
        ['String label = "Hub.UntestedAction";'],
        ['// old'],
      ),
      _MakeModifiedFile(_ACTIONS_XML, new_actions_xml, _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertEqual('notify', results[0].type)
    self.assertIsInstance(results[0], MockOutputApi.PresubmitNotifyResult)
    self.assertEqual(['Hub.UntestedAction'], results[0].items)

  def testDynamicConcatenationAndCommentsIgnored(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        [
          '// RecordUserAction.record("Hub.CommentedOut");',
          '/* RecordUserAction.record("Hub.BlockCommented"); */',
          'RecordUserAction.record("Hub." + suffix);',
        ],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, _BASE_ACTIONS_XML, _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testActionsXmlParseErrorStillRunsButtonCheck(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['mButton.setOnClickListener(this::onClick);'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, ['<malformed'], _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(2, len(results))
    self.assertIn('failed to parse', results[0].message)
    self.assertIn('click binding (+1)', results[1].items[0])

  def testNewXmlButtonWithoutMetricNotifies(self):
    files = [
      _MakeModifiedFile(
        'chrome/browser/hub/internal/android/res/layout/hub_foo.xml',
        [
          '<LinearLayout>',
          '  <ImageButton android:id="@+id/foo_action" />',
          '  <org.chromium.ui.widget.ButtonCompat'
          ' tools:text="Next >" android:id="@id/save_cta" />',
          '  <Button android:text="OK" />',
          '  <ImageView android:id="@+id/custom_bar_button" />',
          '  <FrameLayout android:id="@+id/foo_button_container" />',
          '  <!-- <Button android:id="@+id/ignored_button" /> -->',
          '</LinearLayout>',
        ],
        ['<LinearLayout>', '</LinearLayout>'],
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertEqual('notify', results[0].type)
    self.assertIsInstance(results[0], MockOutputApi.PresubmitNotifyResult)
    joined = '\n'.join(results[0].items)
    self.assertIn('@+id/foo_action', joined)
    self.assertIn('@+id/save_cta', joined)
    self.assertIn('<Button>', joined)
    self.assertIn('@+id/custom_bar_button', joined)
    self.assertNotIn('foo_button_container', joined)
    self.assertNotIn('ignored_button', joined)

  def testNewClickPropertyKeyAndSetterBindingsNotify(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        [
          'WritableObjectPropertyKey<Callback<View>> ON_PRESS_CALLBACK ='
          ' new WritableObjectPropertyKey<>();',
          'ReadableObjectPropertyKey<Runnable> ON_CLOSE_CLICK ='
          ' new ReadableObjectPropertyKey<>();',
          'mFooButton.setOnClickListener(v -> doFoo());',
          'mFooButton.setClickCallback(this::onTap);',
          'new DelegateButtonData.Builder(d).setOnPress(this::onTap);',
          'mModel.with(ActionProperties.ON_CLOSE_CLICK, this::onTap);',
        ],
        action='A',
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertEqual('notify', results[0].type)
    self.assertIsInstance(results[0], MockOutputApi.PresubmitNotifyResult)
    joined = '\n'.join(results[0].items)
    self.assertIn('click property ON_PRESS_CALLBACK', joined)
    self.assertIn('click property ON_CLOSE_CLICK', joined)
    self.assertIn('click binding (+4)', joined)

  def testLongNonClickGenericPropertyKeyDoesNotBacktrack(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubPaneHostProperties.java',
        [
          'WritableObjectPropertyKey<'
          'HubPaneHostView.InteractiveElementChecker>'
          ' INTERACTIVE_ELEMENT_CHECKER = new WritableObjectPropertyKey<>();',
          'WritableObjectPropertyKey<'
          'MessageCardView.ServiceDismissActionProvider<@MessageType Integer>>'
          ' MESSAGE_SERVICE_DISMISS_ACTION_PROVIDER ='
          ' new WritableObjectPropertyKey<>();',
        ],
        action='A',
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testSharedClickKeyNameAcrossFilesNotCancelled(self):
    existing = [
      'WritableObjectPropertyKey<Runnable> ON_PRESS_CALLBACK ='
      ' new WritableObjectPropertyKey<>();',
    ]
    files = [
      _MakeModifiedFile(
        'chrome/browser/hub/ExistingProperties.java',
        existing + ['// comment'],
        existing,
      ),
      MockAffectedFile(
        'chrome/browser/hub/NewCardProperties.java', existing, action='A'
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertEqual(
      [
        'chrome/browser/hub/NewCardProperties.java: click property'
        ' ON_PRESS_CALLBACK'
      ],
      results[0].items,
    )

  def testNullClickListenerTeardownAndDisabledButtonIgnored(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        [
          'mFooButton.setOnClickListener(null);',
          'mFooButton.setClickCallback(\n    null // teardown\n);',
          'mModel.set(ActionProperties.ON_PRESS_CALLBACK, null);',
          'new DelegateButtonData.Builder(d).build();',
        ],
        action='A',
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testReplacingExistingClickListenerDoesNotNotify(self):
    files = [
      _MakeModifiedFile(
        'chrome/browser/hub/HubFoo.java',
        ['mFooButton.setOnClickListener(this::newHandler);'],
        ['mFooButton.setOnClickListener(this::oldHandler);'],
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testLocalRefactorOutOfModifiedFileOffsetsButtonAndMetricCounts(self):
    move_files = [
      _MakeModifiedFile(
        'chrome/browser/hub/OldHub.java',
        ['class OldHub {}'],
        ['mButton.setOnClickListener(this::onClick);'],
      ),
      MockAffectedFile(
        'chrome/browser/hub/NewHub.java',
        ['mButton.setOnClickListener(this::onClick);'],
        action='A',
      ),
      _MakeModifiedFile(
        'chrome/browser/hub/res/layout/old_bar.xml',
        ['<LinearLayout/>'],
        [
          '<LinearLayout>',
          '  <ImageButton android:id="@+id/moved_btn" />',
          '</LinearLayout>',
        ],
      ),
      MockAffectedFile(
        'chrome/browser/hub/res/layout/new_bar.xml',
        [
          '<LinearLayout>',
          '  <ImageButton android:id="@+id/moved_btn" />',
          '</LinearLayout>',
        ],
        action='A',
      ),
    ]
    self.assertEqual(
      [],
      PRESUBMIT.CheckUserActions(_MakeMockInput(move_files), MockOutputApi()),
    )

    unchanged_metric = [
      'RecordHistogram.recordBooleanHistogram("Android.Hub.Old", true);'
    ]
    masked_files = [
      _MakeModifiedFile(
        'chrome/browser/hub/ExistingMetrics.java',
        unchanged_metric + ['// comment edit'],
        unchanged_metric,
      ),
      MockAffectedFile(
        'chrome/browser/hub/NewHub.java',
        ['mButton.setOnClickListener(this::onClick);'],
        action='A',
      ),
    ]
    results = PRESUBMIT.CheckUserActions(
      _MakeMockInput(masked_files), MockOutputApi()
    )
    self.assertEqual(1, len(results))
    self.assertIn('click binding (+1)', results[0].items[0])

  def testModifiedNonLocalFilesDoNotCancelNewButtonsAndCountMetrics(self):
    other_xml = ['<LinearLayout><Button android:text="OK" /></LinearLayout>']
    other_java = ['mOther.setOnClickListener(this::onOther);']
    files = [
      _MakeModifiedFile(
        'chrome/browser/other/res/layout/other.xml',
        other_xml + ['<!-- tweak -->'],
        other_xml,
      ),
      _MakeModifiedFile(
        'chrome/browser/other/Other.java',
        other_java + ['// tweak'],
        other_java,
      ),
      MockAffectedFile(
        'chrome/browser/hub/res/layout/hub_new.xml',
        ['<LinearLayout><Button android:text="Save" /></LinearLayout>'],
        action='A',
      ),
      MockAffectedFile(
        'chrome/browser/hub/HubNew.java',
        ['mButton.setOnClickListener(this::onSave);'],
        action='A',
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    joined = '\n'.join(results[0].items)
    self.assertIn('layout button <Button>', joined)
    self.assertIn('click binding (+1)', joined)

    with_helper_metric = [
      MockAffectedFile(
        'chrome/browser/hub/HubNew.java',
        ['mButton.setOnClickListener(this::onSave);'],
        action='A',
      ),
      _MakeModifiedFile(
        'chrome/browser/tab_ui/TabUiMetricsHelper.java',
        ['RecordHistogram.recordBooleanHistogram("Android.Hub.Save", true);'],
        ['class TabUiMetricsHelper {}'],
      ),
    ]
    self.assertEqual(
      [],
      PRESUBMIT.CheckUserActions(
        _MakeMockInput(with_helper_metric), MockOutputApi()
      ),
    )

  def testModularizationFileMoveDoesNotNotify(self):
    layout = [
      '<LinearLayout>',
      '  <ImageButton android:id="@+id/moved_button" />',
      '</LinearLayout>',
    ]
    java = [
      'mButton.setOnClickListener(this::onClick);',
      'RecordUserAction.record("Hub.ExistingAction");',
    ]
    files = [
      MockAffectedFile(
        'chrome/browser/tab_ui/android/java/res/layout/moved.xml',
        [],
        old_contents=layout,
        action='D',
      ),
      MockAffectedFile(
        'chrome/browser/hub/internal/android/res/layout/moved.xml',
        layout,
        action='A',
      ),
      MockAffectedFile(
        'chrome/browser/tab_ui/android/java/src/Moved.java',
        [],
        old_contents=java,
        action='D',
      ),
      MockAffectedFile(
        'chrome/browser/hub/internal/android/java/src/Moved.java',
        java,
        action='A',
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testNewButtonWithHistogramMetricOrHelperCallPasses(self):
    for metric_call in (
      'RecordHistogram.recordEnumeratedHistogram("Android.Hub.Foo", 1, 2);',
      'TabUiMetricsHelper.recordSelectionEditorActionMetrics(1);',
      'BrowserUiUtils.recordModuleClickHistogram(1);',
      'RecordUserAction.record("Hub." + suffix);',
    ):
      files = [
        MockAffectedFile(
          'chrome/browser/hub/HubFoo.java',
          ['mButton.setOnClickListener(v -> {', f'  {metric_call}', '});'],
          action='A',
        ),
      ]
      results = PRESUBMIT.CheckUserActions(
        _MakeMockInput(files), MockOutputApi()
      )
      self.assertEqual([], results, f'Failed for {metric_call}')

  def testNewButtonWithHistogramXmlSkipsActionsXmlRead(self):
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['mButton.setOnClickListener(this::onClick);'],
        action='A',
      ),
      _MakeModifiedFile(
        'tools/metrics/histograms/metadata/android/histograms.xml',
        ['<histogram name="Android.Hub.Foo"/>'],
        [],
      ),
      _StrictReadFile(
        _ACTIONS_XML,
        ['<malformed'],
        action='M',
        forbid_old=True,
        forbid_new=True,
      ),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testNewButtonWithAddedActionsXmlPasses(self):
    new_actions_xml = _ActionsXmlWithExtra(
      [
        '<action name="Hub.DynamicAction">',
        '  <owner>dev@chromium.org</owner>',
        '  <description>Recorded via helper.</description>',
        '</action>',
      ]
    )
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['mButton.setOnClickListener(this::onClick);'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, new_actions_xml, _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testNewButtonWithNonAdditiveActionsXmlEditStillNotifies(self):
    edited_xml = [
      line.replace('Existing Hub action.', 'Updated description.')
      for line in _BASE_ACTIONS_XML
    ]
    files = [
      MockAffectedFile(
        'chrome/browser/hub/HubFoo.java',
        ['mButton.setOnClickListener(this::onClick);'],
        action='A',
      ),
      _MakeModifiedFile(_ACTIONS_XML, edited_xml, _BASE_ACTIONS_XML),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual(1, len(results))
    self.assertIn('click binding (+1)', results[0].items[0])

  def testMovedActionLiteralDoesNotTriggerCheck(self):
    java = ['RecordUserAction.record("Hub.MovedAction");']
    files = [
      MockAffectedFile(
        'chrome/browser/tab_ui/OldHubFoo.java',
        [],
        old_contents=java,
        action='D',
      ),
      MockAffectedFile('chrome/browser/hub/NewHubFoo.java', java, action='A'),
    ]
    results = PRESUBMIT.CheckUserActions(_MakeMockInput(files), MockOutputApi())
    self.assertEqual([], results)

  def testUserActionPresubmitTestsRunsWhenHelperAloneChanges(self):
    helper_file = MockAffectedFile(
      'chrome/browser/hub/user_action_presubmit.py', ['# edit'], action='M'
    )
    result, sentinel, get_calls, run_calls = _RunPresubmitTestsCheck(
      PRESUBMIT, [helper_file]
    )
    self.assertEqual(sentinel, result)
    self.assertEqual(
      [(os.path.normpath(_HUB_DIR), [r'^PRESUBMIT_test\.py$'])], get_calls
    )
    self.assertEqual([['fake_cmd']], run_calls)

    # Skips on --all / no_diffs.
    result, _, get_calls, _ = _RunPresubmitTestsCheck(
      PRESUBMIT, [helper_file], no_diffs=True
    )
    self.assertEqual([], result)
    self.assertEqual([], get_calls)

    # Skips when PRESUBMIT.py, PRESUBMIT_test.py, or a nested file changes,
    # or when the helper is deleted.
    for case_files in (
      [
        helper_file,
        MockAffectedFile(
          'chrome/browser/hub/PRESUBMIT.py', ['# edit'], action='M'
        ),
      ],
      [
        helper_file,
        MockAffectedFile(
          'chrome/browser/hub/PRESUBMIT_test.py', ['# edit'], action='M'
        ),
      ],
      [
        MockAffectedFile(
          'chrome/browser/hub/user_action_presubmit.py', [], action='D'
        ),
      ],
      [
        MockAffectedFile(
          'chrome/browser/hub/sub/user_action_presubmit.py',
          ['# edit'],
          action='M',
        ),
      ],
    ):
      result, _, get_calls, _ = _RunPresubmitTestsCheck(PRESUBMIT, case_files)
      self.assertEqual([], result)
      self.assertEqual([], get_calls)

  def testTabUiWrappersRunPresubmitTestsWithoutDoubleRunning(self):
    tab_ui_path = 'chrome/browser/tab_ui/PRESUBMIT.py'
    features_path = 'chrome/android/features/tab_ui/PRESUBMIT.py'
    for module, local_dir, rel_path in (
      (_TAB_UI_PRESUBMIT, _TAB_UI_DIR, tab_ui_path),
      (_FEATURES_TAB_UI_PRESUBMIT, _FEATURES_TAB_UI_DIR, features_path),
    ):
      result, sentinel, get_calls, run_calls = _RunPresubmitTestsCheck(
        module,
        [MockAffectedFile(rel_path, ['# edit'], action='M')],
        local_path=local_dir,
      )
      self.assertEqual(sentinel, result)
      self.assertEqual(
        [(os.path.normpath(_HUB_DIR), [r'^PRESUBMIT_test\.py$'])], get_calls
      )
      self.assertEqual([['fake_cmd']], run_calls)

      for skip_files in (
        [
          MockAffectedFile(
            'chrome/browser/tab_ui/Foo.java', ['class Foo {}'], action='M'
          )
        ],
        [
          MockAffectedFile(rel_path, ['# edit'], action='M'),
          MockAffectedFile(
            'chrome/browser/hub/user_action_presubmit.py',
            ['# edit'],
            action='M',
          ),
        ],
        [
          MockAffectedFile(rel_path, ['# edit'], action='M'),
          MockAffectedFile(
            'chrome/browser/hub/PRESUBMIT_test.py', ['# edit'], action='M'
          ),
        ],
        [MockAffectedFile(rel_path, [], action='D')],
      ):
        result, _, get_calls, _ = _RunPresubmitTestsCheck(
          module, skip_files, local_path=local_dir
        )
        self.assertEqual([], result)
        self.assertEqual([], get_calls)

    both_wrappers = [
      MockAffectedFile(tab_ui_path, ['# edit'], action='M'),
      MockAffectedFile(features_path, ['# edit'], action='M'),
    ]
    res_features, sentinel_features, get_features, _ = _RunPresubmitTestsCheck(
      _FEATURES_TAB_UI_PRESUBMIT,
      both_wrappers,
      local_path=_FEATURES_TAB_UI_DIR,
    )
    res_tab_ui, _, get_tab_ui, _ = _RunPresubmitTestsCheck(
      _TAB_UI_PRESUBMIT, both_wrappers, local_path=_TAB_UI_DIR
    )
    self.assertEqual(sentinel_features, res_features)
    self.assertEqual(1, len(get_features))
    self.assertEqual([], res_tab_ui)
    self.assertEqual([], get_tab_ui)

  def testTabUiWrapperCheckUserActionsFlagsNewButton(self):
    files = [
      MockAffectedFile(
        'chrome/browser/tab_ui/android/java/src/TabUiFoo.java',
        ['mButton.setOnClickListener(this::onClick);'],
        action='A',
      ),
    ]
    results = _TAB_UI_PRESUBMIT.CheckUserActions(
      _MakeMockInput(files, local_path=_TAB_UI_DIR), MockOutputApi()
    )
    self.assertEqual(1, len(results))
    self.assertIsInstance(results[0], MockOutputApi.PresubmitNotifyResult)
    self.assertIn('click binding (+1)', results[0].items[0])

  def testNewSurfaceEnumEntryNotifiesAndIgnoresSentinels(self):
    enum_path = (
      'chrome/android/features/tab_ui/java/src/org/chromium/chrome/browser/'
      'tasks/tab_management/TabActionButtonData.java'
    )
    files = [
      _MakeModifiedFile(
        enum_path,
        [
          'public @interface TabActionButtonType {',
          '  int CLOSE = 0;',
          '  int ARCHIVE = 4;',
          '  int DEPRECATED_OLD = 5;',
          '  int FOR_TESTING = 6;',
          '  int COUNT = 7;',
          '}',
        ],
        [
          'public @interface TabActionButtonType {',
          '  int CLOSE = 0;',
          '}',
        ],
      ),
    ]
    results = _FEATURES_TAB_UI_PRESUBMIT.CheckUserActions(
      _MakeMockInput(files, local_path=_FEATURES_TAB_UI_DIR), MockOutputApi()
    )
    self.assertEqual(1, len(results))
    self.assertEqual('notify', results[0].type)
    self.assertIsInstance(results[0], MockOutputApi.PresubmitNotifyResult)
    self.assertEqual(
      [f'{enum_path}: TabActionButtonType.ARCHIVE'], results[0].items
    )

  def testMultipleTargetEnumsInSameFileAndJavaEnumMethods(self):
    path = 'chrome/browser/hub/DualEnums.java'
    files = [
      _MakeModifiedFile(
        path,
        [
          'public @interface FirstEnum {',
          '  int A = 0;',
          '  @Deprecated int B = 1;',
          '}',
          'public enum SecondEnum {',
          '  X("}") {',
          '    void ignored() {}',
          '  },',
          '  Y("}", IGNORED_ARG);',
          '  public static final int A = 1, IGNORED_STATIC = 2;',
          '  void helper() {',
          '    int IGNORED_LOCAL = 3;',
          '  }',
          '}',
          'public enum InlineEnum { P, Q, R; }',
        ],
        [
          'public @interface FirstEnum {',
          '  int A = 0;',
          '}',
          'public enum SecondEnum {',
          '  X("}") {',
          '    void ignored() {}',
          '  };',
          '}',
          'public enum InlineEnum { P, Q; }',
        ],
      ),
    ]
    results = user_action_presubmit.CheckUserActions(
      _MakeMockInput(files),
      MockOutputApi(),
      target_enums=(
        (path, 'FirstEnum'),
        (path, 'SecondEnum'),
        (path, 'InlineEnum'),
      ),
    )
    self.assertEqual(1, len(results))
    self.assertEqual(
      [
        f'{path}: FirstEnum.B',
        f'{path}: InlineEnum.R',
        f'{path}: SecondEnum.Y',
      ],
      results[0].items,
    )

  def testNewSurfaceEnumWithEnumsXmlUpdatePasses(self):
    enum_path = (
      'chrome/android/features/tab_ui/java/src/org/chromium/chrome/browser/'
      'tasks/tab_management/TabActionButtonData.java'
    )
    files = [
      _MakeModifiedFile(
        enum_path,
        [
          'public @interface TabActionButtonType {',
          '  int CLOSE = 0;',
          '  int ARCHIVE = 4;',
          '}',
        ],
        [
          'public @interface TabActionButtonType {',
          '  int CLOSE = 0;',
          '}',
        ],
      ),
      _MakeModifiedFile(
        'tools/metrics/histograms/metadata/android/enums.xml',
        ['<int value="4" label="Archive"/>'],
        [],
      ),
    ]
    results = _FEATURES_TAB_UI_PRESUBMIT.CheckUserActions(
      _MakeMockInput(files, local_path=_FEATURES_TAB_UI_DIR), MockOutputApi()
    )
    self.assertEqual([], results)

  def testTabActionButtonDataTriggersOnNonNullAndIgnoresNullListener(self):
    null_files = [
      MockAffectedFile(
        'chrome/android/features/tab_ui/java/src/PinBadge.java',
        [
          'new TabActionButtonData('
          'TabActionButtonType.PIN, /* tabActionListener= */ null);',
        ],
        action='A',
      ),
    ]
    self.assertEqual(
      [],
      _FEATURES_TAB_UI_PRESUBMIT.CheckUserActions(
        _MakeMockInput(null_files, local_path=_FEATURES_TAB_UI_DIR),
        MockOutputApi(),
      ),
    )

    clickable_files = [
      MockAffectedFile(
        'chrome/android/features/tab_ui/java/src/Foo.java',
        ['new TabActionButtonData(TabActionButtonType.CLOSE, handler);'],
        action='A',
      ),
    ]
    results = _FEATURES_TAB_UI_PRESUBMIT.CheckUserActions(
      _MakeMockInput(clickable_files, local_path=_FEATURES_TAB_UI_DIR),
      MockOutputApi(),
    )
    self.assertEqual(1, len(results))
    self.assertIn('click binding (+1)', results[0].items[0])

  def testFeaturesTabUiTargetEnumFilesExistOnDisk(self):
    for rel_path, enum_name in _FEATURES_TAB_UI_PRESUBMIT._TARGET_ENUMS:
      self.assertTrue(
        rel_path.startswith('chrome/android/features/tab_ui/'),
        f'Target enum must live under wrapper directory: {rel_path}',
      )
      abs_path = os.path.join(_REPO_ROOT, rel_path)
      self.assertTrue(
        os.path.isfile(abs_path),
        f'Target enum file moved or deleted: {rel_path}',
      )
      with open(abs_path, 'r', encoding='utf-8') as f:
        cleaned = user_action_presubmit._StripCodeComments(f.read())
        entries = user_action_presubmit._ExtractEnumEntries(cleaned, enum_name)
      self.assertTrue(
        entries,
        f'Enum {enum_name} not found in {rel_path}',
      )

  def testDeletedOrRemovedTargetEnumNotifies(self):
    enum_path = (
      'chrome/android/features/tab_ui/java/src/org/chromium/chrome/browser/'
      'tasks/tab_management/TabSwitcherMessageManager.java'
    )
    deleted_files = [
      _StrictReadFile(
        enum_path,
        [],
        action='D',
        forbid_old=True,
        forbid_new=True,
      ),
      _StrictReadFile(
        'chrome/browser/tab_ui/Moved.java',
        ['class Moved {}'],
        action='A',
        forbid_old=True,
        forbid_new=True,
      ),
    ]
    results = _FEATURES_TAB_UI_PRESUBMIT.CheckUserActions(
      _MakeMockInput(deleted_files, local_path=_FEATURES_TAB_UI_DIR),
      MockOutputApi(),
    )
    self.assertEqual(1, len(results))
    self.assertEqual('notify', results[0].type)
    self.assertIn(
      'chrome/android/features/tab_ui/PRESUBMIT.py', results[0].message
    )
    self.assertEqual([f'{enum_path}: MessageType'], results[0].items)

    removed_symbol_files = [
      _MakeModifiedFile(
        enum_path,
        ['class TabSwitcherMessageManager {}'],
        ['@interface MessageType { int PROMO = 0; }'],
      ),
      MockAffectedFile(
        'chrome/android/features/tab_ui/java/res/layout/new_btn.xml',
        ['<Button android:id="@+id/new_btn" />'],
        action='A',
      ),
    ]
    results = _FEATURES_TAB_UI_PRESUBMIT.CheckUserActions(
      _MakeMockInput(removed_symbol_files, local_path=_FEATURES_TAB_UI_DIR),
      MockOutputApi(),
    )
    self.assertEqual(2, len(results))
    self.assertEqual([f'{enum_path}: MessageType'], results[0].items)
    self.assertIn('@+id/new_btn', results[1].items[0])

    # Phase 1 and Phase 2 read errors both preserve missing_target_enums.
    phase1_error_files = [
      _StrictReadFile(
        enum_path,
        ['RecordUserAction.record("TabUi.NewAction");'],
        action='M',
        forbid_old=True,
      ),
    ]
    results = _FEATURES_TAB_UI_PRESUBMIT.CheckUserActions(
      _MakeMockInput(phase1_error_files, local_path=_FEATURES_TAB_UI_DIR),
      MockOutputApi(),
    )
    self.assertEqual(2, len(results))
    self.assertEqual([f'{enum_path}: MessageType'], results[0].items)
    self.assertIn('failed to read old contents', results[1].message)

    phase2_error_files = [
      MockAffectedFile(enum_path, [], action='D'),
      MockAffectedFile(
        'chrome/android/features/tab_ui/java/src/NewBtn.java',
        ['view.setOnClickListener(this::onClick);'],
        action='A',
      ),
      _StrictReadFile(
        'chrome/browser/other/Unrelated.java',
        ['class Unrelated {}'],
        action='M',
        forbid_old=True,
      ),
    ]
    results = _FEATURES_TAB_UI_PRESUBMIT.CheckUserActions(
      _MakeMockInput(phase2_error_files, local_path=_FEATURES_TAB_UI_DIR),
      MockOutputApi(),
    )
    self.assertEqual(2, len(results))
    self.assertEqual([f'{enum_path}: MessageType'], results[0].items)
    self.assertIn('failed to read old contents', results[1].message)

  def testMovingOrExtractingWatchedSurfaceEnumDoesNotFalsePositive(self):
    enum_body = [
      'public @interface MessageType {',
      '  int PROMO = 0;',
      '  int ARCHIVE = 1;',
      '}',
    ]
    moved_path = (
      'chrome/browser/tab_ui/android/java/src/org/chromium/chrome/browser/'
      'tab_ui/MessageType.java'
    )
    move_files = [
      MockAffectedFile(
        'chrome/android/features/tab_ui/java/src/OldMessageType.java',
        [],
        old_contents=enum_body,
        action='D',
      ),
      MockAffectedFile(moved_path, enum_body, action='A'),
    ]
    self.assertEqual(
      [],
      user_action_presubmit.CheckUserActions(
        _MakeMockInput(move_files, local_path=_TAB_UI_DIR),
        MockOutputApi(),
        target_enums=((moved_path, 'MessageType'),),
      ),
    )

    extract_files = [
      _MakeModifiedFile(
        'chrome/browser/tab_ui/android/java/src/Manager.java',
        ['view.setOnClickListener(this::onClick);'],
        ['view.setOnClickListener(this::onClick);'] + enum_body,
      ),
      MockAffectedFile(
        moved_path,
        enum_body[:-1] + ['  int BRAND_NEW = 2;', '}'],
        action='A',
      ),
    ]
    results = user_action_presubmit.CheckUserActions(
      _MakeMockInput(extract_files, local_path=_TAB_UI_DIR),
      MockOutputApi(),
      target_enums=((moved_path, 'MessageType'),),
    )
    self.assertEqual(1, len(results))
    self.assertEqual([f'{moved_path}: MessageType.BRAND_NEW'], results[0].items)

  def testModularizationMoveBetweenTabUiDirectoriesDoesNotNotify(self):
    layout = [
      '<LinearLayout>',
      '  <ImageButton android:id="@+id/moved_button" />',
      '</LinearLayout>',
    ]
    files = [
      MockAffectedFile(
        'chrome/android/features/tab_ui/java/res/layout/moved.xml',
        [],
        old_contents=layout,
        action='D',
      ),
      MockAffectedFile(
        'chrome/browser/tab_ui/android/java/res/layout/moved.xml',
        layout,
        action='A',
      ),
    ]
    results = _TAB_UI_PRESUBMIT.CheckUserActions(
      _MakeMockInput(files, local_path=_TAB_UI_DIR), MockOutputApi()
    )
    self.assertEqual([], results)


if __name__ == '__main__':
  unittest.main()
