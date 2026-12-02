#!/usr/bin/env python3
# Copyright 2012 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Tests for checkdeps."""

import contextlib
import gc
import io
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import weakref


import builddeps
import checkdeps
import results


def _write(path, text):
  with open(path, 'w', encoding='utf-8') as f:
    f.write(text)


class CheckDepsTest(unittest.TestCase):
  def setUp(self):
    self.deps_checker = checkdeps.DepsChecker(
      being_tested=True,
      base_directory=os.path.join(os.path.dirname(__file__), '..', '..'),
    )

  def ImplTestRegularCheckDepsRun(self, ignore_temp_rules, skip_tests):
    self.deps_checker._ignore_temp_rules = ignore_temp_rules
    self.deps_checker._skip_tests = skip_tests
    self.deps_checker.CheckDirectory(
      os.path.join(
        self.deps_checker.base_directory, 'buildtools/checkdeps/testdata'
      )
    )

    problems = self.deps_checker.results_formatter.GetResults()

    def VerifySubstringsInProblems(key_path, substrings_in_sequence):
      """Finds the problem in |problems| that contains |key_path|,
      then verifies that each of |substrings_in_sequence| occurs in
      that problem, in the order they appear in
      |substrings_in_sequence|.
      """
      found = False
      key_path = os.path.normpath(key_path)
      for problem in problems:
        index = problem.find(key_path)
        if index != -1:
          if substrings_in_sequence is None:
            self.fail(
              f'Expected no problems for {key_path}, but found: {problem}'
            )

          for substring in substrings_in_sequence:
            index = problem.find(substring, index + 1)
            self.assertTrue(index != -1, '%s in %s' % (substring, problem))
          found = True
          break
      if not found and substrings_in_sequence is not None:
        self.fail('Found no problem for file %s' % key_path)

    def VerifyNoProblems(key_path):
      VerifySubstringsInProblems(key_path, None)

    if ignore_temp_rules:
      VerifySubstringsInProblems(
        'testdata/allowed/test.h',
        [
          '-buildtools/checkdeps/testdata/disallowed',
          'temporarily_allowed.h',
          '-third_party/explicitly_disallowed',
          'Because of no rule applying',
        ],
      )
    else:
      VerifySubstringsInProblems(
        'testdata/allowed/test.h',
        [
          '-buildtools/checkdeps/testdata/disallowed',
          '-third_party/explicitly_disallowed',
          'Because of no rule applying',
        ],
      )

    VerifySubstringsInProblems(
      'testdata/disallowed/test.h',
      [
        '-third_party/explicitly_disallowed',
        'Because of no rule applying',
        'Because of no rule applying',
      ],
    )
    VerifySubstringsInProblems(
      'disallowed/allowed/test.h',
      [
        '-third_party/explicitly_disallowed',
        'Because of no rule applying',
        'Because of no rule applying',
      ],
    )
    VerifySubstringsInProblems(
      'testdata/noparent/test.h',
      ['allowed/bad.h', 'Because of no rule applying'],
    )
    VerifySubstringsInProblems(
      'testdata/requires_review_users/usage.cc',
      [
        'testdata/requires_review/sub/foo.h"',
        'requires_review/sub", which is marked',
      ],
    )
    VerifyNoProblems('requires_review_users/sub/includes_okay/usage.cc')
    VerifySubstringsInProblems(
      'requires_review_users/sub/includes_only_sub/usage.cc',
      [
        'testdata/requires_review/sub/foo.h"',
        'requires_review/sub", which is',
        'testdata/requires_review/sub/inherited/foo.h"',
        'testdata/requires_review/sub/sub/inherited/bar.h"',
        'requires_review/sub/sub", which is',
      ],
    )

    if skip_tests:
      VerifyNoProblems('allowed/not_a_test.cc')
    else:
      VerifySubstringsInProblems(
        'allowed/not_a_test.cc', ['-buildtools/checkdeps/testdata/disallowed']
      )

  def testRegularCheckDepsRun(self):
    self.ImplTestRegularCheckDepsRun(False, False)

  def testRegularCheckDepsRunIgnoringTempRules(self):
    self.ImplTestRegularCheckDepsRun(True, False)

  def testRegularCheckDepsRunSkipTests(self):
    self.ImplTestRegularCheckDepsRun(False, True)

  def testRegularCheckDepsRunIgnoringTempRulesSkipTests(self):
    self.ImplTestRegularCheckDepsRun(True, True)

  def CountViolations(self, ignore_temp_rules):
    self.deps_checker._ignore_temp_rules = ignore_temp_rules
    self.deps_checker.results_formatter = results.CountViolationsFormatter()
    self.deps_checker.CheckDirectory(
      os.path.join(
        self.deps_checker.base_directory, 'buildtools/checkdeps/testdata'
      )
    )
    return self.deps_checker.results_formatter.GetResults()

  def testCountViolations(self):
    self.assertEqual('16', self.CountViolations(False))

  def testCountViolationsIgnoringTempRules(self):
    self.assertEqual('17', self.CountViolations(True))

  def testCountViolationsWithRelativePath(self):
    self.deps_checker.results_formatter = results.CountViolationsFormatter()
    self.deps_checker.CheckDirectory(
      os.path.join('buildtools', 'checkdeps', 'testdata', 'allowed')
    )
    self.assertEqual('5', self.deps_checker.results_formatter.GetResults())

  def testTempRulesGenerator(self):
    self.deps_checker.results_formatter = results.TemporaryRulesFormatter()
    self.deps_checker.CheckDirectory(
      os.path.join(
        self.deps_checker.base_directory,
        'buildtools/checkdeps/testdata/allowed',
      )
    )
    temp_rules = self.deps_checker.results_formatter.GetResults()
    expected = [
      '  "!/does_not_exist.h",',
      '  "!buildtools/checkdeps/testdata/disallowed/bad.h",',
      '  "!buildtools/checkdeps/testdata/disallowed/teststuff/bad.h",',
      '  "!third_party/explicitly_disallowed/bad.h",',
      '  "!third_party/no_rule/bad.h",',
    ]
    self.assertEqual(expected, temp_rules)

  @unittest.skipIf(
    os.getcwd().startswith('/google/cog/cloud'), "Skip if not git"
  )
  def testBadBaseDirectoryNotCheckoutRoot(self):
    # This assumes git. It's not a valid test if buildtools is fetched via svn.
    with self.assertRaises(builddeps.DepsBuilderError):
      checkdeps.DepsChecker(
        being_tested=True, base_directory=os.path.dirname(__file__)
      )

  def testCheckAddedIncludesAllGood(self):
    problems = self.deps_checker.CheckAddedCppIncludes(
      [
        [
          'buildtools/checkdeps/testdata/allowed/test.cc',
          [
            '#include "buildtools/checkdeps/testdata/allowed/good.h"',
            '#include "buildtools/checkdeps/testdata/disallowed/allowed/good.h"',
          ],
        ]
      ]
    )
    self.assertFalse(problems)

  def testSpecificIncludeRulesMatchWholeFilename(self):
    # testdata/allowed/DEPS has a specific rule for ".*_unittest\\.cc".
    include = (
      '#include "buildtools/checkdeps/testdata/disallowed/teststuff/a.h"'
    )
    problems = self.deps_checker.CheckAddedCppIncludes(
      [['buildtools/checkdeps/testdata/allowed/foo_unittest.cc', [include]]]
    )
    self.assertFalse(problems)
    # The regular expression must match the whole file name, not just a prefix.
    problems = self.deps_checker.CheckAddedCppIncludes(
      [['buildtools/checkdeps/testdata/allowed/foo_unittest.cc.h', [include]]]
    )
    self.assertTrue(problems)

  def testCheckAddedIncludesManyGarbageLines(self):
    garbage_lines = ["My name is Sam%d\n" % num for num in range(50)]
    problems = self.deps_checker.CheckAddedCppIncludes(
      [['buildtools/checkdeps/testdata/allowed/test.cc', garbage_lines]]
    )
    self.assertFalse(problems)

  def testCheckAddedIncludesNoRule(self):
    problems = self.deps_checker.CheckAddedCppIncludes(
      [
        [
          'buildtools/checkdeps/testdata/allowed/test.cc',
          ['#include "no_rule_for_this/nogood.h"'],
        ]
      ]
    )
    self.assertTrue(problems)

  def testCheckAddedIncludesSkippedDirectory(self):
    problems = self.deps_checker.CheckAddedCppIncludes(
      [
        [
          'buildtools/checkdeps/testdata/disallowed/allowed/skipped/test.cc',
          ['#include "whatever/whocares.h"'],
        ]
      ]
    )
    self.assertFalse(problems)

  def testCheckAddedIncludesTempAllowed(self):
    problems = self.deps_checker.CheckAddedCppIncludes(
      [
        [
          'buildtools/checkdeps/testdata/allowed/test.cc',
          [
            '#include "buildtools/checkdeps/testdata/disallowed/'
            'temporarily_allowed.h"'
          ],
        ]
      ]
    )
    self.assertTrue(problems)

  def testCopyIsDeep(self):
    # Regression test for a bug where we were making shallow copies of
    # Rules objects and therefore all Rules objects shared the same
    # dictionary for specific rules.
    #
    # The first pair should bring in a rule from testdata/allowed/DEPS
    # into that global dictionary that allows the
    # temp_allowed_for_tests.h file to be included in files ending
    # with _unittest.cc, and the second pair should completely fail
    # once the bug is fixed, but succeed (with a temporary allowance)
    # if the bug is in place.
    problems = self.deps_checker.CheckAddedCppIncludes(
      [
        [
          'buildtools/checkdeps/testdata/allowed/test.cc',
          [
            '#include "buildtools/checkdeps/testdata/disallowed/'
            'temporarily_allowed.h"'
          ],
        ],
        [
          'buildtools/checkdeps/testdata/disallowed/foo_unittest.cc',
          [
            '#include "buildtools/checkdeps/testdata/bongo/'
            'temp_allowed_for_tests.h"'
          ],
        ],
      ]
    )
    # With the bug in place, there would be two problems reported, and
    # the second would be for foo_unittest.cc.
    self.assertTrue(len(problems) == 1)
    self.assertTrue(problems[0][0].endswith('/test.cc'))

  def testTraversalIsOrdered(self):
    dirs_traversed = []
    for rules, filenames in self.deps_checker.GetAllRulesAndFiles(
      dir_name='buildtools'
    ):
      self.assertEqual(type(filenames), list)
      self.assertEqual(filenames, sorted(filenames))
      if filenames:
        dir_names = set(os.path.dirname(file) for file in filenames)
        self.assertEqual(1, len(dir_names))
        dirs_traversed.append(dir_names.pop())
    self.assertEqual(dirs_traversed, sorted(dirs_traversed))

  def testCheckPartialImportsAreAllowed(self):
    problems = self.deps_checker.CheckAddedProtoImports(
      [
        [
          'buildtools/checkdeps/testdata/test.proto',
          ['import "no_rule_for_this/nogood.proto"'],
        ]
      ]
    )
    self.assertFalse(problems)

  def testCheckAddedFullPathImportsAllowed(self):
    problems = self.deps_checker.CheckAddedProtoImports(
      [
        [
          'buildtools/checkdeps/testdata/test.proto',
          [
            'import "buildtools/checkdeps/testdata/allowed/good.proto"',
            'import "buildtools/checkdeps/testdata/disallowed/'
            'sub_folder/good.proto"',
          ],
        ]
      ]
    )
    self.assertFalse(problems)

  def testCheckAddedFullPathImportsDisallowed(self):
    problems = self.deps_checker.CheckAddedProtoImports(
      [
        [
          'buildtools/checkdeps/testdata/test.proto',
          ['import "buildtools/checkdeps/testdata/disallowed/bad.proto"'],
        ]
      ]
    )
    self.assertTrue(problems)

  def testCheckAddedFullPathImportsManyGarbageLines(self):
    garbage_lines = ["My name is Sam%d\n" % num for num in range(50)]
    problems = self.deps_checker.CheckAddedProtoImports(
      [['buildtools/checkdeps/testdata/test.proto', garbage_lines]]
    )
    self.assertFalse(problems)

  def testCheckAddedIncludesNoRuleFullPath(self):
    problems = self.deps_checker.CheckAddedProtoImports(
      [
        [
          'buildtools/checkdeps/testdata/test.proto',
          ['import "tools/some.proto"'],
        ]
      ]
    )
    self.assertTrue(problems)

  def testCheckResolveDotDot(self):
    # The CppChecker disallows unknown files by default, so if we don't
    # resolve properly this will be forbidden.
    problems = self.deps_checker.CheckAddedCppIncludes(
      [
        [
          os.path.join(
            self.deps_checker.base_directory,
            'buildtools/checkdeps/testdata/allowed/test.cc',
          ),
          ['#include "../../testdata/allowed/test.h"'],
        ]
      ]
    )
    self.assertFalse(problems)

    # The ProtoChecker allows unknown files by default, so if we don't
    # resolve properly this will be allowed.
    problems = self.deps_checker.CheckAddedProtoImports(
      [
        [
          os.path.join(
            self.deps_checker.base_directory,
            'buildtools/checkdeps/testdata/test.proto',
          ),
          ['import "../testdata/disallowed/test.proto"'],
        ]
      ]
    )
    self.assertTrue(problems)

  def testRequiresReviewCacheNotPoisoned(self):
    # Non-canonical includes such as "dir/" or "dir/." resolve to the parent of
    # "dir" after normpath() + dirname(), so they must not populate the
    # per-directory review cache under "dir" and hide later violations.
    usage_cc = 'buildtools/checkdeps/testdata/requires_review_users/usage.cc'
    sub_dir = 'buildtools/checkdeps/testdata/requires_review/sub'
    for bad_prefix, target in (
      (f'{sub_dir}/', f'{sub_dir}/foo.h'),
      (f'{sub_dir}/.', f'{sub_dir}/foo.h'),
      (f'{sub_dir}//', f'{sub_dir}//foo.h'),
    ):
      checker = checkdeps.DepsChecker(
        being_tested=True, base_directory=self.deps_checker.base_directory
      )
      problems = checker.CheckAddedCppIncludes(
        [[usage_cc, [f'#include "{bad_prefix}"', f'#include "{target}"']]]
      )
      self.assertEqual(1, len(problems), msg=bad_prefix)
      self.assertIn('requires_review/sub', problems[0][2])

    self.assertEqual(
      sub_dir,
      self.deps_checker.FindFirstAncestorThatRequiresReview(
        f'./{sub_dir}/foo.h'
      ),
    )

  def testDepsBuilderIsGarbageCollected(self):
    checker = checkdeps.DepsChecker(
      being_tested=True, base_directory=self.deps_checker.base_directory
    )
    checker.CheckDirectory(
      os.path.join(checker.base_directory, 'buildtools/checkdeps/testdata')
    )
    ref = weakref.ref(checker)
    del checker
    gc.collect()
    self.assertIsNone(ref())

  def testRulePrecedence(self):
    # The most recently added rule wins: a directory's own rules beat the
    # ones it inherits, whichever names the longer path.
    with tempfile.TemporaryDirectory() as temp_dir:
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      os.makedirs(os.path.join(temp_dir, 'child'))
      _write(
        os.path.join(temp_dir, 'DEPS'),
        'include_rules = ["+foo/sub", "-bar", "-baz"]\n'
        'specific_include_rules = {\n'
        '  r".*_unittest\\.cc": ["+qux", "-quux"],\n'
        '}\n',
      )
      _write(
        os.path.join(temp_dir, 'child', 'DEPS'),
        'include_rules = ["-foo", "+bar/sub", "+baz"]\n'
        'specific_include_rules = {\n'
        '  r".*_unittest\\.cc": ["-qux", "+quux"],\n'
        '}\n',
      )
      checker = checkdeps.DepsChecker(base_directory=temp_dir)

      def IsAllowed(file_path, include_path):
        return not checker.CheckAddedCppIncludes(
          [[file_path, [f'#include "{include_path}"']]]
        )

      # General rules. A shorter path in the child overrides a longer one in
      # the parent, and the other way around.
      self.assertTrue(IsAllowed('a.cc', 'foo/sub/x.h'))
      self.assertFalse(IsAllowed('child/a.cc', 'foo/sub/x.h'))
      self.assertFalse(IsAllowed('a.cc', 'bar/sub/x.h'))
      self.assertTrue(IsAllowed('child/a.cc', 'bar/sub/x.h'))
      self.assertFalse(IsAllowed('child/a.cc', 'bar/x.h'))
      self.assertFalse(IsAllowed('a.cc', 'baz/x.h'))
      self.assertTrue(IsAllowed('child/a.cc', 'baz/x.h'))

      # Specific rules for the same regular expression in parent and child.
      self.assertTrue(IsAllowed('a_unittest.cc', 'qux/x.h'))
      self.assertFalse(IsAllowed('child/a_unittest.cc', 'qux/x.h'))
      self.assertFalse(IsAllowed('a_unittest.cc', 'quux/x.h'))
      self.assertTrue(IsAllowed('child/a_unittest.cc', 'quux/x.h'))
      # They do not apply to other files.
      self.assertFalse(IsAllowed('child/a.cc', 'quux/x.h'))

  def testSyntaxWarningIsError(self):
    import sys

    syntax_warning_dir = os.path.join(
      self.deps_checker.base_directory,
      'buildtools',
      'checkdeps',
      'testdata',
      'syntax_warning',
    )
    with self.assertRaises(builddeps.DepsBuilderError) as ctx:
      self.deps_checker._ParseDeps(syntax_warning_dir)
    err_msg = str(ctx.exception)
    self.assertIn(os.path.join(syntax_warning_dir, 'DEPS') + ':2:', err_msg)
    self.assertIn('invalid escape sequence', err_msg)
    self.assertIn('use \\\\. or a raw string', err_msg)

    with tempfile.TemporaryDirectory() as temp_dir:
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      deps_path = os.path.join(temp_dir, 'DEPS')
      _write(
        deps_path,
        'specific_include_rules = {".*_unittest\\.cc": ["+foo"]}\n',
      )

      script_path = os.path.join(
        self.deps_checker.base_directory,
        'buildtools',
        'checkdeps',
        'checkdeps.py',
      )

      for extra_args in ([], ['--suppress-syntax-warnings']):
        res = subprocess.run(
          [sys.executable, script_path, '--root', temp_dir] + extra_args,
          capture_output=True,
          text=True,
        )
        self.assertNotEqual(0, res.returncode)
        combined_output = res.stdout + res.stderr
        # checkdeps reports normcase'd paths (lowercase drive letter on
        # Windows), so compare case-insensitively.
        self.assertIn(
          os.path.normcase(deps_path) + ':1:',
          os.path.normcase(combined_output),
        )
        self.assertIn('invalid escape sequence', combined_output)
        self.assertIn('use \\\\. or a raw string', combined_output)

  def testCheckAddedJavaImports(self):
    with tempfile.TemporaryDirectory() as temp_dir:
      # Set up a temporary git repository with DEPS rules allowing `+allowed`
      # and disallowing `-disallowed`.
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      _write(
        os.path.join(temp_dir, 'DEPS'),
        'include_rules = ["+allowed", "-disallowed"]\n',
      )
      os.makedirs(os.path.join(temp_dir, 'allowed'))
      os.makedirs(os.path.join(temp_dir, 'disallowed'))
      os.makedirs(os.path.join(temp_dir, 'foo'))
      allowed_java = os.path.join(temp_dir, 'allowed', 'Good.java')
      disallowed_java = os.path.join(temp_dir, 'disallowed', 'Bad.java')
      foo_java = os.path.join(temp_dir, 'foo', 'Foo.java')
      _write(
        allowed_java, 'package org.chromium.allowed;\npublic class Good {}\n'
      )
      _write(
        disallowed_java,
        'package org.chromium.disallowed;\npublic class Bad {}\n',
      )
      _write(foo_java, 'package org.chromium.foo;\npublic class Foo {}\n')
      subprocess.check_call(
        [
          'git',
          '-C',
          temp_dir,
          'add',
          'DEPS',
          'allowed/Good.java',
          'disallowed/Bad.java',
          'foo/Foo.java',
        ]
      )

      checker = checkdeps.DepsChecker(base_directory=temp_dir)

      # Scenario 1: Importing a git-tracked class (including nested classes and
      # static members) from an allowed directory (exercises the `git ls-files`
      # + `target_filenames` fast path).
      self.assertFalse(
        checker.CheckAddedJavaImports(
          [
            [
              foo_java,
              [
                'import org.chromium.allowed.Good;',
                'import org.chromium.allowed.Good.Nested;',
                'import static org.chromium.allowed.Good.SOME_CONST;',
                'import static org.chromium.allowed.Good.Nested.someMethod;',
              ],
            ]
          ]
        )
      )

      # Scenario 2: Importing a git-tracked class (direct, nested, or static
      # member) from a disallowed directory reports a DEPS violation with the
      # resolved top-level file path.
      problems = checker.CheckAddedJavaImports(
        [
          [
            foo_java,
            [
              'import org.chromium.disallowed.Bad;',
              'import org.chromium.disallowed.Bad.Nested;',
              'import static org.chromium.disallowed.Bad.SOME_CONST;',
              'import static org.chromium.disallowed.Bad.Nested.*;',
            ],
          ]
        ]
      )
      self.assertEqual(4, len(problems))
      for problem in problems:
        self.assertIn('disallowed/Bad.java', problem[2])

      # Scenario 3: An untracked file included in `added_imports` (not yet in
      # `git ls-files`) is still prescanned via the `added_imports` supplement.
      untracked_bad = os.path.join(temp_dir, 'disallowed', 'UntrackedBad.java')
      _write(
        untracked_bad,
        'package org.chromium.disallowed;\npublic class UntrackedBad {}\n',
      )
      problems = checker.CheckAddedJavaImports(
        [
          [untracked_bad, ['import org.chromium.allowed.Good;']],
          [foo_java, ['import org.chromium.disallowed.UntrackedBad;']],
        ]
      )
      self.assertEqual(1, len(problems))
      self.assertIn('disallowed/UntrackedBad.java', problems[0][2])

      # Scenario 4: Classes inside a git subrepository declared in `.gitmodules`
      # (e.g. `clank/` or `components/*/internal`) are discovered and checked.
      subrepo_dir = os.path.join(temp_dir, 'disallowed', 'subrepo')
      os.makedirs(subrepo_dir)
      subprocess.check_call(['git', 'init', '-q', subrepo_dir])
      subrepo_bad = os.path.join(subrepo_dir, 'SubBad.java')
      _write(
        subrepo_bad,
        'package org.chromium.disallowed;\npublic class SubBad {}\n',
      )
      subprocess.check_call(['git', '-C', subrepo_dir, 'add', 'SubBad.java'])
      _write(
        os.path.join(temp_dir, '.gitmodules'),
        '[submodule "disallowed/subrepo"]\n\tpath = disallowed/subrepo\n',
      )
      problems = checker.CheckAddedJavaImports(
        [[foo_java, ['import org.chromium.disallowed.SubBad;']]]
      )
      self.assertEqual(1, len(problems))
      self.assertIn('disallowed/subrepo/SubBad.java', problems[0][2])

      # Scenario 5: Non-git fallback (`os.walk` with `target_filenames`
      # filtering) when `.git` is absent (e.g. Cog). Rename `.git` to a hidden
      # directory rather than calling `shutil.rmtree` directly because `.git`
      # object files are read-only on Windows (`TemporaryDirectory` resets
      # permissions on cleanup).
      os.rename(
        os.path.join(temp_dir, '.git'), os.path.join(temp_dir, '.git_disabled')
      )
      self.assertFalse(
        checker.CheckAddedJavaImports(
          [[foo_java, ['import org.chromium.allowed.Good;']]]
        )
      )
      problems = checker.CheckAddedJavaImports(
        [[foo_java, ['import org.chromium.disallowed.Bad;']]]
      )
      self.assertEqual(1, len(problems))
      self.assertIn('disallowed/Bad.java', problems[0][2])

  def testStartDirectoryWithTrailingSeparator(self):
    # A trailing separator must not turn the check into a no-op.
    with tempfile.TemporaryDirectory() as temp_dir:
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      os.makedirs(os.path.join(temp_dir, 'sub'))
      _write(os.path.join(temp_dir, 'DEPS'), 'include_rules = ["-bad"]\n')
      _write(os.path.join(temp_dir, 'a.cc'), '#include "bad/x.h"\n')
      _write(os.path.join(temp_dir, 'sub', 'b.cc'), '#include "bad/y.h"\n')
      subprocess.check_call(['git', '-C', temp_dir, 'add', '.'])

      def Check(start_dir):
        checker = checkdeps.DepsChecker(base_directory=temp_dir)
        checker.CheckDirectory(start_dir)
        return checker.results_formatter.GetResults()

      sub_dir = os.path.join(temp_dir, 'sub')
      self.assertEqual(2, len(Check(temp_dir)))
      self.assertEqual(Check(temp_dir), Check(temp_dir + os.sep))
      self.assertEqual(1, len(Check(sub_dir)))
      self.assertEqual(Check(sub_dir), Check(sub_dir + os.sep))

  def testGitQuotedNonAsciiPaths(self):
    # git ls-files without -z quotes paths containing non-ASCII bytes, which
    # would corrupt directory names and skip checking those directories.
    with tempfile.TemporaryDirectory() as temp_dir:
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      # Make git quote non-ASCII paths, as it does by default.
      subprocess.check_call(
        ['git', '-C', temp_dir, 'config', 'core.quotepath', 'true']
      )
      non_ascii_dir = os.path.join(temp_dir, 'dir_\u03b1')
      os.makedirs(non_ascii_dir)
      _write(
        os.path.join(temp_dir, 'DEPS'),
        '# UTF-8 comment: \u03b1\ninclude_rules = ["-bad"]\n',
      )
      _write(os.path.join(non_ascii_dir, 'a.cc'), '#include "bad/x.h"\n')
      subprocess.check_call(['git', '-C', temp_dir, 'add', '.'])

      checker = checkdeps.DepsChecker(base_directory=temp_dir)
      checker.CheckDirectory(temp_dir)
      problems = checker.results_formatter.GetResults()
      self.assertEqual(1, len(problems))
      self.assertIn('dir_\u03b1', problems[0])

  def _AssertNestedExtraRepos(self):
    # An extra_repos entry under an untracked intermediate directory must still
    # be reached when walking from base_directory or that intermediate dir.
    with tempfile.TemporaryDirectory() as temp_dir:
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      _write(os.path.join(temp_dir, 'DEPS'), 'include_rules = ["-bad"]\n')
      subprocess.check_call(['git', '-C', temp_dir, 'add', 'DEPS'])

      nested_repo = os.path.join(temp_dir, 'sub', 'nested')
      os.makedirs(nested_repo)
      subprocess.check_call(['git', 'init', '-q', nested_repo])
      _write(os.path.join(nested_repo, 'a.cc'), '#include "bad/x.h"\n')
      subprocess.check_call(['git', '-C', nested_repo, 'add', 'a.cc'])

      untracked_dir = os.path.join(temp_dir, 'untracked')
      os.makedirs(untracked_dir)
      _write(os.path.join(untracked_dir, 'b.cc'), '#include "bad/y.h"\n')

      for start in (temp_dir, os.path.join(temp_dir, 'sub'), nested_repo):
        checker = checkdeps.DepsChecker(
          base_directory=temp_dir, extra_repos=['sub/nested']
        )
        checker.CheckDirectory(start)
        self.assertEqual(
          1, len(checker.results_formatter.GetResults()), msg=start
        )

      checker = checkdeps.DepsChecker(
        base_directory=temp_dir, extra_repos=['sub/nested']
      )
      checker.CheckDirectory(untracked_dir)
      self.assertEqual([], checker.results_formatter.GetResults())

  def testNestedExtraRepos(self):
    self._AssertNestedExtraRepos()

  def testNestedExtraReposInParallel(self):
    with mock.patch.object(checkdeps, '_PARALLEL_FILE_THRESHOLD', 1):
      self._AssertNestedExtraRepos()

  def testSourceFilesAreCounted(self):
    # The parallel check splits up the work by source file count. With no
    # files counted, every tree would silently stay serial.
    with tempfile.TemporaryDirectory() as temp_dir:
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      for name in ('a.cc', 'b.h', 'c.java', 'd.proto', 'e.txt'):
        _write(os.path.join(temp_dir, name), '')
      subprocess.check_call(['git', '-C', temp_dir, 'add', '.'])
      checker = checkdeps.DepsChecker(base_directory=temp_dir)
      checker._EnsureGitSourceDirectories()
      base_norm = builddeps.NormalizePath(checker.base_directory)
      self.assertEqual(4, checker._git_source_directories[base_norm][1])

  def testParallelMatchesSerial(self):
    # Verify that the parallel path produces identical results and
    # deterministic ordering compared to the serial path across DEPS features
    # (general/specific rules, temp rules, review requirements, noparent,
    # skip_child_includes, #if 0 blocks, relative ../ includes, and .proto).
    with tempfile.TemporaryDirectory() as temp_dir:
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      _write(
        os.path.join(temp_dir, 'DEPS'),
        'include_rules = ["+base", "-forbidden", "!temp_ok"]\n'
        'skip_child_includes = ["skipped_dir"]\n',
      )
      os.makedirs(os.path.join(temp_dir, 'base'))
      os.makedirs(os.path.join(temp_dir, 'forbidden'))
      os.makedirs(os.path.join(temp_dir, 'temp_ok'))
      os.makedirs(os.path.join(temp_dir, 'review_req', 'sub'))
      _write(
        os.path.join(temp_dir, 'review_req', 'DEPS'),
        'new_usages_require_review = True\n',
      )
      os.makedirs(os.path.join(temp_dir, 'skipped_dir'))
      _write(
        os.path.join(temp_dir, 'skipped_dir', 'bad.cc'),
        '#include "forbidden/x.h"\n',
      )
      os.makedirs(os.path.join(temp_dir, 'noparent_dir'))
      _write(
        os.path.join(temp_dir, 'noparent_dir', 'DEPS'),
        'noparent = True\ninclude_rules = ["+temp_ok"]\n',
      )
      _write(
        os.path.join(temp_dir, 'noparent_dir', 'a.cc'),
        '#include "base/ok.h"\n#include "temp_ok/t.h"\n',
      )
      for d in range(8):
        sub = os.path.join(temp_dir, f'pkg_{d:02d}')
        os.makedirs(sub)
        if d % 2 == 0:
          _write(
            os.path.join(sub, 'DEPS'),
            'include_rules = ["+review_req"]\n'
            'specific_include_rules = {r".*_unittest\\.cc": ["+forbidden"]}\n',
          )
        for i in range(6):
          if i == 0:
            name = 'f_00_unittest.cc'
            content = (
              '#include "base/ok.h"\n'
              '#if 0\n'
              '#include "forbidden/ignored.h"\n'
              '#if 1\n'
              '#include "forbidden/nested.h"\n'
              '#endif\n'
              '#endif\n'
              '#include "forbidden/bad.h"\n'
            )
          elif i == 1:
            name = 'f_01.proto'
            content = 'import "base/a.proto";\nimport "forbidden/b.proto";\n'
          else:
            name = f'f_{i:02d}.cc'
            content = (
              '#include "base/ok.h"\n'
              '#include "forbidden/bad.h"\n'
              '#include "temp_ok/t.h"\n'
              '#include "review_req/sub/r.h"\n'
              '#include "../forbidden/rel.h"\n'
            )
          _write(os.path.join(sub, name), content)
      subprocess.check_call(['git', '-C', temp_dir, 'add', '.'])

      for ignore_temp in (False, True):
        serial_res, parallel_res = [], []
        # Serial, then in worker processes with a trailing separator.
        for threshold, start, res in (
          (10**9, temp_dir, serial_res),
          (1, temp_dir + os.sep, parallel_res),
        ):
          with mock.patch.object(
            checkdeps, '_PARALLEL_FILE_THRESHOLD', threshold
          ):
            checker = checkdeps.DepsChecker(
              base_directory=temp_dir, ignore_temp_rules=ignore_temp
            )
            checker.CheckDirectory(start)
          res.extend(checker.results_formatter.GetResults())
        self.assertTrue(serial_res)
        self.assertEqual(serial_res, parallel_res)

  def testWorkersWithRestoredSysPath(self):
    # PRESUBMIT.py imports checkdeps by temporarily appending its directory to
    # sys.path and restoring sys.path right after. Spawned workers must still
    # be able to import checkdeps when CheckDirectory() runs later.
    checkdeps_dir = os.path.dirname(os.path.abspath(__file__))
    with tempfile.TemporaryDirectory() as temp_dir:
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      _write(os.path.join(temp_dir, 'DEPS'), 'include_rules = ["-bad"]\n')
      for i in range(4):
        _write(os.path.join(temp_dir, f'f{i}.cc'), '#include "bad/x.h"\n')
      subprocess.check_call(['git', '-C', temp_dir, 'add', '.'])

      script = (
        'import sys\n'
        'orig = list(sys.path)\n'
        'try:\n'
        f'  sys.path.append({checkdeps_dir!r})\n'
        '  import checkdeps\n'
        'finally:\n'
        '  sys.path = orig\n'
        'checkdeps._PARALLEL_FILE_THRESHOLD = 1\n'
        f'c = checkdeps.DepsChecker(base_directory={temp_dir!r})\n'
        f'c.CheckDirectory({temp_dir!r})\n'
        'assert len(c.results_formatter.GetResults()) == 4\n'
      )
      res = subprocess.run(
        [sys.executable, '-c', script],
        cwd=temp_dir,
        capture_output=True,
        text=True,
      )
      self.assertEqual(0, res.returncode, msg=res.stderr)

  _SERIAL_AND_WORKER_THRESHOLDS = (10**9, 1)

  def testMissingStartDirectory(self):
    # A start directory that git tracks but that is gone from the working
    # tree, or replaced by a file, must fail the same way with and without
    # workers rather than workers skipping it and checking nothing.
    with tempfile.TemporaryDirectory() as temp_dir:
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      _write(os.path.join(temp_dir, 'DEPS'), 'include_rules = ["-bad"]\n')
      for name in ('gone', 'file', 'kept'):
        os.makedirs(os.path.join(temp_dir, name))
        _write(os.path.join(temp_dir, name, 'a.cc'), '#include "bad/x.h"\n')
      subprocess.check_call(['git', '-C', temp_dir, 'add', '.'])
      shutil.rmtree(os.path.join(temp_dir, 'gone'))
      shutil.rmtree(os.path.join(temp_dir, 'file'))
      _write(os.path.join(temp_dir, 'file'), 'not a directory\n')

      for threshold in self._SERIAL_AND_WORKER_THRESHOLDS:
        with mock.patch.object(
          checkdeps, '_PARALLEL_FILE_THRESHOLD', threshold
        ):
          for name in ('gone', 'file'):
            checker = checkdeps.DepsChecker(base_directory=temp_dir)
            with self.assertRaises(NotADirectoryError, msg=name):
              checker.CheckDirectory(os.path.join(temp_dir, name))
          # Below the start directory such directories are skipped, as the
          # serial walk never lists them.
          checker = checkdeps.DepsChecker(base_directory=temp_dir)
          checker.CheckDirectory(temp_dir)
          problems = checker.results_formatter.GetResults()
          self.assertEqual(1, len(problems), problems)
          self.assertIn('kept', problems[0])

  def testUnparsableDepsMatchesSerial(self):
    # A DEPS file that does not parse must raise the same DepsBuilderError
    # with and without workers. Workers do not print the error themselves:
    # several may hit the same file, and their output would interleave with
    # the parent's. main() reports it once.
    with tempfile.TemporaryDirectory() as temp_dir:
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      _write(os.path.join(temp_dir, 'DEPS'), 'include_rules = ["-bad"]\n')
      for i in range(4):
        sub = os.path.join(temp_dir, 'dir%d' % i)
        os.makedirs(sub)
        _write(os.path.join(sub, 'a.cc'), '#include "bad/x.h"\n')
      _write(os.path.join(temp_dir, 'dir2', 'DEPS'), 'include_rules = [\n')
      subprocess.check_call(['git', '-C', temp_dir, 'add', '.'])

      messages = []
      for threshold in self._SERIAL_AND_WORKER_THRESHOLDS:
        with mock.patch.object(
          checkdeps, '_PARALLEL_FILE_THRESHOLD', threshold
        ):
          checker = checkdeps.DepsChecker(base_directory=temp_dir)
          stdout = io.StringIO()
          with contextlib.redirect_stdout(stdout):
            with self.assertRaises(builddeps.DepsBuilderError) as cm:
              checker.CheckDirectory(temp_dir)
          # The error is reported by the caller, not printed while parsing.
          self.assertEqual('', stdout.getvalue())
          messages.append(str(cm.exception))
      self.assertEqual(1, len(set(messages)), messages)
      self.assertIn(os.path.join('dir2', 'DEPS'), messages[0])

  def testMainReportsErrorsIdenticallyWithWorkers(self):
    # On the command line, a missing start directory and a DEPS file that
    # does not parse (below the start directory or at the root) each print
    # one line and exit with 1, without a traceback and identically with and
    # without workers.
    checkdeps_dir = os.path.dirname(os.path.abspath(__file__))
    with tempfile.TemporaryDirectory() as temp_dir:
      subprocess.check_call(['git', 'init', '-q', temp_dir])
      _write(os.path.join(temp_dir, 'DEPS'), 'include_rules = ["-bad"]\n')
      for i in range(4):
        sub = os.path.join(temp_dir, 'dir%d' % i)
        os.makedirs(sub)
        _write(os.path.join(sub, 'a.cc'), '#include "bad/x.h"\n')
      subprocess.check_call(['git', '-C', temp_dir, 'add', '.'])
      shutil.rmtree(os.path.join(temp_dir, 'dir3'))
      script = os.path.join(temp_dir, 'run.py')
      _write(
        script,
        'import sys\n'
        'if __name__ == "__main__":\n'
        '  sys.path.insert(0, %r)\n'
        '  import checkdeps\n'
        '  checkdeps._PARALLEL_FILE_THRESHOLD = int(sys.argv[1])\n'
        '  sys.argv = ["checkdeps.py", "--root"] + sys.argv[2:]\n'
        '  sys.exit(checkdeps.main())\n' % checkdeps_dir,
      )

      def Run(*args):
        outputs = []
        for threshold in self._SERIAL_AND_WORKER_THRESHOLDS:
          proc = subprocess.run(
            [sys.executable, script, str(threshold), temp_dir] + list(args),
            capture_output=True,
          )
          outputs.append((proc.returncode, proc.stdout, proc.stderr))
        self.assertEqual(outputs[0], outputs[1])
        return outputs[0]

      returncode, stdout, stderr = Run('dir3')
      self.assertEqual(1, returncode, stderr)
      self.assertEqual(b'', stderr)
      self.assertIn(b'does not exist or is not a directory', stdout)

      _write(os.path.join(temp_dir, 'dir2', 'DEPS'), 'include_rules = [\n')
      returncode, stdout, stderr = Run()
      self.assertEqual(1, returncode, stderr)
      self.assertEqual(b'', stderr)
      self.assertEqual(1, stdout.count(b'Error:'), stdout)
      self.assertIn(b'was never closed', stdout)

      # The root DEPS file is read while creating the DepsChecker.
      _write(os.path.join(temp_dir, 'DEPS'), 'include_rules = [\n')
      returncode, stdout, stderr = Run()
      self.assertEqual(1, returncode, stderr)
      self.assertEqual(b'', stderr)
      self.assertEqual(1, stdout.count(b'Error:'), stdout)
      self.assertIn(b'was never closed', stdout)


if __name__ == '__main__':
  unittest.main()
