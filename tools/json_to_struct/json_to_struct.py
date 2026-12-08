#!/usr/bin/env python3
# Copyright 2012 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

# Format for the JSON schema file:
# {
#   "type_name": "DesiredCStructName",
#   "system-headers": [   // Optional list of system headers to be included by
#     "header"            // the .h.
#   ],
#   "headers": [          // Optional list of headers to be included by the .h.
#     "path/to/header.h"
#   ],
#   "schema": [           // Fields of the generated structure.
#     {
#       "field": "my_enum_field",
#       "type": "enum",   // Either: int, bool, optional_bool, string, string16,
#                         // enum, class, array, struct.
#       "default": "RED", // Optional. Cannot be used for array.
#       "ctype": "Color"  // Only for enum, specify the C type.
#     },
#     {
#       "field": "my_int_array_field",  // my_int_array_field_size will also
#       "type": "array",                // be generated.
#       "contents": {
#         "type": "int"   // Either: int, bool, optional_bool, string, string16,
#                         // enum, class, struct.
#       }
#     },
#     {
#       "field": "my_struct_field",
#       "type_name": "PointStuct",
#       "type": "struct",
#       "fields": [
#         {"field": "x", "type": "int"},
#         {"field": "y", "type": "int"}
#       ]
#     },
#     ...
#   ]
# }
#
# Format for the JSON description file:
# {
#   "int_variables": {    // An optional list of constant int variables.
#     "kDesiredConstantName": 45
#   },
#   "elements": {         // All the elements for which to create static
#                         // initialization code in the .cc file.
#     "my_const_variable": {
#       "my_int_field": 10,
#       "my_string_field": "foo bar",
#       "my_enum_field": "BLACK",
#       "my_int_array_field": [ 1, 2, 3, 5, 7 ],
#       "my_struct_field": {"x": 1, "y": 2}
#     },
#     "my_other_const_variable": {
#       ...
#     }
#   }
# }

from datetime import datetime
import io
import json
import optparse
import os.path
import re
import sys

_script_path = os.path.realpath(__file__)

sys.path.insert(0, os.path.normpath(_script_path + "/../../json_comment_eater"))
try:
  import json_comment_eater
finally:
  sys.path.pop(0)

from aggregation import AggregationKind
from aggregation import GenerateCCAggregation
from aggregation import GenerateHHAggregation
from aggregation import GetAggregationDetails
import class_generator
import element_generator
import java_element_generator
import struct_generator


HEAD = """// Copyright %d The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// GENERATED FROM THE SCHEMA DEFINITION AND DESCRIPTION IN
//   %s
//   %s
// using json_to_struct.py. DO NOT EDIT.

"""


def _GenerateHeaderGuard(h_filename):
  """Generates the string used in #ifndef guarding the header file."""
  result = re.sub('[%s\\\\.]' % os.sep, '_', h_filename.upper())
  return re.sub('^_*', '', result) + '_'  # Remove leading underscores.


def _SchemaUsesOptionalBool(fields):
  """Returns True if any schema field (including nested) is optional_bool."""
  for field_info in fields:
    field_type = field_info.get('type')
    if field_type == 'optional_bool':
      return True
    if field_type == 'struct' and _SchemaUsesOptionalBool(
      field_info.get('fields', [])
    ):
      return True
    if field_type == 'array' and 'contents' in field_info:
      if _SchemaUsesOptionalBool([field_info['contents']]):
        return True
  return False


def _RenderH(fileroot, head, namespace, schema, description):
  """Renders the .h file containing the structure definition from the schema."""
  aggregation = GetAggregationDetails(description)
  int_variables = element_generator.ValidateIntVariables(description)
  elements = element_generator.ValidateDictField(description, 'elements')
  struct_def = struct_generator.GenerateStruct(
    schema['type_name'], schema['schema']
  )
  aggregated = GenerateHHAggregation(schema['type_name'], aggregation)

  h_filename = fileroot + '.h'
  buf = io.StringIO()
  buf.write(head)

  header_guard = _GenerateHeaderGuard(h_filename)
  buf.write('#ifndef %s\n' % header_guard)
  buf.write('#define %s\n' % header_guard)
  buf.write('\n')

  if aggregation.kind == AggregationKind.ARRAY:
    buf.write('#include <array>\n')
  buf.write('#include <cstddef>\n')
  buf.write('\n')

  system_headers = list(dict.fromkeys(schema.get('system-headers', [])))
  if (
    _SchemaUsesOptionalBool(schema['schema'])
    and 'optional' not in system_headers
  ):
    system_headers.append('optional')
  if system_headers:
    for header in system_headers:
      buf.write('#include <%s>\n' % header)
    buf.write('\n')

  headers = list(schema.get('headers', []))
  if aggregation.kind == AggregationKind.MAP:
    headers.append('base/containers/fixed_flat_map.h')

  if aggregation.kind != AggregationKind.NONE:
    headers.append('base/memory/raw_ptr.h')

  for header in sorted(set(headers)):
    buf.write('#include "%s"\n' % header)
  buf.write('\n')

  if namespace:
    buf.write('namespace %s {\n' % namespace)
    buf.write('\n')

  buf.write(struct_def)
  buf.write('\n')

  for var_name in int_variables.keys():
    buf.write('extern const int %s;\n' % var_name)

  # Generate forward declarations of all elements.
  if aggregation.export_items:
    buf.write('\n')
    for element_name in elements.keys():
      buf.write('extern const %s %s;\n' % (schema['type_name'], element_name))

  if aggregated:
    buf.write(aggregated)

  if namespace:
    buf.write('\n')
    buf.write('}  // namespace %s\n' % namespace)

  buf.write('\n')
  buf.write('#endif  // %s\n' % header_guard)
  return buf.getvalue()


def _RenderCC(fileroot, head, namespace, schema, description):
  """Renders the .cc file containing static initializers from description."""
  aggregation = GetAggregationDetails(description)
  elements_code = element_generator.GenerateElements(
    schema['type_name'], schema['schema'], description
  )
  aggregated = GenerateCCAggregation(schema['type_name'], aggregation)

  buf = io.StringIO()
  buf.write(head)

  buf.write('#include "%s"\n' % (fileroot + '.h'))
  buf.write('\n')

  if namespace:
    buf.write('namespace %s {\n' % namespace)
    buf.write('\n')

  if not aggregation.export_items:
    buf.write('namespace {\n')
    buf.write('\n')

  buf.write(elements_code)

  if not aggregation.export_items:
    buf.write('\n}  // anonymous namespace \n\n')

  if aggregated:
    buf.write(aggregated)

  if namespace:
    buf.write('\n')
    buf.write('}  // namespace %s\n' % namespace)
  return buf.getvalue()


def _GenerateJava(basepath, fileroot, head, package, schema, description):
  """Generates the .java file containing the static initializers for the
  of the elements specified in the description.

  Args:
    basepath: The base directory in which files are generated.
    fileroot: The filename and path, relative to basepath, of the file to
        create, without an extension.
    head: The string to output as the header of the .cc file.
    package: A string corresponding to the Java package to use.
    schema: A dict containing the schema. See comment at the top of this file.
    description: A dict containing the description. See comment at the top of
        this file.
  """
  inner_classes = class_generator.GenerateInnerClasses(
    schema['type_name'], schema['schema']
  )
  elements_code = java_element_generator.GenerateElements(
    schema['type_name'], schema['schema'], description
  )

  with io.open(
    os.path.join(basepath, fileroot + '.java'), 'w', encoding='utf-8'
  ) as f:
    f.write(head)

    if package:
      f.write('package %s;\n' % package)
      f.write('\n')

    f.write('public class GeneratedFieldtrialTestingConfigVariations {\n')
    f.write(inner_classes)
    f.write(elements_code)
    f.write('} // class GeneratedFieldtrialTestingConfigVariations\n')


def _Load(filename):
  """Loads a JSON file int a Python object and return this object."""
  # TODO(beaudoin): When moving to Python 2.7 use object_pairs_hook=OrderedDict.
  with io.open(filename, 'r', encoding='utf-8') as handle:
    result = json.loads(json_comment_eater.Nom(handle.read()))
  return result


def GenerateClass(
  basepath,
  output_root,
  package,
  schema,
  description,
  description_filename,
  schema_filename,
  year=None,
):
  """Generates a Java class from a JSON description.

  Args:
    basepath: The base directory in which files are generated.
    output_root: The filename and path, relative to basepath, of the file to
        create, without an extension.
    package: A string corresponding to the Java package to use.
    schema: A dict containing the schema. See comment at the top of this file.
    description: A dict containing the description. See comment at the top of
        this file.
    description_filename: The description filename. This is added to the
        header of the outputted files.
    schema_filename: The schema filename. This is added to the header of the
        outputted files.
    year: Year to display next to the copy-right in the header.
  """
  year = int(year) if year else datetime.now().year
  head = HEAD % (year, schema_filename, description_filename)
  _GenerateJava(basepath, output_root, head, package, schema, description)


def GenerateStruct(
  basepath,
  output_root,
  namespace,
  schema,
  description,
  description_filename,
  schema_filename,
  year=None,
):
  """Generates a C++ struct from a JSON description.

  Args:
    basepath: The base directory in which files are generated.
    output_root: The filename and path, relative to basepath, of the file to
        create, without an extension.
    namespace: A string corresponding to the C++ namespace to use.
    schema: A dict containing the schema. See comment at the top of this file.
    description: A dict containing the description. See comment at the top of
        this file.
    description_filename: The description filename. This is added to the
        header of the outputted files.
    schema_filename: The schema filename. This is added to the header of the
        outputted files.
    year: Year to display next to the copy-right in the header.
  """
  year = int(year) if year else datetime.now().year
  head = HEAD % (year, schema_filename, description_filename)
  h_content = _RenderH(output_root, head, namespace, schema, description)
  cc_content = _RenderCC(output_root, head, namespace, schema, description)
  with io.open(
    os.path.join(basepath, output_root + '.h'), 'w', encoding='utf-8'
  ) as f:
    f.write(h_content)
  with io.open(
    os.path.join(basepath, output_root + '.cc'), 'w', encoding='utf-8'
  ) as f:
    f.write(cc_content)


if __name__ == '__main__':
  parser = optparse.OptionParser(
    description='Generates an C++ array of struct from a JSON description.',
    usage='usage: %prog [option] -s schema description',
  )
  parser.add_option(
    '-b', '--destbase', help='base directory of generated files.'
  )
  parser.add_option(
    '-d',
    '--destdir',
    help='directory to output generated files, relative to destbase.',
  )
  parser.add_option(
    '-n',
    '--namespace',
    help='C++ namespace for generated files. e.g search_providers.',
  )
  parser.add_option(
    '-s', '--schema', help='path to the schema file, mandatory.'
  )
  parser.add_option('-o', '--output', help='output filename, ')
  (opts, args) = parser.parse_args()

  if not opts.schema:
    parser.error('You must specify a --schema.')

  description_filename = os.path.normpath(args[0])
  root, ext = os.path.splitext(description_filename)
  shortroot = opts.output if opts.output else os.path.split(root)[1]
  if opts.destdir:
    output_root = os.path.join(os.path.normpath(opts.destdir), shortroot)
  else:
    output_root = shortroot

  if opts.destbase:
    basepath = os.path.normpath(opts.destbase)
  else:
    basepath = ''

  schema = _Load(opts.schema)
  description = _Load(description_filename)
  GenerateStruct(
    basepath,
    output_root,
    opts.namespace,
    schema,
    description,
    description_filename,
    opts.schema,
  )
