# Copyright 2012 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Entry point for "from-source" and "from-jar" commands."""

import collections
import json
import logging
import os
import pathlib
import pickle
import shutil
import subprocess
import sys
import zipfile

from codegen import called_by_native_header
from codegen import convert_type
from codegen import header_common
from codegen import natives_header
from codegen import placeholder_gen_jni_java
from codegen import placeholder_java_type
from codegen import proxy_impl_java
from codegen import proxy_impl_kotlin
import common
import java_parse
import java_types
import kotlin_parse
import parse_common
import proxy


class NativeMethod:
  """Describes a C/C++ method that is called by Java."""

  @property
  def java_type(self):
    return self.java_class.as_type()

  def __init__(self, parsed_method, *, java_class, is_proxy, from_javap=False):
    # The Java class the containing the natives. Never a nested class.
    self.java_class = java_class
    self.is_proxy = is_proxy
    self.from_javap = from_javap
    # The method name. For non-proxy natives, this omits the "native" prefix.
    self.name = parsed_method.name
    self.capitalized_name = common.capitalize(self.name)
    self.is_test_only = _NameIsTestOnly(parsed_method.name)
    self.signature = parsed_method.signature
    self.static = self.is_proxy or parsed_method.static
    # Value of @NativeClassQualifiedName.
    self.native_class_name = parsed_method.native_class_name

    # True when an extra jclass parameter should be added.
    self.needs_implicit_array_element_class_param = (
        self.is_proxy
        and proxy.needs_implicit_array_element_class_param(self.return_type))

    if self.is_proxy:
      class_without_prefix = java_class.class_without_prefix
      # Signature with all reference types changed to "Object".
      self.proxy_signature = self.signature.to_proxy(unwrap_safe_pointers=True)
      if self.needs_implicit_array_element_class_param:
        self.proxy_signature = proxy.add_implicit_array_element_class_param(
            self.proxy_signature)
      # proxy_signature with params reordered. Does not include switch_num.
      self.muxed_signature = proxy.muxed_signature(self.proxy_signature)

      # Name to use when using per-file natives.
      # "native" prefix to not conflict with interface method names.
      self.per_file_name = f'native{self.capitalized_name}'
      # Method name within the GEN_JNI class.
      self.proxy_name = f'{class_without_prefix.to_cpp()}_{self.name}'
      # Method name within the J class (when is_hashing=True).
      # TODO(agrieve): No need to mangle before hashing.
      self.hashed_name = proxy.hashed_name(
          common.jni_mangle(
              f'{class_without_prefix.full_name_with_slashes}/{self.name}'),
          self.is_test_only)
      # Method name within the J class (when is_muxing=True).
      self.muxed_name = proxy.muxed_name(self.muxed_signature)
      # Name of C++ function that will be called from switch tables.
      self.muxed_entry_point_name = f'Muxed_{self.proxy_name}'
      # Switch statement index when multiplexing.
      self.muxed_switch_num = None

    # Set when the first param dictates this is implemented as a member
    # function of the native class given as the first parameter.
    first_param = self.params and self.params[0]
    is_long_member = (first_param and first_param.java_type.is_primitive()
                      and first_param.java_type.primitive_name == 'long'
                      and first_param.name.startswith('native'))
    is_safe_ptr_member = (first_param
                          and first_param.java_type.is_safe_pointer()
                          and first_param.name == 'self')
    if is_long_member or is_safe_ptr_member:
      self._member_first_param = first_param
    else:
      self._member_first_param = None

  @property
  def first_param_cpp_type(self):
    # Resolved lazily: the link step builds NativeMethod without a type
    # catalog, so a safe pointer token has no C++ type there.
    first_param = self._member_first_param
    if not first_param:
      return None
    if first_param.java_type.is_safe_pointer():
      backend_type = first_param.java_type.to_backend_cpp_type()
      assert backend_type.endswith('*'), (
          'Only JniPtr<T> may be used as the "self" first parameter; '
          f'got {first_param.java_type.java_class.name}.')
      return backend_type[:-1]
    if self.native_class_name:
      return self.native_class_name
    return first_param.name[len('native'):]

  @property
  def params(self):
    return self.signature.param_list

  @property
  def return_type(self):
    return self.signature.return_type

  @property
  def proxy_params(self):
    return self.proxy_signature.param_list

  @property
  def proxy_return_type(self):
    return self.proxy_signature.return_type

  @property
  def muxed_params(self):
    return self.muxed_signature.param_list

  @property
  def entry_point_return_type(self):
    return self.proxy_return_type if self.is_proxy else self.return_type

  def entry_point_params(self, jni_mode):
    """Params to use for entry point functions."""
    if not self.is_proxy:
      return self.params
    if jni_mode.is_muxing:
      return self.muxed_params
    return self.proxy_params

  def boundary_name(self, jni_mode):
    """Java name of the JNI native method."""
    if not self.is_proxy:
      if self.from_javap:
        return self.name
      return f'native{self.name}'
    if jni_mode.is_per_file:
      return f'native{self.capitalized_name}'
    if jni_mode.is_muxing:
      return self.muxed_name
    if jni_mode.is_hashing:
      return self.hashed_name
    return self.proxy_name

  def boundary_name_cpp(self, jni_mode, gen_jni_class=None):
    """C++ name of the JNI native method."""
    if not self.is_proxy:
      mangled_class_name = self.java_class.to_cpp()
    elif jni_mode.is_per_file:
      mangled_class_name = self.java_class.to_cpp() + 'Jni'
    else:
      mangled_class_name = gen_jni_class.to_cpp()

    method_name = self.boundary_name(jni_mode=jni_mode)
    mangled_method_name = common.jni_mangle(method_name)
    return f'Java_{mangled_class_name}_{mangled_method_name}'


class CalledByNative:
  """Describes a Java method that is called from C++"""

  def __init__(self,
               class_type_resolver,
               parsed_called_by_native,
               *,
               is_weak=False,
               unchecked=False):
    self.java_class = class_type_resolver.java_class
    self.is_weak = is_weak
    self.name = parsed_called_by_native.name
    self.signature = parsed_called_by_native.signature
    self.static = parsed_called_by_native.static
    self.unchecked = parsed_called_by_native.unchecked or unchecked
    self.type_params = parsed_called_by_native.type_params
    self.return_type = self.signature.return_type
    self.is_constructor = self.name == '<init>'

    # Computed once we know if overloads exist.
    self.method_id_function_name = None
    # Suffix for the kCbnIdx_ variable used in multiplexed builds.
    self.muxed_name = None
    self.is_test_only = _NameIsTestOnly(self.name)

    # Set the return type & static of constructors to for simpler codegen logic.
    if self.is_constructor:
      self.static = True
      self.return_type = self.java_class.as_type()
      # Constructors are non-static, so can use class generics, but we expose
      # them as static methods, so merge the method and class generics.
      all_params = class_type_resolver.type_params
      if all_params:
        if self.type_params:
          all_params = java_types.JavaTypeParamList(all_params +
                                                    self.type_params)
        self.type_params = all_params

  @property
  def params(self):
    return self.signature.param_list

  @property
  def mirrored_function_name(self):
    if self.is_constructor:
      return 'New'
    # Do not need to use method_id_function_name since mirror types will
    # cause overloads to work fine.
    return common.sanitize_cpp_keywords(self.name)


class JniField:

  def __init__(self, parsed_field):
    self.name = parsed_field.name
    self.java_type = parsed_field.java_type
    self.static = parsed_field.static
    self.final = parsed_field.final
    self.const_value = parsed_field.const_value

  def NeedsAccessor(self):
    # Don't need an accessor when returning a constant.
    return self.const_value is None or self.java_type.is_string()


class JniClass:

  def __init__(self, parsed_class, *, is_weak=False, unchecked=False):
    self.type_resolver = parsed_class.type_resolver
    self.java_type = java_types.JavaType(java_class=self.java_class,
                                         generics=self.type_params.get_types())

    self.fields = [JniField(f) for f in parsed_class.fields]
    called_by_natives = []
    for parsed_called_by_native in parsed_class.called_by_natives:
      called_by_natives.append(
          CalledByNative(self.type_resolver,
                         parsed_called_by_native,
                         is_weak=is_weak,
                         unchecked=unchecked))

    _AssignMethodIdFunctionNames(self.type_resolver, called_by_natives)
    self.called_by_natives = called_by_natives

  @property
  def java_class(self):
    return self.type_resolver.java_class

  @property
  def type_params(self):
    return self.type_resolver.type_params

  def has_any_statics(self, is_static=True):
    return any(f for f in self.fields if f.static == is_static) or any(
        cbn for cbn in self.called_by_natives if cbn.static == is_static)


def _NameIsTestOnly(name):
  return name.endswith(('ForTest', 'ForTests', 'ForTesting'))


def _MangleMethodName(type_resolver, name, param_types):
  # E.g. java.util.List.reversed() has overloads that return different types.
  if not param_types:
    return name
  mangled_types = []
  for java_type in param_types:
    if java_type.primitive_name:
      part = java_type.primitive_name
    else:
      part = type_resolver.contextualize(java_type.java_class).replace('.', '_')
    mangled_types.append(part + ('Array' * java_type.array_dimensions))

  return f'{name}__' + '__'.join(mangled_types)


def _AssignMethodIdFunctionNames(type_resolver, called_by_natives):
  # Mangle names for overloads with the same number of C++ parameters (for C++
  # function overloading). Non-static methods take an implicit `obj` receiver
  # (constructors already have static=True), so e.g. instance `dup()` and static
  # `dup(FileDescriptor)` share the same C++ arity.
  def key(called_by_native):
    num_params = len(called_by_native.params)
    if not called_by_native.static:
      num_params += 1
    return (called_by_native.name, num_params)

  method_counts = collections.Counter(key(x) for x in called_by_natives)

  for called_by_native in called_by_natives:
    if called_by_native.is_constructor:
      base_name = 'Constructor'
    else:
      base_name = called_by_native.name

    mangled_name = _MangleMethodName(type_resolver, base_name,
                                     called_by_native.signature.param_types)
    if method_counts[key(called_by_native)] > 1:
      method_id_function_name = mangled_name
    else:
      method_id_function_name = base_name

    called_by_native.method_id_function_name = method_id_function_name
    called_by_native.muxed_name = (
        f'{type_resolver.java_class.to_cpp()}_{mangled_name}')


class JniObject:
  """Uses the given java source file to generate the JNI header file."""

  def __init__(self,
               parsed_file,
               *,
               from_javap,
               default_namespace=None,
               javap_unchecked_exceptions=False,
               module_name=None,
               use_weak_called_by_natives=False):
    self.from_javap = from_javap
    self.use_weak_called_by_natives = use_weak_called_by_natives
    self.filename = parsed_file.filename
    self.type_resolver = parsed_file.outer_class.type_resolver
    self.module_name = module_name
    self.proxy_interface = parsed_file.proxy_interface
    self.proxy_visibility = parsed_file.proxy_visibility
    self.java_type = java_types.JavaType(
        java_class=self.java_class,
        generics=self.type_resolver.type_params.get_types())

    # These are different only for legacy reasons.
    if from_javap:
      replaced_name = self.java_class.name.replace('$', '__')
      self.jni_namespace = default_namespace or f'JNI_{replaced_name}'
    else:
      self.jni_namespace = parsed_file.jni_namespace or default_namespace

    self.jni_classes = [
        JniClass(c,
                 is_weak=use_weak_called_by_natives,
                 unchecked=javap_unchecked_exceptions)
        for c in parsed_file.classes_with_jni if c.called_by_natives or c.fields
    ]

    natives = [
        NativeMethod(m, java_class=self.java_class, is_proxy=True)
        for m in parsed_file.proxy_methods
    ]
    # Natives are already sorted by name, but we want ForTesting methods to
    # come at the end so that they do not contribute to switch number ordering.
    natives.sort(key=lambda n: n.is_test_only)

    natives.extend(
        NativeMethod(m,
                     java_class=self.java_class,
                     is_proxy=False,
                     from_javap=self.from_javap)
        for m in parsed_file.outer_class.non_proxy_methods)

    self.natives = natives

  @property
  def java_class(self):
    return self.type_resolver.java_class

  @property
  def proxy_natives(self):
    return [n for n in self.natives if n.is_proxy]

  @property
  def non_proxy_natives(self):
    return [n for n in self.natives if not n.is_proxy]

  @property
  def muxed_called_by_natives(self):
    if self.from_javap:
      return []
    ret = []
    # Omit ForTesting methods to ensure that -gc-sections will remove them in
    # non-test binaries.
    for jni_class in self.jni_classes:
      ret.extend(c for c in jni_class.called_by_natives if not c.is_test_only)
    return ret

  def IterFields(self):
    for c in self.jni_classes:
      yield from c.fields

  def RemoveTestOnlyNatives(self):
    self.natives = [n for n in self.natives if not n.is_test_only]

  def CollectClassesToBeImported(self):
    ret = set()
    for n in self.proxy_natives:
      for t in list(n.signature.param_types) + [n.return_type]:
        class_obj = t.java_class
        if class_obj is None:
          # Primitive types will be None.
          continue
        if class_obj.full_name_with_slashes.startswith('java/lang/'):
          # java.lang** are never imported.
          continue
        ret.add(class_obj)
    return sorted(ret)

  def CollectTypesToBeLazilyDefined(self):
    # Use a dict to group by JavaClass to ensure we only define each class once.
    # We need JavaTypes to capture generics.
    type_by_class = {}

    def collect(t):
      if t.is_safe_pointer():
        return
      if t.java_class and t.java_class.is_generic_type():
        collect(t.java_class.upper_bound_type)
        return
      # Arrays have enable_mirror=True, but can have no/non-mirror java_class.
      if t.java_class and t.java_class.enable_mirror():
        prev = type_by_class.setdefault(t.java_class, t)
        if prev and prev.num_generics != t.num_generics:
          raise Exception(
              'Unsupported: Two of the same class with different number of '
              f'generics. \nFirst: {prev.to_java(with_generics=True)}\n'
              f'Second: {t.to_java(with_generics=True)}')
        if t.generics:
          for g in t.generics:
            collect(g)

    def collect_sig(sig):
      collect(sig.return_type)
      for t in sig.param_types:
        collect(t)

    collect(self.java_type)
    for jni_class in self.jni_classes:
      collect(jni_class.java_type)
      for f in jni_class.fields:
        collect(f.java_type)
      for cbn in jni_class.called_by_natives:
        collect_sig(cbn.signature)

    for n in self.natives:
      collect_sig(n.signature)

    return sorted(type_by_class.values())

  def CollectClassesThatRequireAccessors(self):
    ret = set()

    def add_array_element_class(java_type):
      if java_type.is_object_array() and java_type.java_class:
        cls = (java_type.java_class.upper_bound_type.java_class if
               java_type.java_class.upper_bound_type else java_type.java_class)
        if cls:
          ret.add(cls)

    for c in self.jni_classes:
      ret.add(c.java_class)
      for f in c.fields:
        if not f.final and f.java_type.converted_type:
          add_array_element_class(f.java_type)
      # jclasses required for @JniType conversions.
      for cbn in c.called_by_natives:
        for param in cbn.params:
          # Arrays with @JniType need class accessors, but users will likely
          # need the class accessors when not using @JniType as well.
          if param.java_type.is_array():
            add_array_element_class(param.java_type)

    # jclasses required for @JniType conversions.
    for native in self.natives:
      return_type = native.return_type
      if (return_type.is_object_array() and return_type.converted_type
          and not native.needs_implicit_array_element_class_param):
        add_array_element_class(return_type)
    # Filter out those ones that have a global variable for.
    ret = [c for c in ret if c not in java_types.JCLASS_GLOBALS_CLASSES]
    ret.sort()
    return ret


def _generate_headers(jni_mode,
                      jni_obj,
                      gen_jni_class,
                      shared_header_file,
                      unshared_header_file,
                      *,
                      include_path_prefix,
                      omit_legacy_called_by_natives,
                      extra_includes=None,
                      add_natives_macro_definition=True):
  if os.path.isabs(shared_header_file):
    shared_header_file = os.path.basename(shared_header_file)
  if os.path.isabs(unshared_header_file):
    unshared_header_file = os.path.basename(unshared_header_file)

  system_includes = ['jni.h']

  preamble, epilogue = header_common.header_preamble(
      GetScriptName(),
      java_class=jni_obj.java_class,
      system_includes=system_includes,
      user_includes=[f'{include_path_prefix}java_refs.h'],
      is_shared_header=True)
  sb = common.StringBuilder()
  sb(preamble)

  with sb.section('Relevant jobject subclasses:'):
    for java_type in jni_obj.CollectTypesToBeLazilyDefined():
      called_by_native_header.jobject_subclass_definition(sb, java_type)
  sb(epilogue)
  shared_header_content = sb.to_string()

  user_includes = [f'{include_path_prefix}jni_zero_internal.h']
  if extra_includes:
    user_includes += extra_includes
  if any(f.const_value in ('Infinity', '-Infinity', 'NaN')
         for f in jni_obj.IterFields()):
    system_includes.append('limits')
  # For std::move().
  system_includes.append('utility')
  user_includes.append(os.path.basename(shared_header_file))
  preamble, epilogue = header_common.header_preamble(
      GetScriptName(),
      java_class=jni_obj.java_class,
      system_includes=system_includes,
      user_includes=user_includes)

  sb = common.StringBuilder()
  sb(preamble)

  if add_natives_macro_definition:
    natives_header.natives_macro_definition(sb, jni_mode, jni_obj,
                                            gen_jni_class, unshared_header_file)

  java_classes = jni_obj.CollectClassesThatRequireAccessors()
  if java_classes:
    with sb.section('Class Accessors'):
      header_common.class_accessors(
          sb,
          java_classes,
          is_muxing=jni_mode.is_muxing,
          use_weak_called_by_natives=jni_obj.use_weak_called_by_natives)

  has_field_getters = any(f.NeedsAccessor() for f in jni_obj.IterFields())
  if has_field_getters:
    with sb.section('FieldId Accessors'):
      for jni_class in jni_obj.jni_classes:
        for f in jni_class.fields:
          if f.NeedsAccessor():
            called_by_native_header.field_accessor(sb, jni_class, f)

  has_called_by_natives = any(c.called_by_natives for c in jni_obj.jni_classes)
  if jni_mode.is_muxing and has_called_by_natives:
    if jni_obj.use_weak_called_by_natives:
      with sb.section('Weak Native to Java functions'):
        called_by_native_header.weak_muxed_methods(sb, jni_obj.jni_classes)
    else:
      called_by_native_header.index_decls(sb, jni_obj.jni_classes)

  # from-jar's namespace (JNI_<Class> or --namespace) only wraps legacy Java_*
  # functions. from-source keeps @JNINamespace declared (even when empty) so
  # `using namespace` in DEFINE_JNI_FOR_*() and jni_zero_internal compiles when
  # the includer has not opened it yet.
  jni_namespace = (None if omit_legacy_called_by_natives and jni_obj.from_javap
                   else jni_obj.jni_namespace)
  with sb.namespace(jni_namespace, skip_newline=omit_legacy_called_by_natives):
    if has_called_by_natives and not omit_legacy_called_by_natives:
      with sb.section('Native to Java functions'):
        for jni_class in jni_obj.jni_classes:
          for cbn in jni_class.called_by_natives:
            called_by_native_header.method_definition(
                sb,
                jni_class,
                cbn,
                is_muxing=jni_mode.is_muxing and not cbn.is_test_only,
                allow_unused=jni_obj.from_javap)

  if jni_obj.jni_classes:
    with sb.section('jobject-subclass-aware definitions:'):
      with sb.namespace('jni_zero_internal'):
        if jni_namespace:
          sb(f'using namespace ::{jni_namespace};\n\n')

        for jni_class in jni_obj.jni_classes:
          for is_static in (True, False):
            if jni_class.has_any_statics(is_static=is_static):
              called_by_native_header.called_by_natives_specialization(
                  sb,
                  jni_class,
                  is_static=is_static,
                  omit_legacy_called_by_natives=omit_legacy_called_by_natives,
                  is_muxing=jni_mode.is_muxing)
      sb('\n')

      for jni_class in jni_obj.jni_classes:
        if jni_class.has_any_statics():
          called_by_native_header.called_by_natives_alias(sb, jni_class)

  sb(epilogue)
  unshared_header_content = sb.to_string()
  return shared_header_content, unshared_header_content


def GetScriptName():
  return '//third_party/jni_zero/jni_zero.py'


def _RemoveStaleHeaders(path, shared_header_names, unshared_header_names):
  if not os.path.isdir(path):
    return
  # Do not remove output files so that timestamps on declared outputs are not
  # modified unless their contents are changed (avoids reverse deps needing to
  # be rebuilt).
  preserve = set(shared_header_names + unshared_header_names)
  for root, _, files in os.walk(path):
    for f in files:
      if f not in preserve:
        file_path = os.path.join(root, f)
        if os.path.isfile(file_path) and file_path.endswith('.h'):
          os.remove(file_path)


def _RunJavap(javap_path, class_file):
  p = subprocess.run([javap_path, '-constants', class_file],
                     text=True,
                     capture_output=True)
  if p.returncode != 0:
    sys.stderr.write(p.stderr)
    p.check_returncode()
  return p.stdout


def _ParseClassFiles(jar_file, class_files, args):
  # Parse javap output.
  ret = []
  jar_file = pathlib.Path(jar_file).absolute().as_posix()
  for class_file in class_files:
    path_arg = f'jar:file://{jar_file}!/{class_file}'
    contents = _RunJavap(args.javap, path_arg)
    parsed_file = java_parse.parse_javap_data(class_file, contents)
    ret.append(
        JniObject(parsed_file,
                  from_javap=True,
                  default_namespace=args.namespace,
                  javap_unchecked_exceptions=args.unchecked_exceptions))
  return ret


def _IsKotlin(jni_obj):
  return jni_obj.filename.endswith('.kt')


def _CreateSrcJar(srcjar_path, jni_mode, gen_jni_class, jni_objs, *,
                  script_name):
  with common.atomic_output(srcjar_path) as f:
    with zipfile.ZipFile(f, 'w') as srcjar:
      for jni_obj in jni_objs:
        if not jni_obj.proxy_natives:
          continue
        if _IsKotlin(jni_obj):
          content = proxy_impl_kotlin.Generate(jni_mode,
                                               jni_obj,
                                               gen_jni_class=gen_jni_class,
                                               script_name=script_name)
          ext = 'kt'
        else:
          content = proxy_impl_java.Generate(jni_mode,
                                             jni_obj,
                                             gen_jni_class=gen_jni_class,
                                             script_name=script_name)
          ext = 'java'
        zip_path = (
            f'{jni_obj.java_class.class_without_prefix.full_name_with_slashes}'
            f'Jni.{ext}')
        common.add_to_zip_hermetic(srcjar, zip_path, data=content)

      if not jni_mode.is_per_file:
        content = placeholder_gen_jni_java.Generate(jni_objs,
                                                    gen_jni_class=gen_jni_class,
                                                    script_name=script_name)
        zip_path = f'{gen_jni_class.full_name_with_slashes}.java'
        common.add_to_zip_hermetic(srcjar, zip_path, data=content)


def _CreatePlaceholderSrcJar(srcjar_path, jni_objs, *, script_name):
  already_added = set()
  with common.atomic_output(srcjar_path) as f:
    with zipfile.ZipFile(f, 'w') as srcjar:
      for jni_obj in jni_objs:
        if not jni_obj.proxy_natives:
          continue
        main_class = jni_obj.type_resolver.java_class
        zip_path = main_class.class_without_prefix.full_name_with_slashes + '.java'
        content = placeholder_java_type.Generate(
            main_class,
            jni_obj.type_resolver.nested_classes,
            script_name=script_name,
            proxy_interface=jni_obj.proxy_interface,
            proxy_natives=jni_obj.proxy_natives)
        common.add_to_zip_hermetic(srcjar, zip_path, data=content)
        already_added.add(zip_path)
        # In rare circumstances, another file in our generate_jni list will
        # import the FooJni from another class within the same generate_jni
        # target. We want to make sure we don't make placeholders for these, but
        # we do want placeholders for all BarJni classes that aren't a part of
        # this generate_jni.
        fake_zip_path = main_class.class_without_prefix.full_name_with_slashes + 'Jni.java'
        already_added.add(fake_zip_path)

      placeholders = collections.defaultdict(list)
      # Doing this in 2 phases to ensure that the Jni classes (the ones that
      # can have @NativeMethods) all get added first, so we don't accidentally
      # write a stubbed version of the class if it's imported by another class.
      for jni_obj in jni_objs:
        for java_class in jni_obj.CollectClassesToBeImported():
          # JniPtr and JniRawPtr are already in gendeps_java; JniUniquePtr is
          # in jni_zero_java and still needs a placeholder.
          if (java_class.full_name_with_slashes.startswith('java/')
              or java_class.class_without_prefix
              in (java_types.JNI_PTR_CLASS, java_types.JNI_RAW_PTR_CLASS)):
            continue
          # TODO(mheikal): handle more than 1 nesting layer.
          if java_class.is_nested():
            placeholders[java_class.get_outer_class()].append(java_class)
          elif java_class not in placeholders:
            placeholders[java_class] = []
      for java_class, nested_classes in placeholders.items():
        zip_path = java_class.class_without_prefix.full_name_with_slashes + '.java'
        if zip_path not in already_added:
          content = placeholder_java_type.Generate(java_class,
                                                   nested_classes,
                                                   script_name=script_name)
          common.add_to_zip_hermetic(srcjar, zip_path, data=content)
          already_added.add(zip_path)


def _WriteHeaders(jni_mode,
                  jni_objs,
                  shared_header_names,
                  unshared_header_names,
                  output_dir,
                  *,
                  include_path_prefix,
                  omit_legacy_called_by_natives,
                  gen_jni_class=None,
                  extra_includes=None,
                  add_natives_macro_definition=True):
  for jni_obj, shared_header_name, unshared_header_name in zip(
      jni_objs, shared_header_names, unshared_header_names):
    shared_header_file = os.path.join(output_dir, shared_header_name)
    unshared_header_file = os.path.join(output_dir, unshared_header_name)
    try:
      shared_header_content, unshared_header_content = _generate_headers(
          jni_mode,
          jni_obj,
          gen_jni_class,
          shared_header_file,
          unshared_header_file,
          include_path_prefix=include_path_prefix,
          omit_legacy_called_by_natives=omit_legacy_called_by_natives,
          extra_includes=extra_includes,
          add_natives_macro_definition=add_natives_macro_definition)
    except Exception as e:
      common.add_note(e, f'when processing {jni_obj.filename}')
      raise

    with common.atomic_output(shared_header_file, 'w') as f:
      f.write(shared_header_content)
    with common.atomic_output(unshared_header_file, 'w') as f:
      f.write(unshared_header_content)


def _WriteResolvedTypes(resolved_types_path, jni_objs):
  resolved_classes = set()
  for obj in jni_objs:
    resolved_classes.update(obj.type_resolver.get_resolved_classes())
    for c in obj.jni_classes:
      resolved_classes.update(c.type_resolver.get_resolved_classes())

  with common.atomic_output(resolved_types_path, 'w') as f:
    f.write('\n'.join(sorted(resolved_classes)) + '\n')


def _MergeTypeCatalogs(target_catalog, new_tokens, source_desc):
  """Merges new_tokens into target_catalog, checking for conflicts."""
  for key, value in new_tokens.items():
    prev = target_catalog.get(key)
    if prev is not None and prev != value:
      raise Exception(
          f'Conflicting @JniType for {key}: {prev!r} (already loaded) vs '
          f'{value!r} (from {source_desc})')
    target_catalog[key] = value


def _LoadTypeCatalogs(dep_jni_pickles_file, dep_jni_pickles):
  """Returns the merged type catalog dict from dependency .jni.pickle files."""
  paths = []
  if dep_jni_pickles_file:
    contents = pathlib.Path(dep_jni_pickles_file).read_text().strip()
    if contents:
      paths.extend(json.loads(contents))
  if dep_jni_pickles:
    paths.extend(dep_jni_pickles)

  type_catalog = {}
  for path in dict.fromkeys(paths):
    with open(path, 'rb') as f:
      _, _, parsed_files = pickle.load(f)
    for pf in parsed_files:
      _MergeTypeCatalogs(type_catalog, pf.type_tokens, pf.filename)
  return type_catalog


def GenerateFromSource(parser, args, jni_mode):
  header_args = (args.output_dir, args.shared_header_names,
                 args.unshared_header_names)
  if any(header_args) and not all(header_args):
    parser.error(
        '--output-dir, --shared-header-name, and --unshared-header-name must '
        'either all be passed or all be omitted.')

  if args.output_dir:
    # Remove existing headers so that moving .java source files but not updating
    # the corresponding C++ include will be a compile failure (otherwise
    # incremental builds will usually not catch this).
    _RemoveStaleHeaders(args.output_dir, args.shared_header_names,
                        args.unshared_header_names)

  try:
    errors = []
    parsed_files = []
    type_catalog = _LoadTypeCatalogs(
        dep_jni_pickles_file=args.dep_jni_pickles_file,
        dep_jni_pickles=args.dep_jni_pickles)

    for f in args.input_files:
      parse_func = (kotlin_parse.parse_kotlin_file
                    if f.endswith('.kt') else java_parse.parse_java_file)
      try:
        parsed_files.append(
            parse_common.parse_file(
                f,
                parse_func,
                package_prefix=args.package_prefix,
                package_prefix_filter=args.package_prefix_filter,
                allow_private_called_by_natives=args.
                allow_private_called_by_natives,
                type_catalog=type_catalog,
                enable_safe_pointers=args.enable_safe_pointers))
      except parse_common.ParseError as e:
        errors.append(e)

    if errors:
      for e in errors:
        sys.stderr.write(f'\n--- JNI Parsing Error ---\n{e}\n')
      sys.exit(1)

    for pf in parsed_files:
      _MergeTypeCatalogs(type_catalog, pf.type_tokens, pf.filename)

    if args.enable_safe_pointers:
      java_parse.resolve_safe_pointers(parsed_files, type_catalog)

    jni_objs = [
        JniObject(x,
                  from_javap=False,
                  default_namespace=args.namespace,
                  module_name=args.module_name,
                  use_weak_called_by_natives=args.weak_called_by_natives)
        for x in parsed_files
    ]
    if args.resolved_types_path:
      _WriteResolvedTypes(args.resolved_types_path, jni_objs)
  except parse_common.ParseError as e:
    sys.stderr.write(f'{e}\n')
    sys.exit(1)

  if args.output_dir:
    gen_jni_class = proxy.get_gen_jni_class(
        short=jni_mode.is_hashing or jni_mode.is_muxing,
        name_prefix=args.module_name,
        package_prefix=args.package_prefix,
        package_prefix_filter=args.package_prefix_filter)

    _WriteHeaders(
        jni_mode,
        jni_objs,
        args.shared_header_names,
        args.unshared_header_names,
        args.output_dir,
        include_path_prefix=args.include_path_prefix,
        omit_legacy_called_by_natives=args.omit_legacy_called_by_natives,
        gen_jni_class=gen_jni_class,
        extra_includes=args.extra_includes)

  jni_objs_with_proxy_natives = [x for x in jni_objs if x.proxy_natives]
  # Write .srcjar
  if args.srcjar_path:
    if jni_objs_with_proxy_natives:
      gen_jni_class = proxy.get_gen_jni_class(
          short=False,
          name_prefix=args.module_name,
          package_prefix=args.package_prefix,
          package_prefix_filter=args.package_prefix_filter)
      _CreateSrcJar(args.srcjar_path,
                    jni_mode,
                    gen_jni_class,
                    jni_objs_with_proxy_natives,
                    script_name=GetScriptName())
    else:
      # Only @CalledByNatives.
      zipfile.ZipFile(args.srcjar_path, 'w').close()
  if args.jni_pickle:
    with common.atomic_output(args.jni_pickle, 'wb') as f:
      pickle.dump((args.module_name, args.weak_called_by_natives, parsed_files),
                  f,
                  protocol=pickle.HIGHEST_PROTOCOL)

  if args.placeholder_srcjar_path:
    if jni_objs_with_proxy_natives:
      _CreatePlaceholderSrcJar(args.placeholder_srcjar_path,
                               jni_objs_with_proxy_natives,
                               script_name=GetScriptName())
    else:
      zipfile.ZipFile(args.placeholder_srcjar_path, 'w').close()


def GenerateFromJar(parser, args, jni_mode):
  if not args.javap:
    args.javap = shutil.which('javap')
    if not args.javap:
      parser.error('Could not find "javap" on your PATH. Use --javap to '
                   'specify its location.')

  # Remove existing headers so that moving .java source files but not updating
  # the corresponding C++ include will be a compile failure (otherwise
  # incremental builds will usually not catch this).
  _RemoveStaleHeaders(args.output_dir, args.shared_header_names,
                      args.unshared_header_names)

  try:
    jni_objs = _ParseClassFiles(args.jar_file, args.input_files, args)
  except parse_common.ParseError as e:
    sys.stderr.write(f'{e}\n')
    sys.exit(1)

  _WriteHeaders(
      jni_mode,
      jni_objs,
      args.shared_header_names,
      args.unshared_header_names,
      args.output_dir,
      include_path_prefix=args.include_path_prefix,
      omit_legacy_called_by_natives=args.omit_legacy_called_by_natives,
      extra_includes=args.extra_includes,
      add_natives_macro_definition=False)
