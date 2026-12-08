#!/usr/bin/env python3
# Copyright 2012 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

from element_generator import GenerateFieldContent
from element_generator import GenerateElements
import unittest


class ElementGeneratorTest(unittest.TestCase):
  def testGenerateIntFieldContent(self):
    lines = []
    GenerateFieldContent(
      '', {'type': 'int', 'default': 5}, None, lines, '  ', {}
    )
    self.assertEqual(['  5,'], lines)
    lines = []
    GenerateFieldContent('', {'type': 'int', 'default': 5}, 12, lines, '  ', {})
    self.assertEqual(['  12,'], lines)
    lines = []
    GenerateFieldContent('', {'type': 'int'}, -3, lines, '  ', {})
    self.assertEqual(['  -3,'], lines)

  def testGenerateStringFieldContent(self):
    lines = []
    GenerateFieldContent(
      '', {'type': 'string', 'default': 'foo_bar'}, None, lines, '  ', {}
    )
    self.assertEqual(['  "foo_bar",'], lines)
    lines = []
    GenerateFieldContent(
      '', {'type': 'string', 'default': 'foo'}, 'bar\n', lines, '  ', {}
    )
    self.assertEqual(['  "bar\\n",'], lines)
    lines = []
    GenerateFieldContent('', {'type': 'string'}, None, lines, '  ', {})
    self.assertEqual(['  nullptr,'], lines)
    lines = []
    GenerateFieldContent('', {'type': 'string'}, 'foo', lines, '  ', {})
    self.assertEqual(['  "foo",'], lines)

  def testGenerateString16FieldContent(self):
    lines = []
    GenerateFieldContent(
      '',
      {'type': 'string16', 'default': 'f\u00d8\u00d81a'},
      None,
      lines,
      '  ',
      {},
    )
    self.assertEqual(['  u"f\\x00d8" u"\\x00d8" u"1a",'], lines)
    lines = []
    GenerateFieldContent(
      '', {'type': 'string16', 'default': 'foo'}, 'b\uc3a5r', lines, '  ', {}
    )
    self.assertEqual(['  u"b\\xc3a5" u"r",'], lines)
    lines = []
    GenerateFieldContent('', {'type': 'string16'}, None, lines, '  ', {})
    self.assertEqual(['  nullptr,'], lines)
    lines = []
    GenerateFieldContent(
      '', {'type': 'string16'}, 'foo\\u1234', lines, '  ', {}
    )
    self.assertEqual(['  u"foo\\\\u1234",'], lines)

  def testGenerateEnumFieldContent(self):
    lines = []
    GenerateFieldContent(
      '', {'type': 'enum', 'default': 'RED'}, None, lines, '  ', {}
    )
    self.assertEqual(['  RED,'], lines)
    lines = []
    GenerateFieldContent(
      '', {'type': 'enum', 'default': 'RED'}, 'BLACK', lines, '  ', {}
    )
    self.assertEqual(['  BLACK,'], lines)
    lines = []
    GenerateFieldContent('', {'type': 'enum'}, 'BLUE', lines, '  ', {})
    self.assertEqual(['  BLUE,'], lines)

  def testGenerateClassFieldContent(self):
    lines = []
    GenerateFieldContent(
      '', {'type': 'class', 'default': 'std::nullopt'}, None, lines, '  ', {}
    )
    self.assertEqual(['  std::nullopt,'], lines)
    lines = []
    GenerateFieldContent(
      '', {'type': 'class', 'default': 'std::nullopt'}, 'true', lines, '  ', {}
    )
    self.assertEqual(['  true,'], lines)
    lines = []
    GenerateFieldContent('', {'type': 'class'}, 'false', lines, '  ', {})
    self.assertEqual(['  false,'], lines)
    lines = []
    GenerateFieldContent('', {'type': 'class'}, '&google', lines, '  ', {})
    self.assertEqual(['  &google,'], lines)
    lines = []
    GenerateFieldContent('', {'type': 'class'}, True, lines, '  ', {})
    self.assertEqual(['  true,'], lines)

  def testGenerateBoolFieldContent(self):
    lines = []
    GenerateFieldContent('', {'type': 'bool'}, True, lines, '  ', {})
    self.assertEqual(['  true,'], lines)
    lines = []
    GenerateFieldContent(
      '', {'type': 'bool', 'default': False}, None, lines, '  ', {}
    )
    self.assertEqual(['  false,'], lines)
    for bad_value in ('true', 1, None):
      with self.assertRaises(ValueError):
        GenerateFieldContent('', {'type': 'bool'}, bad_value, [], '  ', {})

  def testGenerateOptionalBoolFieldContent(self):
    lines = []
    GenerateFieldContent('', {'type': 'optional_bool'}, None, lines, '  ', {})
    self.assertEqual(['  std::nullopt,'], lines)
    lines = []
    GenerateFieldContent('', {'type': 'optional_bool'}, True, lines, '  ', {})
    self.assertEqual(['  true,'], lines)
    lines = []
    GenerateFieldContent('', {'type': 'optional_bool'}, False, lines, '  ', {})
    self.assertEqual(['  false,'], lines)
    for bad_value in ('true', '[]() { return false; }()', 1):
      with self.assertRaises(ValueError):
        GenerateFieldContent(
          '', {'type': 'optional_bool'}, bad_value, [], '  ', {}
        )

  def testRejectsInjectedAndInvalidFieldContents(self):
    for bad_int in ('12', '1; /* inj */', True, False, None):
      with self.assertRaises(ValueError):
        GenerateFieldContent('', {'type': 'int'}, bad_int, [], '  ', {})

    for bad_str in (123, True, ['a'], '\ud800'):
      with self.assertRaises(ValueError):
        GenerateFieldContent('', {'type': 'string'}, bad_str, [], '  ', {})
      with self.assertRaises(ValueError):
        GenerateFieldContent('', {'type': 'string16'}, bad_str, [], '  ', {})

    lines = []
    GenerateFieldContent(
      '', {'type': 'enum'}, 'RegulatoryExtensionType::kDefault', lines, '  ', {}
    )
    self.assertEqual(['  RegulatoryExtensionType::kDefault,'], lines)
    lines = []
    GenerateFieldContent(
      '', {'type': 'enum'}, '::ns::MyEnum::kVal', lines, '  ', {}
    )
    self.assertEqual(['  ::ns::MyEnum::kVal,'], lines)
    for bad_enum in (
      'RED; /* inj */',
      'RED\n',
      '123BAD',
      '::',
      ':::bad',
      '::123',
      True,
      None,
    ):
      with self.assertRaises(ValueError):
        GenerateFieldContent('', {'type': 'enum'}, bad_enum, [], '  ', {})

    lines = []
    GenerateFieldContent(
      '', {'type': 'class'}, '::std::nullopt', lines, '  ', {}
    )
    self.assertEqual(['  ::std::nullopt,'], lines)
    lines = []
    GenerateFieldContent(
      '', {'type': 'class'}, '&::ns::kEngine', lines, '  ', {}
    )
    self.assertEqual(['  &::ns::kEngine,'], lines)
    for bad_class in (
      '[]() { return false; }()',
      'true\n',
      '/* inj */ true',
      '::',
      ':::bad',
      '::123',
      '&::',
      '&:::bad',
      123,
    ):
      with self.assertRaises(ValueError):
        GenerateFieldContent('', {'type': 'class'}, bad_class, [], '  ', {})

    for bad_array in ('not_a_list', {}, 123):
      with self.assertRaises(ValueError):
        GenerateFieldContent(
          'test',
          {'field': 'arr', 'type': 'array', 'contents': {'type': 'int'}},
          bad_array,
          [],
          '  ',
          {},
        )

    for bad_struct in ('not_a_dict', [], 123):
      with self.assertRaises(ValueError):
        GenerateFieldContent(
          'test',
          {'field': 'st', 'type': 'struct', 'fields': []},
          bad_struct,
          [],
          '  ',
          {},
        )

  def testGenerateArrayFieldContent(self):
    lines = ['STRUCT BEGINS']
    GenerateFieldContent(
      'test',
      {'type': 'array', 'contents': {'type': 'int'}},
      None,
      lines,
      '  ',
      {},
    )
    self.assertEqual(['STRUCT BEGINS', '  {},'], lines)
    lines = ['STRUCT BEGINS']
    GenerateFieldContent(
      'test',
      {'field': 'my_array', 'type': 'array', 'contents': {'type': 'int'}},
      [3, 4],
      lines,
      '  ',
      {},
    )
    self.assertEqual(
      'const int array_test_my_array[] = {\n'
      + '  3,\n'
      + '  4,\n'
      + '};\n'
      + 'STRUCT BEGINS\n'
      + '  array_test_my_array,',
      '\n'.join(lines),
    )
    lines = ['STRUCT BEGINS']
    GenerateFieldContent(
      'test',
      {'field': 'my_array', 'type': 'array', 'contents': {'type': 'int'}},
      [3, 4],
      lines,
      '  ',
      {'array_test_my_array': 1},
    )
    self.assertEqual(
      'const int array_test_my_array_1[] = {\n'
      + '  3,\n'
      + '  4,\n'
      + '};\n'
      + 'STRUCT BEGINS\n'
      + '  array_test_my_array_1,',
      '\n'.join(lines),
    )

  def testGenerateElements(self):
    schema = [
      {'field': 'f0', 'type': 'int', 'default': 1000, 'optional': True},
      {'field': 'f1', 'type': 'string'},
      {
        'field': 'f2',
        'type': 'enum',
        'ctype': 'QuasiBool',
        'default': 'MAYBE',
        'optional': True,
      },
      {
        'field': 'f3',
        'type': 'array',
        'contents': {'type': 'string16'},
        'optional': True,
      },
      {
        'field': 'f4',
        'type': 'struct',
        'type_name': 'InnerType',
        'fields': [{'field': 'g0', 'type': 'string'}],
        'optional': True,
      },
      {
        'field': 'f5',
        'type': 'array',
        'contents': {
          'type': 'struct',
          'type_name': 'InnerType',
          'fields': [
            {'field': 'a0', 'type': 'string'},
            {'field': 'a1', 'type': 'string'},
          ],
        },
        'optional': True,
      },
    ]
    description = {
      'int_variables': {'a': -5, 'b': 5},
      'elements': {
        'elem0': {'f0': 5, 'f1': 'foo', 'f2': 'SURE'},
        'elem1': {'f2': 'NOWAY', 'f0': -2, 'f1': 'bar'},
        'elem2': {'f1': 'foo_bar', 'f3': ['bar', 'foo']},
        'elem3': {'f1': 'foo', 'f4': {'g0': 'test'}},
        'elem4': {'f1': 'foo', 'f5': [{'a0': 'test0', 'a1': 'test1'}]},
      },
    }

    # Build the expected result stream based on the unpredicatble order the
    # dictionary element are listed in.
    int_variable_expected = {
      'a': 'const int a = -5;\n',
      'b': 'const int b = 5;\n',
    }
    elements_expected = {
      'elem0': 'const MyType elem0 = {\n'
      '  5,\n'
      '  "foo",\n'
      '  SURE,\n'
      '  {},\n'
      '  {},\n'
      '  {},\n'
      '};\n',
      'elem1': 'const MyType elem1 = {\n'
      '  -2,\n'
      '  "bar",\n'
      '  NOWAY,\n'
      '  {},\n'
      '  {},\n'
      '  {},\n'
      '};\n',
      'elem2': 'const char16_t* const array_elem2_f3[] = {\n'
      '  u"bar",\n'
      '  u"foo",\n'
      '};\n'
      'const MyType elem2 = {\n'
      '  1000,\n'
      '  "foo_bar",\n'
      '  MAYBE,\n'
      '  array_elem2_f3,\n'
      '  {},\n'
      '  {},\n'
      '};\n',
      'elem3': 'const MyType elem3 = {\n'
      '  1000,\n'
      '  "foo",\n'
      '  MAYBE,\n'
      '  {},\n'
      '  {\n'
      '    "test",\n'
      '  },\n'
      '  {},\n'
      '};\n',
      'elem4': 'const InnerType array_elem4_f5[] = {\n'
      '  {\n'
      '    "test0",\n'
      '    "test1",\n'
      '  },\n'
      '};\n'
      'const MyType elem4 = {\n'
      '  1000,\n'
      '  "foo",\n'
      '  MAYBE,\n'
      '  {},\n'
      '  {},\n'
      '  array_elem4_f5,\n'
      '};\n',
    }
    expected = ''
    for key, value in description['int_variables'].items():
      expected += int_variable_expected[key]
    expected += '\n'
    elements = []
    for key, value in description['elements'].items():
      elements.append(elements_expected[key])
    expected += '\n'.join(elements)

    result = GenerateElements('MyType', schema, description)
    self.assertEqual(expected, result)

  def testGenerateElementsMissingMandatoryField(self):
    schema = [
      {'field': 'f0', 'type': 'int'},
      {'field': 'f1', 'type': 'string'},
    ]
    description = {
      'int_variables': {'a': -5, 'b': 5},
      'elements': {
        'elem0': {'f0': 5},
      },
    }

    self.assertRaises(
      RuntimeError, lambda: GenerateElements('MyType', schema, description)
    )

  def testGenerateStringUnicodeAndControlChars(self):
    cases = [
      ('\U0001f600', ['  "\\xf0\\x9f\\x98\\x80",']),
      ('\U0001f600a', ['  "\\xf0\\x9f\\x98\\x80" "a",']),
      ('\U0001f600z', ['  "\\xf0\\x9f\\x98\\x80z",']),
      ('\x00', ['  "\\x00",']),
      ('\x001', ['  "\\x00" "1",']),
      ('\x00z', ['  "\\x00z",']),
      ('\x7f', ['  "\\x7f",']),
      ('百度', ['  "\\xe7\\x99\\xbe\\xe5\\xba\\xa6",']),
      ('"quoted\\"\t\r\n', ['  "\\"quoted\\\\\\"\\t\\r\\n",']),
    ]
    for value, expected in cases:
      lines = []
      GenerateFieldContent('', {'type': 'string'}, value, lines, '  ', {})
      self.assertEqual(expected, lines)

  def testGenerateString16InjectionAndUnicode(self):
    cases = [
      (
        '\n123\\uabc\\ /* injected */',
        ['  u"\\n123\\\\uabc\\\\ /* injected */",'],
      ),
      ('\\\\u1234', ['  u"\\\\\\\\u1234",']),
      (r'\u1234', ['  u"\\\\u1234",']),
      ('"quoted\\"', ['  u"\\"quoted\\\\\\"",']),
      ('\x00', ['  u"\\x0000" u"",']),
      ('\U0001f600', ['  u"\\xd83d" u"\\xde00" u"",']),
    ]
    for value, expected in cases:
      lines = []
      GenerateFieldContent('', {'type': 'string16'}, value, lines, '  ', {})
      self.assertEqual(expected, lines)

  def testGenerateElementsRejectsInvalidIdentifiersAndTypes(self):
    schema = [{'field': 'f0', 'type': 'int'}]
    bad_descriptions = [
      None,
      [],
      'bad',
      {'elements': None},
      {'elements': []},
      *[{'int_variables': v, 'elements': {}} for v in (None, [], 'bad')],
      *[
        {'int_variables': {k: 1}, 'elements': {}}
        for k in ('kBad; int x;', 'kBad\n', '1kBad')
      ],
      *[
        {'int_variables': {'kOk': v}, 'elements': {}}
        for v in ('1; evil()', True, False, 1.5)
      ],
      *[
        {'elements': {k: {'f0': 1}}} for k in ('bad = {}; //', 'bad\n', '1bad')
      ],
      *[{'elements': {'elem0': body}} for body in ('not_a_dict', [1])],
    ]
    for bad_desc in bad_descriptions:
      with self.subTest(bad_desc=bad_desc):
        with self.assertRaises(ValueError):
          GenerateElements('MyType', schema, bad_desc)


if __name__ == '__main__':
  unittest.main()
