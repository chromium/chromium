# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import json
import re
import class_generator
import element_generator

_INDENT = '    '
_JAVA_QUALIFIED_IDENTIFIER_RE = re.compile(
  r'[A-Za-z_][A-Za-z0-9_]*(?:\.[A-Za-z_][A-Za-z0-9_]*)*'
)


def _ValidateJavaClassValue(value):
  if not isinstance(value, str) or not _JAVA_QUALIFIED_IDENTIFIER_RE.fullmatch(
    value
  ):
    raise ValueError(
      f'Expected bool or Java identifier for class field, got {value!r}'
    )


def _GenerateString(content, indent='  '):
  """Generates an UTF-8 string to be included in a static structure initializer.
  If content is not specified, uses NULL.
  """
  if content is None:
    return indent + 'null,'
  if not isinstance(content, str):
    raise ValueError(f'Expected str for string field, got {content!r}')
  # json.dumps(ensure_ascii=True) quotes the string and escapes characters so
  # generated Java string literals cannot break out under JLS §3.3/§3.10.6.
  return indent + '%s,' % json.dumps(content, ensure_ascii=True)


def _GenerateArrayVariableName(element_name, field_name, field_name_count):
  """Generates a unique variable name for an array variable."""
  var = '%s_%s' % (element_name, field_name)
  if var not in field_name_count:
    field_name_count[var] = 0
    return var
  new_var = '%s_%d' % (var, field_name_count[var])
  field_name_count[var] += 1
  return new_var


def _GenerateArray(element_name, field_info, content, indent, field_name_count):
  """Generates an array created inline in a constructor call. If content is
  not specified, null is used.
  """
  if content is None:
    return indent + 'null,'
  if not isinstance(content, list):
    raise ValueError(f'Expected list for array field, got {content!r}')

  lines = []

  array_field = class_generator.GenerateField(
    {**field_info['contents'], 'field': ''}
  )
  array_type = array_field[: array_field.find(' ')]
  lines.append(indent + 'new %s[]{' % array_type)
  for subcontent in content:
    lines.append(
      _GenerateFieldContent(
        element_name,
        field_info['contents'],
        subcontent,
        indent + _INDENT,
        field_name_count,
      )
    )
  lines.append(indent + '},')
  return '\n'.join(lines)


def _GenerateClass(element_name, field_info, content, indent, field_name_count):
  """Generates a class to be used in a constructor call. If content is not
  specified, use null.
  """
  if content is None:
    return indent + 'null,'
  if not isinstance(content, dict):
    raise ValueError(f'Expected dict for struct field, got {content!r}')

  lines = []

  fields = field_info['fields']
  class_name = field_info['type_name']
  lines.append(indent + 'new ' + class_name + '(')
  for field in fields:
    subcontent = content.get(field['field'])
    lines.append(
      _GenerateFieldContent(
        element_name, field, subcontent, indent + _INDENT, field_name_count
      )
    )

  # remove the trailing comma for the last parameter
  lines[-1] = lines[-1][:-1]
  lines.append(indent + '),')

  return '\n'.join(lines)


def _GenerateFieldContent(
  element_name, field_info, content, indent, field_name_count
):
  """Generate the content of a field to be included in the constructor call. If
  the field's content is not specified, uses the default value if one exists.
  """
  if content is None:
    content = field_info.get('java_default', None)

  java_type = field_info['type']
  if java_type == 'optional_bool':
    if content is None:
      return indent + 'null,'
    elif isinstance(content, bool):
      return '%s%s,' % (indent, str(content).lower())
    else:
      raise ValueError(
        f'Expected bool or None for optional_bool field, got {content!r}'
      )
  elif java_type == 'int':
    element_generator.ValidateInt(content)
    return '%s%d,' % (indent, content)
  elif java_type == 'class':
    if isinstance(content, bool):
      return '%s%s,' % (indent, str(content).lower())
    _ValidateJavaClassValue(content)
    return '%s%s,' % (indent, content)
  elif java_type == 'enum':
    # TODO(peilinwang) temporarily treat enums as strings. Maybe use a
    # different schema? Right now these scripts are only used for generating
    # fieldtrial testing configs.
    element_generator.ValidateQualifiedIdentifier(content, 'enum field')
    return '%s%s,' % (indent, json.dumps(content, ensure_ascii=True))
  elif java_type == 'string':
    return _GenerateString(content, indent)
  elif java_type == 'string16':
    raise RuntimeError('Generating a UTF16 java String is not supported yet.')
  elif java_type == 'array':
    return _GenerateArray(
      element_name, field_info, content, indent, field_name_count
    )
  elif java_type == 'struct':
    return _GenerateClass(
      element_name, field_info, content, indent, field_name_count
    )
  else:
    raise RuntimeError('Unknown field type "%s"' % java_type)


def _GenerateElement(
  type_name, schema, element_name, element, field_name_count
):
  """Generate the constructor call for one element."""
  element_generator.ValidateIdentifier(element_name, 'element name')
  if not isinstance(element, dict):
    raise ValueError(
      f'Expected dict for element {element_name!r}, got {element!r}'
    )
  lines = []
  lines.append(
    _INDENT + 'public static final %s %s = ' % (type_name, element_name)
  )
  lines.append(2 * _INDENT + 'new %s(' % (type_name))
  for field_info in schema:
    content = element.get(field_info['field'], None)
    if content == None and not field_info.get('optional', False):
      raise RuntimeError(
        'Mandatory field "%s" omitted in element "%s".'
        % (field_info['field'], element_name)
      )
    lines.append(
      _GenerateFieldContent(
        element_name, field_info, content, 2 * _INDENT, field_name_count
      )
    )

  # remove the trailing comma for the last parameter
  lines[-1] = lines[-1][:-1]
  lines.append(2 * _INDENT + ');')
  return '\n'.join(lines)


def GenerateElements(type_name, schema, description, field_name_count=None):
  """Generate the static initializers for all the elements in the
  description['elements'] dictionary, as well as for any variables in
  description['int_variables']. All elements in description['elements']
  will be generated as a public static final int/class.
  """
  if field_name_count is None:
    field_name_count = {}
  int_variables = element_generator.ValidateIntVariables(description)
  elements = element_generator.ValidateDictField(description, 'elements')

  result = []
  for var_name, value in int_variables.items():
    result.append('public static final int %s = %d;' % (var_name, value))
  result.append('')

  for element_name, element in elements.items():
    result.append(
      _GenerateElement(
        type_name, schema, element_name, element, field_name_count
      )
    )
    result.append('')
  return '\n'.join(result)
