# Copyright 2024 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Codegen related to @JniType."""

from codegen import header_common
import common
import java_types


def to_jni_expression(sb: common.StringBuilder,
                      rvalue: str,
                      java_type: java_types.JavaType,
                      clazz_snippet=None):
  """Writes a ToJniType() expression to |sb|.

  Args:
    rvalue: Snippet to use as input to ToJniType().
    java_type: Type containing the @JniType annotation.
    clazz_snippet: Snippet to use as the second parameter for object array
        conversions when the element class must be passed from Java.
  """
  assert java_type.converted_type
  if java_type.array_dimensions > 1:
    raise Exception(
        '@JniType() for multi-dimensional arrays are not yet supported. '
        'Found ' + java_type.converted_type)
  jtype = java_type.to_jni_cpp_type()
  sb(f'jni_zero::ToJniType<{jtype}>')
  with sb.param_list() as plist:
    plist += [rvalue]
    if java_type.is_object_array():
      if clazz_snippet:
        plist += [clazz_snippet]
      else:
        plist += [header_common.class_accessor_expression(java_type.java_class)]


def to_jni_assignment(sb: common.StringBuilder, dest_var_name: str,
                      src_var_name: str, java_type: java_types.JavaType):
  """Writes a ToJniType() assignment to |sb|."""
  with sb.statement():
    jtype = java_type.to_jni_cpp_type()
    if java_type.is_primitive():
      sb(f'{jtype} {dest_var_name} = ')
    else:
      sb(f'::jni_zero::ScopedJavaLocalRef<{jtype}> {dest_var_name} = ')
    to_jni_expression(sb, src_var_name, java_type)


def from_jni_expression(sb: common.StringBuilder,
                        rvalue: str,
                        java_type: java_types.JavaType,
                        release_ref=False):
  """Writes a FromJniType() expression to |sb|.

  Args:
    rvalue: Snippet to use as input to FromJniType().
    java_type: Type containing the @JniType annotation.
    release_ref: Whether |rvalue| is a newly-created local ref to be released.
  """
  T = java_type.converted_type
  assert T
  if java_type.array_dimensions > 1:
    raise Exception(
        '@JniType() for multi-dimensional arrays are not yet supported. '
        'Found ' + T)
  if java_type.is_primitive():
    # CallBooleanMethod / GetBooleanField return jboolean (uint8_t), so cast to
    # bool to ensure FromJniType deduces bool rather than uint8_t.
    if java_type.primitive_name == 'boolean':
      rvalue = f'static_cast<bool>({rvalue})'
    sb(f'jni_zero::FromJniType<{T}>')
    sb.param_list([rvalue])
    return

  jtype = java_type.to_jni_cpp_type()
  if jtype != 'jobject':
    rvalue = f'static_cast<{jtype}>({rvalue})'

  if release_ref:
    rvalue = f'jni_zero::AdoptRef(env, {rvalue})'
  else:
    rvalue = f'jni_zero::CreateLeaky(env, {rvalue})'
  sb(f'jni_zero::FromJniType<{T}>')
  sb.param_list([rvalue])
