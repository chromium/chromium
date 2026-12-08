#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import unittest

import class_generator
import java_element_generator


class JavaElementGeneratorTest(unittest.TestCase):
  def testClassGeneratorOptionalBoolAndFields(self):
    self.assertEqual(
      'Boolean flag',
      class_generator.GenerateField({'type': 'optional_bool', 'field': 'flag'}),
    )
    classes = class_generator.GenerateInnerClasses(
      'MyConfig',
      [
        {'type': 'int', 'field': 'count'},
        {'type': 'string', 'field': 'name'},
        {'type': 'optional_bool', 'field': 'enabled'},
        {'type': 'class', 'javatype': 'Boolean', 'field': 'custom'},
      ],
    )
    self.assertIn('Boolean enabled', classes)
    self.assertIn('public final Boolean enabled;', classes)
    self.assertIn('this.enabled = enabled;', classes)

  def testGenerateValidElementsAndDotQualifiedClassValues(self):
    schema = [
      {'field': 'opt_default', 'type': 'optional_bool', 'optional': True},
      {'field': 'opt_true', 'type': 'optional_bool', 'optional': True},
      {'field': 'opt_false', 'type': 'optional_bool', 'optional': True},
      {
        'field': 'cls_null',
        'type': 'class',
        'javatype': 'Boolean',
        'java_default': 'null',
        'optional': True,
      },
      {'field': 'cls_qualified', 'type': 'class', 'javatype': 'Boolean'},
      {'field': 'cls_bool', 'type': 'class', 'javatype': 'Boolean'},
      {'field': 'cls_nested', 'type': 'class', 'javatype': 'MyClass'},
      {'field': 'enum_val', 'type': 'enum', 'javatype': 'String'},
      {
        'field': 'enum_arr',
        'type': 'array',
        'contents': {'type': 'enum', 'javatype': 'String'},
      },
      {
        'field': 'opt_arr',
        'type': 'array',
        'contents': {'type': 'optional_bool'},
      },
      {'field': 'label', 'type': 'string'},
      {'field': 'count', 'type': 'int'},
    ]
    description = {
      'int_variables': {'K_VERSION': 7},
      'elements': {
        'kConfig': {
          'opt_true': True,
          'opt_false': False,
          'cls_qualified': 'Boolean.TRUE',
          'cls_bool': True,
          'cls_nested': 'pkg.MyClass.VALUE',
          'enum_val': 'Study::PLATFORM_ANDROID',
          'enum_arr': ['Study::PLATFORM_ANDROID'],
          'opt_arr': [True, None],
          'label': 'hello "world" \\u0022 \n\r\t\x00 \U0001f600',
          'count': 42,
        }
      },
    }
    output = java_element_generator.GenerateElements(
      'MyConfig', schema, description
    )
    self.assertIn('public static final int K_VERSION = 7;', output)
    self.assertIn('null,', output)
    self.assertIn('true,', output)
    self.assertIn('false,', output)
    self.assertIn('Boolean.TRUE,', output)
    self.assertIn('pkg.MyClass.VALUE,', output)
    self.assertIn('"Study::PLATFORM_ANDROID",', output)
    self.assertIn('new String[]{', output)
    self.assertIn('new Boolean[]{', output)
    self.assertIn(
      '"hello \\"world\\" \\\\u0022 \\n\\r\\t\\u0000 \\ud83d\\ude00",',
      output,
    )
    self.assertIn('42', output)

  def testGenerateOptionalNullStructFieldIncludesComma(self):
    schema = [
      {
        'field': 'inner',
        'type': 'struct',
        'type_name': 'Inner',
        'optional': True,
        'fields': [{'field': 'x', 'type': 'int'}],
      },
      {'field': 'tail', 'type': 'int'},
    ]
    output = java_element_generator.GenerateElements(
      'Outer', schema, {'elements': {'kOuter': {'tail': 1}}}
    )
    self.assertIn('        null,\n        1\n', output)
    # Also verify omitted struct as the last field emits 'null' (not 'nul').
    tail_schema = [schema[0]]
    tail_output = java_element_generator.GenerateElements(
      'Outer', tail_schema, {'elements': {'kOuter': {}}}
    )
    self.assertIn('        null\n        );', tail_output)

  def testRejectsCppSyntaxAndInjectionInJavaClassField(self):
    schema = [{'field': 'cls', 'type': 'class', 'javatype': 'Object'}]
    for bad_class in (
      '&google',
      '&::ns::kEngine',
      'std::nullopt',
      '::std::nullopt',
      'Boolean.TRUE; evil()',
      'Boolean.TRUE\n',
      '.LeadingDot',
      'TrailingDot.',
      'Double..Dot',
      '123',
      123,
    ):
      with self.assertRaises(ValueError, msg=f'Should reject {bad_class!r}'):
        java_element_generator.GenerateElements(
          'MyConfig', schema, {'elements': {'kElem': {'cls': bad_class}}}
        )

  def testRejectsInvalidOptionalBoolIntEnumStringAndContainers(self):
    cases = [
      (
        {'field': 'f', 'type': 'optional_bool', 'optional': True},
        ('true', 'null', 'Boolean.TRUE', 1),
      ),
      ({'field': 'f', 'type': 'int'}, ('1', True, False)),
      (
        {'field': 'f', 'type': 'enum', 'javatype': 'String'},
        ('BAD; evil()', 'BAD\n', 123),
      ),
      ({'field': 'f', 'type': 'string'}, (123,)),
      (
        {'field': 'f', 'type': 'array', 'contents': {'type': 'string'}},
        ('not_a_list',),
      ),
      (
        {
          'field': 'f',
          'type': 'struct',
          'type_name': 'Inner',
          'fields': [{'field': 'x', 'type': 'int'}],
        },
        ('not_a_dict',),
      ),
    ]
    for field_info, bad_values in cases:
      for bad_value in bad_values:
        with self.subTest(field_type=field_info['type'], bad_value=bad_value):
          with self.assertRaises(ValueError):
            java_element_generator.GenerateElements(
              'MyConfig',
              [field_info],
              {'elements': {'kElem': {'f': bad_value}}},
            )

  def testRejectsMalformedDescriptionsAndIdentifiers(self):
    schema = [{'field': 'x', 'type': 'int'}]
    for bad_desc in (None, [], 'bad', {'elements': None}, {'elements': []}):
      with self.assertRaises(ValueError):
        java_element_generator.GenerateElements('MyConfig', schema, bad_desc)
    for bad_vars in (None, [], {'bad; x': 1}, {'kOk': True}, {'kOk': '1'}):
      with self.assertRaises(ValueError):
        java_element_generator.GenerateElements(
          'MyConfig', schema, {'int_variables': bad_vars, 'elements': {}}
        )
    with self.assertRaises(ValueError):
      java_element_generator.GenerateElements(
        'MyConfig', schema, {'elements': {'bad; x': {'x': 1}}}
      )


if __name__ == '__main__':
  unittest.main()
