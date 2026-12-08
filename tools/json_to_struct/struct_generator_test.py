#!/usr/bin/env python3
# Copyright 2012 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import tempfile
import unittest

import json_to_struct
from struct_generator import GenerateField
from struct_generator import GenerateStruct


class StructGeneratorTest(unittest.TestCase):
  def testGenerateIntField(self):
    self.assertEqual(
      'const int foo_bar', GenerateField({'type': 'int', 'field': 'foo_bar'})
    )

  def testGenerateStringField(self):
    self.assertEqual(
      'const char* const bar_foo',
      GenerateField({'type': 'string', 'field': 'bar_foo'}),
    )

  def testGenerateString16Field(self):
    self.assertEqual(
      'const char16_t* const foo_bar',
      GenerateField({'type': 'string16', 'field': 'foo_bar'}),
    )

  def testGenerateEnumField(self):
    self.assertEqual(
      'const MyEnumType foo_foo',
      GenerateField(
        {'type': 'enum', 'field': 'foo_foo', 'ctype': 'MyEnumType'}
      ),
    )

  def testGenerateArrayField(self):
    self.assertEqual(
      'const base::span<const int> bar_bar',
      GenerateField(
        {'type': 'array', 'field': 'bar_bar', 'contents': {'type': 'int'}}
      ),
    )

  def testGenerateClassField(self):
    self.assertEqual(
      'const std::optional<bool> bar',
      GenerateField(
        {'type': 'class', 'field': 'bar', 'ctype': 'std::optional<bool>'}
      ),
    )

  def testGenerateOptionalBoolField(self):
    self.assertEqual(
      'const std::optional<bool> bar',
      GenerateField({'type': 'optional_bool', 'field': 'bar'}),
    )

  def testGenerateStruct(self):
    schema = [
      {'type': 'int', 'field': 'foo_bar'},
      {'type': 'string', 'field': 'bar_foo', 'default': 'dummy'},
      {
        'type': 'array',
        'field': 'bar_bar',
        'contents': {'type': 'enum', 'ctype': 'MyEnumType'},
      },
    ]
    struct = (
      'struct MyTypeName {\n'
      '  const int foo_bar;\n'
      '  const char* const bar_foo;\n'
      '  const base::span<const MyEnumType> bar_bar;\n'
      '};\n'
    )
    self.assertEqual(struct, GenerateStruct('MyTypeName', schema))

  def testGenerateArrayOfStruct(self):
    schema = [
      {
        'type': 'array',
        'field': 'bar_bar',
        'contents': {
          'type': 'struct',
          'type_name': 'InnerTypeName',
          'fields': [
            {'type': 'string', 'field': 'key'},
            {'type': 'string', 'field': 'value'},
          ],
        },
      }
    ]
    struct = (
      'struct InnerTypeName {\n'
      '  const char* const key;\n'
      '  const char* const value;\n'
      '};\n'
      '\n'
      'struct MyTypeName {\n'
      '  const base::span<const InnerTypeName> bar_bar;\n'
      '};\n'
    )
    self.assertEqual(struct, GenerateStruct('MyTypeName', schema))

  def _Generate(self, tmpdir, name, schema, description):
    json_to_struct.GenerateStruct(
      tmpdir,
      name,
      'test_ns',
      schema,
      description,
      'desc.json',
      'schema.json',
      year=2026,
    )
    with open(os.path.join(tmpdir, name + '.h'), encoding='utf-8') as f:
      return f.read()

  def testGenerateHAutoIncludesOptionalHeader(self):
    opt_field = {'type': 'optional_bool', 'field': 'flag', 'optional': True}
    schemas = [
      {'type_name': 'Direct', 'schema': [opt_field]},
      {
        'type_name': 'NestedStruct',
        'schema': [
          {
            'type': 'struct',
            'type_name': 'Inner',
            'field': 'inner',
            'optional': True,
            'fields': [opt_field],
          }
        ],
      },
      {
        'type_name': 'NestedArrayOfStruct',
        'headers': ['base/containers/span.h'],
        'schema': [
          {
            'type': 'array',
            'field': 'items',
            'optional': True,
            'contents': {
              'type': 'struct',
              'type_name': 'Item',
              'fields': [opt_field],
            },
          }
        ],
      },
      {
        'type_name': 'ArrayOfOptionalBool',
        'headers': ['base/containers/span.h'],
        'schema': [
          {
            'type': 'array',
            'field': 'flags',
            'optional': True,
            'contents': {'type': 'optional_bool'},
          }
        ],
      },
      {
        'type_name': 'ExplicitSystemHeader',
        'system-headers': ['optional'],
        'schema': [opt_field],
      },
    ]
    with tempfile.TemporaryDirectory() as tmpdir:
      for schema in schemas:
        orig_headers = list(schema.get('headers', []))
        orig_sys_headers = list(schema.get('system-headers', []))
        header = self._Generate(
          tmpdir, schema['type_name'], schema, {'elements': {'kElem': {}}}
        )
        self.assertEqual(header.count('#include <optional>'), 1)
        self.assertEqual(schema.get('headers', []), orig_headers)
        self.assertEqual(schema.get('system-headers', []), orig_sys_headers)

      no_opt_schema = {
        'type_name': 'NoOptional',
        'schema': [{'type': 'int', 'field': 'x'}],
      }
      header = self._Generate(
        tmpdir, 'NoOptional', no_opt_schema, {'elements': {'kElem': {'x': 1}}}
      )
      self.assertNotIn('#include <optional>', header)

  def testGenerateStructRejectsMalformedDescriptionWithoutWritingFiles(self):
    schema = {
      'type_name': 'MyStruct',
      'schema': [{'type': 'optional_bool', 'field': 'flag', 'optional': True}],
    }
    bad_descriptions = (
      None,
      [],
      {'elements': None},
      {'int_variables': []},
      {'elements': {'kElem': {'flag': 'true'}}},
    )
    with tempfile.TemporaryDirectory() as tmpdir:
      for bad_desc in bad_descriptions:
        with self.subTest(bad_desc=bad_desc):
          with self.assertRaises(ValueError):
            self._Generate(tmpdir, 'BadDesc', schema, bad_desc)
          self.assertFalse(os.path.exists(os.path.join(tmpdir, 'BadDesc.h')))
          self.assertFalse(os.path.exists(os.path.join(tmpdir, 'BadDesc.cc')))


if __name__ == '__main__':
  unittest.main()
