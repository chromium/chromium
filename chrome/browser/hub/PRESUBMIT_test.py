#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests for Java User Action presubmit checks."""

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


if __name__ == '__main__':
  unittest.main()
