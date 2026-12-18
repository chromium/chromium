#!/usr/bin/env python3
# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

from . import js_checker
import json
import os
import sys
import unittest
import tempfile


_HERE_PATH = os.path.dirname(__file__)
sys.path.append(os.path.join(_HERE_PATH, '..', '..'))

from PRESUBMIT_test_mocks import MockInputApi, MockOutputApi, MockFile


class JsCheckerEsLintTest(unittest.TestCase):
  def setUp(self):
    self._tmp_files = []

  def tearDown(self):
    for file in self._tmp_files:
      os.remove(file)

  def _runChecks(self, file_contents, file_type):
    tmp_args = {'suffix': '.' + file_type, 'dir': _HERE_PATH, 'delete': False}
    with tempfile.NamedTemporaryFile(**tmp_args) as f:
      tmp_file = f.name
      self._tmp_files.append(tmp_file)
      f.write(file_contents.encode('utf-8'))

    input_api = MockInputApi()
    input_api.files = [MockFile(os.path.abspath(tmp_file), '')]
    input_api.presubmit_local_path = _HERE_PATH

    checker = js_checker.JSChecker(input_api, MockOutputApi())

    outputs = checker.RunEsLintChecks(input_api.AffectedFiles(), format='json')
    if not outputs:
      return []
    output = outputs[0]

    # Extract ESLint's error from the PresubmitError.
    # ESLint's errors are in JSON format.
    return json.loads(output.message)[0].get('messages')

  def _assertError(self, results, rule_id, line):
    self.assertEqual(1, len(results))
    message = results[0]
    self.assertEqual(rule_id, message.get('ruleId'))
    self.assertEqual(line, message.get('line'))

  def testPrimitiveWrappersCheck(self):
    results = self._runChecks('const a = new Number(1);\n', 'js')
    self._assertError(results, 'no-new-wrappers', 1)

    results = self._runChecks(
      '''
    // eslint-disable-next-line @typescript-eslint/no-unused-vars
    const a: number = new Number(1);
''',
      'ts',
    )
    self._assertError(results, 'no-new-wrappers', 3)

  def testTypeScriptEslintPluginCheck(self):
    results = self._runChecks('const a: number = 1;\n', 'ts')
    self._assertError(results, '@typescript-eslint/no-unused-vars', 1)

  def testNoUnnecessaryTemplateLiterals(self):
    results = self._runChecks('export const a: string = `hello`;\n', 'ts')
    self._assertError(results, '@stylistic/quotes', 1)

    results = self._runChecks('export const a: string = ``;\n', 'ts')
    self._assertError(results, '@stylistic/quotes', 1)

    results = self._runChecks('export const a: string = "hello";\n', 'ts')
    self._assertError(results, '@stylistic/quotes', 1)

    results = self._runChecks('export const a = `hello`;\n', 'js')
    self._assertError(results, '@stylistic/quotes', 1)

    results = self._runChecks('export const a: string = `hello ${1}`;\n', 'ts')
    self.assertEqual(0, len(results))

    results = self._runChecks(
      'export const a = html`<div>hello</div>`;\n', 'ts'
    )
    self.assertEqual(0, len(results))

    results = self._runChecks(
      'export const a: string = `line1\nline2`;\n', 'ts'
    )
    self.assertEqual(0, len(results))

  def testMultilineArrowBodyBraces(self):
    results = self._runChecks(
      '''\
export const f = (a: number, b: number) =>
    a +
    b;
''',
      'ts',
    )
    self._assertError(results, 'local/multiline-arrow-body-braces', 2)

    results = self._runChecks(
      '''\
export const f = (a, b) =>
    a +
    b;
''',
      'js',
    )
    self._assertError(results, 'local/multiline-arrow-body-braces', 2)

    results = self._runChecks(
      '''\
export const f = () => ({
  a: 1,
  b: 2,
});
''',
      'ts',
    )
    self._assertError(results, 'local/multiline-arrow-body-braces', 1)

    results = self._runChecks(
      '''\
export const f = (a: number, b: number) => (
    a +
    b
);
''',
      'ts',
    )
    self._assertError(results, 'local/multiline-arrow-body-braces', 2)

    # Single-line object literal return is allowed.
    results = self._runChecks('export const f = () => ({a: 1});\n', 'ts')
    self.assertEqual(0, len(results))

    results = self._runChecks(
      '''\
export const f = (a: number, b: number) => {
  return a +
      b;
};
''',
      'ts',
    )
    self.assertEqual(0, len(results))

    results = self._runChecks(
      '''\
export const f = (a: number) =>
    a + 1;
''',
      'ts',
    )
    self.assertEqual(0, len(results))

    results = self._runChecks(
      '''\
declare function html(s: TemplateStringsArray, ...v: unknown[]):
    unknown;
export const f = (a: string) => html`
  <div>${a}</div>
`;
''',
      'ts',
    )
    self.assertEqual(0, len(results))

    results = self._runChecks(
      '''\
export const f = (a: string) => `
  ${a}
`;
''',
      'ts',
    )
    self._assertError(results, 'local/multiline-arrow-body-braces', 1)


if __name__ == '__main__':
  unittest.main()
