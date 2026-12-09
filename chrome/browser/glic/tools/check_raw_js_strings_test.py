#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for check_raw_js_strings.py."""

import os
import tempfile
import unittest

import check_raw_js_strings as checker


class CheckRawJsStringsDetectionTest(unittest.TestCase):
  def testAllowsLowercaseJsDelimiterOnly(self):
    code = r'''
      void Test() {
        EvalJs(wc, R"js(
          () => {
            return document.title;
          }
        )js");
      }
    '''
    self.assertEqual(checker.check_cpp_content('test.cc', code), [])

  def testFlagsNonLowercaseJsDelimiters(self):
    code = r'''
      void Test() {
        EvalJs(wc, R"JS(
          () => { return 0; }
        )JS");
        EvalJs(wc, R"javascript(
          () => { return 1; }
        )javascript");
        EvalJs(wc, R"Js(
          () => { return 2; }
        )Js");
      }
    '''
    vs = checker.check_cpp_content('test.cc', code)
    self.assertEqual(len(vs), 3)
    self.assertEqual([v.kind for v in vs], ['wrong_raw_delimiter'] * 3)

  def testFlagsMultilineUntaggedRawJs(self):
    code = r'''
      void Test() {
        EvalJs(wc, R"(
          (async () => {
            await client.browser.foo();
          })();
        )");
      }
    '''
    vs = checker.check_cpp_content('test.cc', code)
    self.assertEqual(len(vs), 1)
    self.assertEqual(vs[0].kind, 'untagged_raw_js')

  def testAllowsSingleLineRawAndNormalJs(self):
    code = r'''
      void Test() {
        EvalJs(wc, "() => document.querySelector('#a').click()");
        EvalJs(wc, R"(() => document.querySelector('#a').click())");
      }
    '''
    self.assertEqual(checker.check_cpp_content('test.cc', code), [])

  def testFlagsConcatenatedFunctionBlockWithAndWithoutIndent(self):
    code = r'''
      void Test() {
        EvalJs(wc,
               "function foo() {"
               "  dostuff();"
               "}");
        EvalJs(wc,
               "function bar() {"
               "dostuff();"
               "}");
      }
    '''
    vs = checker.check_cpp_content('test.cc', code)
    self.assertEqual(len(vs), 2)
    self.assertEqual(
      [v.kind for v in vs], ['concatenated_js', 'concatenated_js']
    )

  def testFlagsConcatenatedMultiStatementAndNewlineJs(self):
    code = r'''
      void Test() {
        ExecJs(wc,
               "const f = document.createElement('iframe');"
               "document.body.appendChild(f);");
        ExecJs(wc,
               "window.x = 1;\n"
               "window.y = 2;\n");
      }
    '''
    vs = checker.check_cpp_content('test.cc', code)
    self.assertEqual(len(vs), 2)

  def testAllowsTwoLineWrappedSingleExpression(self):
    code = r'''
      void Test() {
        WaitForJsResultAt(id, query,
                          "el => el.innerText.includes("
                          "'MIME Type: application/x-glic-selection')");
        base::StrCat({"(() => { const root = ", kOverlayRootJs,
                      "; root.querySelector('#btn').click();"
                      "})()"});
      }
    '''
    self.assertEqual(checker.check_cpp_content('test.cc', code), [])

  def testIgnoresNonJsRawDelimitersAndNonJsContent(self):
    code = r'''
      const char kHtml[] = R"html(
        <html><script>const x = 1; document.title = 'hi';</script></html>
      )html";
      const char kUntaggedHtml[] = R"(
        <!DOCTYPE html>
        <html><script>const x = 1;</script></html>
      )";
      const char kJson[] = R"({
        "script": "() => { return document.title; }",
        "enabled": true
      })";
      const char kTemplatedJson[] = R"([{
        "target": {"tabId": %d},
        "func": "() => {
          return document.title;
        }"
      }])";
      const char kDataUrl[] =
          "data:text/html,"
          "<script>window.onbeforeunload = () => {};</script>"
          "<body>hi</body>";
      const char kHttpResp[] =
          "HTTP/1.1 200 OK\r\n"
          "Content-Type: text/html\r\n\r\n"
          "<script>const x = 1;</script>";
      const char kTrafficAnnotation[] = R"(
        semantics {
          sender: "Glic"
          description: "Checks document.title === 'foo'"
        }
        policy {
          cookies_allowed: NO
        }
      )";
      const char kHtmlComment[] = R"(
        <!-- test page -->
        <script>const x = 1;</script>
      )";
      const char kHtmlHeading[] = R"(
        <h1>Title</h1>
        <script>document.title = 'hi';</script>
      )";
      void AssertProse() {
        EXPECT_FALSE(x)
            << "Caret was moved even though the contenteditable element was "
               "already the active element. This means ExecuteSendKeys() did "
               "not detect focus, falling back to document.hasFocus().";
        EXPECT_FALSE(y)
            << "The Glic panel failed to restore focus when clicking the "
               "button in the overlay, so document.hasFocus() returned false.";
      }
    '''
    self.assertEqual(checker.check_cpp_content('test.cc', code), [])

  def testIgnoresNocheckAndUnconvertibleLiterals(self):
    code = (
      'void Test() {\n'
      '  // nocheck\n'
      '  EvalJs(wc, R"(\n'
      '    () => document.title\n'
      '  )");\n'
      '  EvalJs(wc, R"(\n'
      '    () => document.title\n'
      '  )");  // nocheck: intentional\n'
      '  ExecJs(wc,\n'
      '         "const s = \\"a\\r\\n\\";"\n'
      '         "document.title = s;");\n'
      '  ExecJs(wc, R"(\n'
      '    const s = \')js"\';\n'
      '    document.title = s;\n'
      '  )");\n'
      '}\n'
    )
    self.assertEqual(checker.check_cpp_content('test.cc', code), [])

  def testIgnoresCommentsCharLiteralsAndDigitSeparators(self):
    code = r'''
      #include "chrome/browser/glic/foo.h"
      // R"(
      //   () => { return document.title; }
      // )"
      /* "function foo() {"
         "  bar();"
         "}" */
      void Test() {
        int million = 1'000'000;
        int hex = 0x1'A'F;
        char quote = '"';
        (void)million;
        (void)hex;
        (void)quote;
      }
    '''
    self.assertEqual(checker.check_cpp_content('test.cc', code), [])

  def testPrefixedQuoteCharLiteralsDoNotDesyncLexer(self):
    for prefix in ('u', 'U', 'L', 'u8'):
      with self.subTest(prefix=prefix):
        code = (
          'void Test() {\n'
          f'  auto q = {prefix}\'"\';\n'
          '  EvalJs(wc, R"(\n'
          '    () => document.title\n'
          '  )");\n'
          '}\n'
        )
        vs = checker.check_cpp_content('test.cc', code)
        self.assertEqual(len(vs), 1)
        self.assertEqual(vs[0].kind, 'untagged_raw_js')

  def testChangedLinesFiltering(self):
    code = (
      'void Test() {\n'  # L1
      '  EvalJs(wc, R"(\n'  # L2
      '    () => {\n'  # L3
      '      return document.title;\n'  # L4
      '    }\n'  # L5
      '  )");\n'  # L6
      '  int unrelated = 1;\n'  # L7
      '}\n'  # L8
    )
    self.assertEqual(
      checker.check_cpp_content('test.cc', code, changed_lines={7}), []
    )
    vs = checker.check_cpp_content('test.cc', code, changed_lines={4})
    self.assertEqual(len(vs), 1)
    self.assertEqual((vs[0].start_line, vs[0].end_line), (2, 6))


class CheckRawJsStringsFixTest(unittest.TestCase):
  def testFixesUntaggedRawStringAndPreservesEncodingPrefix(self):
    code = (
      'void Test() {\n'
      '  EvalJs(wc, R"(\n'
      '    () => {\n'
      '      return document.title;\n'
      '    }\n'
      '  )");\n'
      '  Exec(uR"(\n'
      '    const x = document.querySelector("#a");\n'
      '  )");\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content('test.cc', code)
    self.assertEqual(count, 2)
    self.assertEqual(skipped, [])
    self.assertIn('R"js(\n    () => {', fixed)
    self.assertIn('  )js");', fixed)
    self.assertIn(
      'uR"js(\n    const x = document.querySelector("#a");\n  )js"', fixed
    )
    self.assertEqual(checker.check_cpp_content('test.cc', fixed), [])

  def testFixesConcatenatedFunctionBlock(self):
    code = (
      'void Test() {\n'
      '  EvalJs(wc,\n'
      '         "function foo() {"\n'
      '         "  dostuff();"\n'
      '         "}");\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content('test.cc', code)
    self.assertEqual(count, 1)
    self.assertEqual(skipped, [])
    expected = (
      'void Test() {\n'
      '  EvalJs(wc,\n'
      '         R"js(\n'
      '           function foo() {\n'
      '             dostuff();\n'
      '           }\n'
      '         )js");\n'
      '}\n'
    )
    self.assertEqual(fixed, expected)
    self.assertEqual(checker.check_cpp_content('test.cc', fixed), [])

  def testFixesConcatenatedWithExplicitNewlinesAndEscapes(self):
    code = (
      'void Test() {\n'
      '  ExecJs(wc,\n'
      '         "const el = document.querySelector(\\"#a\\");\\n"\n'
      '         "el.click();\\n");\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content('test.cc', code)
    self.assertEqual(count, 1)
    self.assertEqual(skipped, [])
    self.assertIn('const el = document.querySelector("#a");\n', fixed)
    self.assertIn('el.click();\n', fixed)
    self.assertNotIn('\\"', fixed)
    self.assertEqual(checker.check_cpp_content('test.cc', fixed), [])

  def testDoesNotInsertNewlineInsideJsStringLiteral(self):
    code = (
      'void Test() {\n'
      '  std::u16string script =\n'
      '      u"(function() { return !!(document.querySelector(\'#btn "\n'
      '      u"button[aria-label=\\"Ask\\"]\')); })();";\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content('test.cc', code)
    self.assertEqual(count, 1)
    self.assertEqual(skipped, [])
    # Selector string must remain unbroken on one line inside uR"js(...)js".
    self.assertIn(
      "uR\"js(\n"
      "        (function() { return !!(document.querySelector("
      "'#btn button[aria-label=\"Ask\"]')); })();\n"
      "      )js\";",
      fixed,
    )
    self.assertEqual(checker.check_cpp_content('test.cc', fixed), [])

  def testDoesNotInsertNewlineAtAsiHazard(self):
    code = (
      'void Test() {\n'
      '  EvalJs(wc,\n'
      '         "() => {"\n'
      '         "  return "\n'
      '         "document.title;"\n'
      '         "}");\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content('test.cc', code)
    self.assertEqual(count, 1)
    self.assertEqual(skipped, [])
    self.assertIn('return document.title;', fixed)
    self.assertEqual(checker.check_cpp_content('test.cc', fixed), [])

  def testDoesNotSplitMultiCharJsOperator(self):
    code = (
      'void Test() {\n'
      '  EvalJs(wc,\n'
      '         "(() => { const btn = el?.shadowRoot?"\n'
      '         ".querySelector(\'button\');"\n'
      '         "return !!btn; })()");\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content('test.cc', code)
    self.assertEqual(count, 1)
    self.assertEqual(skipped, [])
    self.assertIn("el?.shadowRoot?.querySelector('button');", fixed)
    self.assertEqual(checker.check_cpp_content('test.cc', fixed), [])

  def testHandlesJsRegexWithQuotesDuringFix(self):
    code = (
      'void Test() {\n'
      '  EvalJs(wc,\n'
      '         "() => {"\n'
      '         "  const clean = s.replace(/\'/g, \\"\\");"\n'
      '         "  return document.querySelector(\'#btn "\n'
      '         "span\').textContent;"\n'
      '         "}");\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content('test.cc', code)
    self.assertEqual(count, 1)
    self.assertEqual(skipped, [])
    # The quote inside /'/g must NOT flip in_quote and split '#btn span'.
    self.assertIn("document.querySelector('#btn span').textContent;", fixed)
    self.assertEqual(checker.check_cpp_content('test.cc', fixed), [])

  def testSkipsStrCatPartialJsFragments(self):
    code_asi_fragment = (
      'void Test() {\n'
      '  ExecJs(wc, base::StrCat({\n'
      '               "() => {"\n'
      '               "  const x = document.title;"\n'
      '               "  return ",\n'
      '               expr,\n'
      '               "; }"}));\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content('a.cc', code_asi_fragment)
    self.assertEqual(count, 0)
    self.assertEqual(len(skipped), 1)
    self.assertEqual(fixed, code_asi_fragment)

    code_mid_string_fragment = (
      'void Test() {\n'
      '  ExecJs(wc, base::StrCat({\n'
      '               "() => {"\n'
      '               "  return document.querySelector(\'#",\n'
      '               id,\n'
      '               "\'); }"}));\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content(
      'b.cc', code_mid_string_fragment
    )
    self.assertEqual(count, 0)
    self.assertEqual(len(skipped), 1)
    self.assertEqual(fixed, code_mid_string_fragment)

    # Earlier StrCat element containing `;` and `(` must not fool enclosing `{`
    # detection.
    code_earlier_semicolon = (
      'void Test() {\n'
      '  ExecJs(wc, base::StrCat({\n'
      '               "const a = 1; (",\n'
      '               "const b = document.title; "\n'
      '               "const c = b.length; return ",\n'
      '               cond ? "c" : "a",\n'
      '               ";"}));\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content(
      'c.cc', code_earlier_semicolon
    )
    self.assertEqual(count, 0)
    self.assertEqual(len(skipped), 1)
    self.assertEqual(fixed, code_earlier_semicolon)

    # Balanced fragment ending mid-token in `+` concatenation must also skip.
    code_plus_mid_token = (
      'void Test() {\n'
      '  std::string s =\n'
      '      "const x = document.title; const y = x.length; "\n'
      '      "const z = foo" + suffix;\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content('d.cc', code_plus_mid_token)
    self.assertEqual(count, 0)
    self.assertEqual(len(skipped), 1)
    self.assertEqual(fixed, code_plus_mid_token)

  def testSkipsCommentBetweenSegments(self):
    code_comment = (
      'void Test() {\n'
      '  ExecJs(wc,\n'
      '         "() => {"\n'
      '         // keep this comment\n'
      '         "  return document.title;"\n'
      '         "}");\n'
      '}\n'
    )
    fixed, count, skipped = checker.fix_cpp_content('b.cc', code_comment)
    self.assertEqual(count, 0)
    self.assertEqual(len(skipped), 1)
    self.assertEqual(fixed, code_comment)

  def testCliFixModeAndLineRangeScoping(self):
    with tempfile.TemporaryDirectory() as tmpdir:
      path = os.path.join(tmpdir, 'sample.cc')
      with open(path, 'w', encoding='utf-8') as f:
        f.write(
          'void Test() {\n'  # L1
          '  EvalJs(wc, R"(\n'  # L2
          '    () => document.title\n'  # L3
          '  )");\n'  # L4
          '  EvalJs(wc, R"(\n'  # L5
          '    () => window.location.href\n'  # L6
          '  )");\n'  # L7
          '}\n'  # L8
        )
      # Fix only lines 5-7; lines 2-4 should remain untouched.
      self.assertEqual(checker.main(['--fix', f'{path}:5-7']), 0)
      with open(path, 'r', encoding='utf-8') as f:
        after_partial = f.read()
      self.assertIn('EvalJs(wc, R"(\n    () => document.title', after_partial)
      self.assertIn(
        'EvalJs(wc, R"js(\n    () => window.location.href', after_partial
      )
      self.assertEqual(checker.main([path]), 1)
      # Now fix remaining violation across the whole file.
      self.assertEqual(checker.main(['--fix', path]), 0)
      self.assertEqual(checker.main([path]), 0)


if __name__ == '__main__':
  unittest.main()
