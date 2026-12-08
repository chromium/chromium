# Copyright 2012 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import re
import struct_generator

# Linear-time patterns for validating unquoted C++ identifiers/references.
_CPP_IDENTIFIER_RE = re.compile(r'[A-Za-z_][A-Za-z0-9_]*')
_CPP_QUALIFIED_IDENTIFIER_RE = re.compile(
  r'(?:::)?[A-Za-z_][A-Za-z0-9_]*(?:::[A-Za-z_][A-Za-z0-9_]*)*'
)
_CPP_CLASS_VALUE_RE = re.compile(
  r'&?(?:::)?[A-Za-z_][A-Za-z0-9_]*(?:::[A-Za-z_][A-Za-z0-9_]*)*'
)

_C_STRING_ESCAPES = {
  0x08: r'\b',
  0x09: r'\t',
  0x0A: r'\n',
  0x0C: r'\f',
  0x0D: r'\r',
  0x22: r'\"',
  0x5C: r'\\',
}
_ASCII_HEX_DIGITS = frozenset(b'0123456789abcdefABCDEF')


def ValidateIdentifier(name, context='identifier'):
  if not isinstance(name, str) or not _CPP_IDENTIFIER_RE.fullmatch(name):
    raise ValueError(f'Expected valid {context}, got {name!r}')


def ValidateQualifiedIdentifier(name, context='qualified identifier'):
  if not isinstance(name, str) or not _CPP_QUALIFIED_IDENTIFIER_RE.fullmatch(
    name
  ):
    raise ValueError(f'Expected valid {context}, got {name!r}')


def _ValidateClassValue(value, context='C++ reference'):
  if not isinstance(value, str) or not _CPP_CLASS_VALUE_RE.fullmatch(value):
    raise ValueError(f'Expected bool or {context}, got {value!r}')


def ValidateDictField(mapping, key):
  """Returns mapping[key] (or {} if absent) as a dict."""
  if key not in mapping:
    return {}
  value = mapping[key]
  if not isinstance(value, dict):
    raise ValueError(f'Expected dict for {key}, got {value!r}')
  return value


def ValidateInt(value, context='int field'):
  if not isinstance(value, int) or isinstance(value, bool):
    raise ValueError(f'Expected int for {context}, got {value!r}')


def ValidateIntVariables(description):
  """Returns validated description['int_variables'] (or {} if absent)."""
  if not isinstance(description, dict):
    raise ValueError(f'Expected dict for description, got {description!r}')
  int_variables = ValidateDictField(description, 'int_variables')
  for var_name, value in int_variables.items():
    ValidateIdentifier(var_name, 'int variable name')
    ValidateInt(value, f'int variable {var_name!r}')
  return int_variables


def EncodeCString(content):
  """Encodes a Python str as a C++ UTF-8 string literal ("...")."""
  if not isinstance(content, str):
    raise ValueError(f'Expected str for string field, got {content!r}')
  raw = content.encode('utf-8')
  parts = ['"']
  for i, byte in enumerate(raw):
    if byte in _C_STRING_ESCAPES:
      parts.append(_C_STRING_ESCAPES[byte])
    elif 0x20 <= byte <= 0x7E:
      parts.append(chr(byte))
    else:
      parts.append(f'\\x{byte:02x}')
      # Close and reopen the string literal if the next byte is a hex digit so
      # C++ does not greedily consume it as part of the \x escape.
      if i + 1 < len(raw) and raw[i + 1] in _ASCII_HEX_DIGITS:
        parts.append('" "')
  parts.append('"')
  return ''.join(parts)


def _EncodeCString16(content):
  """Encodes a Python str as a C++ UTF-16 string literal (u"...")."""
  if not isinstance(content, str):
    raise ValueError(f'Expected str for string16 field, got {content!r}')
  raw = content.encode('utf-16-be')
  parts = ['u"']
  for i in range(0, len(raw), 2):
    code_unit = (raw[i] << 8) | raw[i + 1]
    if code_unit in _C_STRING_ESCAPES:
      parts.append(_C_STRING_ESCAPES[code_unit])
    elif 0x20 <= code_unit <= 0x7E:
      parts.append(chr(code_unit))
    else:
      # Close and reopen the string literal after the 4 hex digits so C++
      # does not greedily consume following hex characters as part of \x.
      parts.append(f'\\x{code_unit:04x}" u"')
  parts.append('"')
  return ''.join(parts)


def _GenerateString(content, lines, indent='  '):
  """Generates an UTF-8 string to be included in a static structure initializer.
  If content is not specified, uses nullptr.
  """
  if content is None:
    lines.append(indent + 'nullptr,')
  else:
    lines.append(indent + '%s,' % EncodeCString(content))


def _GenerateString16(content, lines, indent='  '):
  """Generates an UTF-16 string to be included in a static structure
  initializer. If content is not specified, uses nullptr.
  """
  if content is None:
    lines.append(indent + 'nullptr,')
  else:
    lines.append(indent + '%s,' % _EncodeCString16(content))


def _GenerateArrayVariableName(element_name, field_name, field_name_count):
  # Generates a unique variable name for an array variable.
  var = 'array_%s_%s' % (element_name, field_name)
  if var not in field_name_count:
    field_name_count[var] = 0
    return var
  new_var = '%s_%d' % (var, field_name_count[var])
  field_name_count[var] += 1
  return new_var


def _GenerateArray(
  element_name, field_info, content, lines, indent, field_name_count
):
  """Generates an array to be included in a static structure initializer. If
  content is not specified, uses nullptr. The array is assigned to a temporary
  variable which is initialized before the structure.
  """
  if content is not None and not isinstance(content, list):
    raise ValueError(f'Expected list for array field, got {content!r}')
  if not content:
    lines.append(indent + '{},')
    return

  # Create a new array variable and use it in the structure initializer.
  # This prohibits nested arrays. Add a clash detection and renaming mechanism
  # to solve the problem.
  var = _GenerateArrayVariableName(
    element_name, field_info['field'], field_name_count
  )
  lines.append(indent + '%s,' % var)
  # Generate the array content.
  array_lines = []
  field_info['contents']['field'] = var
  array_lines.append(
    struct_generator.GenerateField(field_info['contents']) + '[] = {'
  )
  for subcontent in content:
    GenerateFieldContent(
      element_name,
      field_info['contents'],
      subcontent,
      array_lines,
      indent,
      field_name_count,
    )
  array_lines.append('};')
  # Prepend the generated array so it is initialized before the structure.
  lines.reverse()
  array_lines.reverse()
  lines.extend(array_lines)
  lines.reverse()


def _GenerateStruct(
  element_name, field_info, content, lines, indent, field_name_count
):
  """Generates a struct to be included in a static structure initializer. If
  content is not specified, uses {}.
  """
  if content is None:
    lines.append(indent + '{},')
    return
  if not isinstance(content, dict):
    raise ValueError(f'Expected dict for struct field, got {content!r}')

  fields = field_info['fields']
  lines.append(indent + '{')
  for field in fields:
    subcontent = content.get(field['field'])
    GenerateFieldContent(
      element_name, field, subcontent, lines, '  ' + indent, field_name_count
    )
  lines.append(indent + '},')


def GenerateFieldContent(
  element_name, field_info, content, lines, indent, field_name_count
):
  """Generate the content of a field to be included in the static structure
  initializer. If the field's content is not specified, uses the default value
  if one exists.
  """
  if content is None:
    content = field_info.get('default', None)
  type = field_info['type']
  if type == 'bool':
    if not isinstance(content, bool):
      raise ValueError(f'Expected bool for bool field, got {content!r}')
    lines.append('%s%s,' % (indent, str(content).lower()))
  elif type == 'optional_bool':
    if content is None:
      lines.append(indent + 'std::nullopt,')
    elif isinstance(content, bool):
      lines.append('%s%s,' % (indent, str(content).lower()))
    else:
      raise ValueError(
        f'Expected bool or None for optional_bool field, got {content!r}'
      )
  elif type == 'int':
    ValidateInt(content)
    lines.append('%s%d,' % (indent, content))
  elif type == 'enum':
    ValidateQualifiedIdentifier(content, 'enum field')
    lines.append('%s%s,' % (indent, content))
  elif type == 'class':
    if isinstance(content, bool):
      lines.append('%s%s,' % (indent, str(content).lower()))
    else:
      _ValidateClassValue(content, 'C++ reference for class field')
      lines.append('%s%s,' % (indent, content))
  elif type == 'string':
    _GenerateString(content, lines, indent)
  elif type == 'string16':
    _GenerateString16(content, lines, indent)
  elif type == 'array':
    _GenerateArray(
      element_name, field_info, content, lines, indent, field_name_count
    )
  elif type == 'struct':
    _GenerateStruct(
      element_name, field_info, content, lines, indent, field_name_count
    )
  else:
    raise RuntimeError('Unknown field type "%s"' % type)


def GenerateElement(type_name, schema, element_name, element, field_name_count):
  """Generate the static structure initializer for one element."""
  ValidateIdentifier(element_name, 'element name')
  if not isinstance(element, dict):
    raise ValueError(
      f'Expected dict for element {element_name!r}, got {element!r}'
    )
  lines = []
  lines.append('const %s %s = {' % (type_name, element_name))
  for field_info in schema:
    content = element.get(field_info['field'], None)
    if content == None and not field_info.get('optional', False):
      raise RuntimeError(
        'Mandatory field "%s" omitted in element "%s".'
        % (field_info['field'], element_name)
      )
    GenerateFieldContent(
      element_name, field_info, content, lines, '  ', field_name_count
    )
  lines.append('};')
  return '\n'.join(lines)


def GenerateElements(type_name, schema, description, field_name_count=None):
  """Generate the static structure initializer for all the elements in the
  description['elements'] dictionary, as well as for any variables in
  description['int_variables'].
  """
  if field_name_count is None:
    field_name_count = {}
  int_variables = ValidateIntVariables(description)
  elements = ValidateDictField(description, 'elements')

  result = []
  for var_name, value in int_variables.items():
    result.append('const int %s = %d;' % (var_name, value))
  result.append('')

  for element_name, element in elements.items():
    result.append(
      GenerateElement(
        type_name, schema, element_name, element, field_name_count
      )
    )
    result.append('')
  return '\n'.join(result)
