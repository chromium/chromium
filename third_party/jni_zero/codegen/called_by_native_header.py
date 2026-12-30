# Copyright 2024 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Codegen for calling Java methods from C++."""

from codegen import convert_type
from codegen import header_common
import common
import java_types


class _StringPool:
  """Builds a sorted contiguous string pool with embedded null terminators."""

  def __init__(self, name, num_bits, strings):
    assert num_bits in (16, 32)
    self.name = name
    self._offsets = {}
    self._strings = []
    self._num_bits = num_bits

    offset = 0
    for s in sorted(set(strings)):
      self._offsets[s] = offset
      self._strings.append(s)
      offset += len(s.encode('utf-8')) + 1

    max_offset = 2**num_bits
    if offset >= max_offset:
      raise Exception(f'Overflow: {name} string pool size '
                      f'({offset}) exceeds uint{num_bits}_t max ({max_offset})')

  def offset_for(self, s):
    return self._offsets[s]

  def write_offsets_array(self, sb, keys):
    name = self.name.replace('StringPool', 'Offsets')
    assert name != self.name, name
    offsets = self._offsets
    sb(f'extern const uint{self._num_bits}_t {name}[{len(keys)}] = {{')
    for key in keys:
      sb(f'\n    {offsets[key]},')
    sb('};\n')

  def write_values(self, sb):
    strings = self._strings
    if not strings:
      sb(f'extern const char {self.name}[] = "";\n')
    else:
      sb(f'extern const char {self.name}[] =')
      for s in self._strings:
        escaped = s.replace('\\', '\\\\').replace('"', '\\"')
        sb(f'\n    "{escaped}\\0"')
      sb(';\n')


def _jni_field_function_name(field, is_setter):
  if field.java_type.is_primitive():
    call = common.capitalize(field.java_type.primitive_name)
  else:
    call = 'Object'
  if field.static:
    call = 'Static' + call
  return f'{"Set" if is_setter else "Get"}{call}Field'


def _field_id_accessor_name(java_class, field):
  escaped_class = java_class.class_without_prefix.to_cpp()
  return f'{escaped_class}_fieldId_{common.jni_mangle(field.name)}'


def field_accessor(sb, jni_class, field):
  java_class = jni_class.java_class
  static_str = 'Static' if field.static else 'Instance'
  field_id_type = f'::jni_zero::internal::FieldID::TYPE_{static_str.upper()}'
  accessor_name = _field_id_accessor_name(java_class, field)

  sb(f'inline jfieldID {accessor_name}(JNIEnv* env) {{\n')
  with sb.indent(2):
    sb('static std::atomic<jfieldID> cached_field_id(nullptr);\n')
    class_accessor = header_common.class_accessor_expression(java_class)
    sb(f'jclass clazz = {class_accessor};\n')
    sb('JNI_ZERO_DCHECK(clazz);\n')
    with sb.statement():
      sb(f'::jni_zero::internal::InitializeFieldID<{field_id_type}>('
         f'env, clazz, "{field.name}", "{field.java_type.to_descriptor()}", '
         f'&cached_field_id)')
    sb('return cached_field_id.load(std::memory_order_relaxed);\n')
  sb('}\n\n')


def _const_value(field):
  # javap -constants already emits quoted, escaped String literals, so return
  # them verbatim instead of re-quoting. Assumes BMP-only characters, since
  # javap formats non-BMP characters as UTF-16 surrogate \u escapes that are
  # invalid in C++.
  value = field.const_value
  if field.java_type == java_types.LONG:
    # C++ parser can't parse MIN_VALUE :P.
    if value == '-9223372036854775808':
      value = '-9223372036854775807LL - 1LL'
    else:
      value = value + 'LL'
  elif field.java_type == java_types.FLOAT:
    if value == 'Infinity':
      value = 'std::numeric_limits<float>::infinity()'
    elif value == '-Infinity':
      value = '-std::numeric_limits<float>::infinity()'
    elif value == 'NaN':
      value = 'std::numeric_limits<float>::quiet_NaN()'
    else:
      value += 'f'
  elif field.java_type == java_types.DOUBLE:
    if value == 'Infinity':
      value = 'std::numeric_limits<double>::infinity()'
    elif value == '-Infinity':
      value = '-std::numeric_limits<double>::infinity()'
    elif value == 'NaN':
      value = 'std::numeric_limits<double>::quiet_NaN()'
  return value


def _return_type_cpp_non_mirror(return_type):
  if return_type.is_safe_pointer():
    return return_type.to_backend_cpp_type()
  if ret := return_type.converted_type:
    return ret
  ret = return_type.to_cpp()
  if not return_type.is_primitive():
    ret = f'::jni_zero::ScopedJavaLocalRef<{ret}>'
  return ret


def _param_type_cpp_non_mirror(java_type):
  if java_type.is_safe_pointer():
    if java_type.class_without_prefix == java_types.JNI_UNIQUE_PTR_CLASS:
      return f'{java_type.to_backend_cpp_type()}&&'
    return java_type.to_backend_cpp_type()
  if type_str := java_type.converted_type:
    if java_type.is_primitive():
      return type_str
    if type_str.endswith('&&'):
      return type_str
    return f'{type_str} const&'
  ret = java_type.to_cpp()
  if java_type.is_primitive():
    if ret == 'jint' or ret == 'int32_t':
      return 'JniIntWrapper'
    return ret
  return f'::jni_zero::JavaRef<{ret}>'


def _param_type_cpp_mirror(java_type):
  if java_type.is_safe_pointer():
    return _param_type_cpp_non_mirror(java_type)
  if java_type.enable_mirror():
    jobject_type = java_type.to_mirror_cpp()
    return f'::jni_zero::JavaRef<{jobject_type}>'
  return _param_type_cpp_non_mirror(java_type)


def _safe_pointer_creation_context(java_class, cbn, param):
  class_name = java_class.class_without_prefix.full_name_with_dots
  return (f'JNI_ZERO_SAFE_PTR_CONTEXT("passed to {class_name}#{cbn.name} '
          f'parameter {param.name}")')


def _prep_param(sb, java_class, cbn, param, in_local_frame):
  """Returns the snippet to use for the parameter."""
  ret = param.cpp_name()
  java_type = param.java_type

  if java_type.is_safe_pointer():
    converted_name = f'converted_{param.name}'
    context = _safe_pointer_creation_context(java_class, cbn, param)
    if java_type.class_without_prefix == java_types.JNI_PTR_CLASS:
      expr = (f'::jni_zero::internal::CreateJavaJniPtr(env, '
              f'reinterpret_cast<jlong>({ret}))')
    elif java_type.class_without_prefix == java_types.JNI_UNIQUE_PTR_CLASS:
      sb(f'jlong {converted_name}_deleter = {ret}.deleter_address();\n')
      expr = (f'::jni_zero::internal::CreateJavaJniUniquePtr(env, '
              f'reinterpret_cast<jlong>({ret}.release()), '
              f'{converted_name}_deleter, {context})')
    elif java_type.class_without_prefix == java_types.JNI_RAW_PTR_CLASS:
      expr = (f'::jni_zero::internal::CreateJavaJniRawPtr(env, '
              f'reinterpret_cast<jlong>({ret}.get()), {context})')
    else:
      assert False, f'Unexpected safe pointer type: {java_type}'
    decl_type = ('jobject' if in_local_frame else
                 '::jni_zero::ScopedJavaLocalRef<jobject>')
    release_suffix = '.Release()' if in_local_frame else ''
    sb(f'{decl_type} {converted_name} = {expr}{release_suffix};\n')
    return converted_name if in_local_frame else f'{converted_name}.obj()'

  if java_type.converted_type:
    if not java_type.is_primitive():
      ret = f'std::move({ret})'
    converted_name = f'converted_{param.name}'
    convert_type.to_jni_assignment(sb,
                                   converted_name,
                                   ret,
                                   java_type,
                                   in_local_frame=in_local_frame)
    if java_type.is_primitive() or in_local_frame:
      return converted_name
    return f'{converted_name}.obj()'

  if java_type.is_primitive():
    if java_type.primitive_name == 'int':
      return f'as_jint({ret})'
    return ret
  return f'{ret}.obj()'


def _jni_function_name(called_by_native):
  """Maps the types available via env->Call__Method."""
  if called_by_native.is_constructor:
    return 'NewObject'
  if called_by_native.return_type.is_primitive():
    call = common.capitalize(called_by_native.return_type.primitive_name)
  else:
    call = 'Object'
  if called_by_native.static:
    call = 'Static' + call
  return f'Call{call}Method'


def index_decls(sb, jni_classes):
  decls = []
  for jni_class in jni_classes:
    for cbn in jni_class.called_by_natives:
      if not cbn.is_test_only:
        index_var = (f'kCbnIdx_{cbn.muxed_name}')
        decls.append(f'extern const uint16_t {index_var};\n')
  if decls:
    with sb.section('CalledByNative Indices'):
      with sb.namespace('jni_zero::internal'):
        for decl in decls:
          sb(decl)


def registration_metadata(sb, sorted_classes, called_by_natives):
  class_to_index = {c: idx for idx, c in enumerate(sorted_classes)}
  class_names = [c.full_name for c in sorted_classes]
  class_name_pool = _StringPool('kClassNameStringPool', 16, class_names)
  method_name_pool = _StringPool('kMethodNameStringPool', 16,
                                 (cbn.name for cbn in called_by_natives))
  descriptor_pool = _StringPool('kDescriptorStringPool', 32,
                                (cbn.signature.to_descriptor()
                                 for cbn in called_by_natives))
  cbn_details = []
  if called_by_natives:
    for cbn in called_by_natives:
      cls_idx = class_to_index[cbn.java_class]
      name_offset = method_name_pool.offset_for(cbn.name)
      desc_offset = descriptor_pool.offset_for(cbn.signature.to_descriptor())
      cbn_details.append((cls_idx, name_offset, desc_offset))

  classes_count = len(sorted_classes)
  called_by_native_count = len(called_by_natives)

  with sb.namespace('jni_zero::internal'):
    with sb.section('Class Index Definitions.'):
      for idx, java_class in enumerate(sorted_classes):
        index_var = f'kClassIdx_{java_class.class_without_prefix.to_cpp()}'
        sb(f'extern const uint16_t {index_var} = {idx};\n')

    with sb.section('CalledByNative Table and Indices.'):
      for idx, cbn in enumerate(called_by_natives):
        index_var = f'kCbnIdx_{cbn.muxed_name}'
        sb(f'extern const uint16_t {index_var} = {idx};\n')

    sb(f'std::atomic<jclass> cached_jclasses[{classes_count}];\n')
    sb('std::atomic<jmethodID> '
       f'cached_method_ids[{called_by_native_count}];\n\n')

    class_name_pool.write_values(sb)
    class_name_pool.write_offsets_array(sb, class_names)
    sb('\n')

    sb('extern const CalledByNativeDescriptor '
       f'kCbnDescriptors[{called_by_native_count}] = {{\n')
    with sb.indent(2):
      for cls_idx, name_off, desc_off in cbn_details:
        sb('CalledByNativeDescriptor{'
           f'{cls_idx}, {name_off}, {desc_off}}},\n')
    sb('};\n\n')

    method_name_pool.write_values(sb)
    sb('\n')

    descriptor_pool.write_values(sb)
    sb('\n')

  weak_called_by_natives = [cbn for cbn in called_by_natives if cbn.is_weak]
  if weak_called_by_natives:
    with sb.section('Weak CalledByNative Overrides.'):
      for cbn in weak_called_by_natives:
        _overriding_method_definition(sb, cbn)


def _raw_return_type(cbn):
  return cbn.return_type.to_proxy().to_cpp()


def _raw_params(cbn):
  params = ['JNIEnv* env']
  if not cbn.static:
    params.append('jobject obj')
  params.extend(f'{p.java_type.to_cpp()} {p.cpp_name()}'
                for p in cbn.params.to_proxy())
  return params


def _muxed_call_expr(cbn, receiver_obj, param_args):
  checked_str = 'false' if cbn.unchecked else 'true'
  index_var = f'::jni_zero::internal::kCbnIdx_{cbn.muxed_name}'
  jni_fn_v = f'&JNIEnv::{_jni_function_name(cbn)}V'
  if cbn.static:
    method_id_type = ('TYPE_INSTANCE' if cbn.is_constructor else 'TYPE_STATIC')
    callee = (f'::jni_zero::internal::CallStaticMethodMuxed<{checked_str}, '
              f'::jni_zero::MethodID::{method_id_type}, {jni_fn_v}>')
    args = ['env', index_var] + param_args
  else:
    callee = (f'::jni_zero::internal::CallInstanceMethodMuxed<{checked_str}, '
              f'{jni_fn_v}>')
    args = ['env', receiver_obj, index_var] + param_args
  return callee, args


def _call_context(sb, cbn, receiver_obj, *, method_id_expr=None):
  java_class = cbn.java_class
  checked_str = 'false' if cbn.unchecked else 'true'
  if cbn.static and not cbn.is_constructor:
    method_id_type = 'TYPE_STATIC'
  else:
    method_id_type = 'TYPE_INSTANCE'

  if method_id_expr is None:
    sb('static std::atomic<jmethodID> cached_method_id(nullptr);\n')
    method_id_expr = '&cached_method_id'
  class_accessor = header_common.class_accessor_expression(java_class)
  receiver_arg = 'clazz' if cbn.static else receiver_obj

  sb(f'jclass clazz = {class_accessor};\n')
  sb(f'::jni_zero::internal::JniJavaCallContext<{checked_str}> '
     f'call_context;\n')
  with sb.statement():
    sb(f'call_context.Init<::jni_zero::MethodID::{method_id_type}>')
    sb.param_list([
        'env', 'clazz', f'"{cbn.name}"', f'"{cbn.signature.to_descriptor()}"',
        method_id_expr
    ])
  return receiver_arg


def _overriding_method_definition(sb, cbn):
  raw_func_name = f'JniWeak_{cbn.muxed_name}'
  raw_ret_type = _raw_return_type(cbn)

  sb(f'JNI_ZERO_ALWAYS_INLINE {raw_ret_type} {raw_func_name}')
  with sb.param_list() as plist:
    plist.extend(_raw_params(cbn))

  with sb.block(after='\n'):
    param_names = [p.cpp_name() for p in cbn.params]
    callee, call_args = _muxed_call_expr(cbn, 'obj', param_names)
    with sb.statement():
      if not cbn.return_type.is_void():
        sb('return ')
      sb(callee)
      sb.param_list(call_args)


def _weak_method_definition(sb, cbn):
  raw_func_name = f'JniWeak_{cbn.muxed_name}'
  raw_ret_type = _raw_return_type(cbn)

  sb(f'[[gnu::weak]] inline {raw_ret_type} {raw_func_name}')
  sb.param_list(_raw_params(cbn))

  with sb.block(after='\n'):
    receiver_arg = _call_context(sb, cbn, 'obj')
    param_names = [p.cpp_name() for p in cbn.params]
    call_args = [receiver_arg, 'call_context.method_id()'] + param_names

    with sb.statement():
      if cbn.is_constructor:
        sb('return env->NewObject')
        sb.param_list(call_args)
      else:
        if not cbn.return_type.is_void():
          sb('return ')
        sb(f'env->{_jni_function_name(cbn)}')
        sb.param_list(call_args)


def weak_muxed_methods(sb, jni_classes):
  for jni_class in jni_classes:
    for cbn in jni_class.called_by_natives:
      if not cbn.is_test_only:
        _weak_method_definition(sb, cbn)


def method_definition(sb,
                      jni_class,
                      cbn,
                      *,
                      is_muxing=False,
                      allow_unused=False):
  java_class = jni_class.java_class
  return_type = cbn.return_type
  func_name = f'Java_{java_class.nested_name}_{cbn.method_id_function_name}'
  return_type_cpp = _return_type_cpp_non_mirror(return_type)

  if is_muxing:
    sb(f'inline {return_type_cpp} ')
  else:
    if allow_unused or cbn.is_test_only:
      sb('[[maybe_unused]] ')
    sb(f'static {return_type_cpp} ')
  sb(f'{func_name}')
  with sb.param_list() as plist:
    plist.append('JNIEnv* env')
    if not cbn.static:
      plist.append('::jni_zero::JavaRef<jobject> obj')
    plist.extend(f'{_param_type_cpp_non_mirror(p.java_type)} {p.cpp_name()}'
                 for p in cbn.params)

  with sb.block(after='\n'):
    _method_body(sb,
                 cbn,
                 receiver_obj=None if cbn.static else 'obj.obj()',
                 is_muxing=is_muxing)


def _method_body(sb,
                 cbn,
                 *,
                 receiver_obj,
                 is_muxing,
                 return_jobject_type=None,
                 method_id_expr=None):
  return_type = cbn.return_type
  is_void = return_type.is_void()
  sb('::jni_zero::internal::AssumeThreadEnv(env);\n')
  converted_obj_count = sum(
      1 for p in cbn.params if p.java_type.converted_type
      and not p.java_type.is_primitive() and not p.java_type.is_safe_pointer())
  # Push a local frame only when there are at least 3 locally-created object
  # params (converted objects or safe pointers) and none are move-only (&&)
  # params: below 3, PushLocalFrame + PopLocalFrame costs more binary size
  # than the per-parameter ScopedJavaLocalRef destructors it replaces.
  # Skipping && params lets ToJniInFrame take `const&` so types like
  # `std::optional<ScopedJavaLocalRef<T>>` create a new local ref inside the
  # active frame instead of moving an outer-frame ref whose `.Release()`
  # would leak it past PopLocalFrame.
  local_ref_count = converted_obj_count + sum(
      1 for p in cbn.params if p.java_type.is_safe_pointer())
  has_rvalue_converted = any(
      p.java_type.converted_type and not p.java_type.is_primitive() and not p.
      java_type.is_safe_pointer() and p.java_type.converted_type.endswith('&&')
      for p in cbn.params)
  use_local_frame = local_ref_count >= 3 and not has_rvalue_converted
  has_obj_return = not is_void and not return_type.is_primitive()
  if use_local_frame:
    # Add 2 slots of headroom for transient local refs (e.g. ArrayToList/Map,
    # CreationContextToJava) under -Xcheck:jni.
    frame_slots = local_ref_count + (1 if has_obj_return else 0) + 2
    # LINT.IfChange(kDefaultLocalFrameCapacity)
    cap_arg = f'({frame_slots})' if frame_slots > 16 else ''
    # LINT.ThenChange(//third_party/jni_zero/java_refs.cc:kDefaultLocalFrameCapacity)
    sb(f'::jni_zero::ScopedJavaLocalFrame _local_frame{cap_arg};\n')
  param_args = [
      _prep_param(sb, cbn.java_class, cbn, p, in_local_frame=use_local_frame)
      for p in cbn.params
  ]
  return_rvalue = '_ret'

  if is_muxing:
    if cbn.is_weak:
      callee = f'::JniWeak_{cbn.muxed_name}'
      call_args = ['env']
      if not cbn.static:
        call_args.append(receiver_obj)
      call_args.extend(param_args)
    else:
      callee, call_args = _muxed_call_expr(cbn, receiver_obj, param_args)
    if not is_void:
      sb('auto _ret = ')
    with sb.statement():
      sb(callee)
      sb.param_list(call_args)
  else:
    if not is_void:
      raw_ret_type = (f'j{return_type.primitive_name}'
                      if return_type.is_primitive() else 'jobject')
      sb(f'{raw_ret_type} _ret;\n')
    with sb.block():
      receiver_arg = _call_context(sb,
                                   cbn,
                                   receiver_obj,
                                   method_id_expr=method_id_expr)
      call_args = [receiver_arg, 'call_context.method_id()'] + param_args
      if not is_void:
        sb('_ret = ')
      with sb.statement():
        sb(f'env->{_jni_function_name(cbn)}')
        sb.param_list(call_args)

  for p in cbn.params:
    if (p.java_type.is_safe_pointer()
        and p.java_type.class_without_prefix == java_types.JNI_PTR_CLASS):
      ptr_arg = (f'::jni_zero::CreateLeaky(env, converted_{p.name})'
                 if use_local_frame else f'converted_{p.name}')
      sb(f'::jni_zero::internal::ReleaseJavaJniPtr(env, {ptr_arg});\n')

  if use_local_frame and has_obj_return:
    sb('_ret = _local_frame.Pop(_ret);\n')

  if is_void:
    return

  if return_type.is_safe_pointer():
    inner_type = return_type.generics[0]
    inner_cpp = inner_type.converted_type or inner_type.to_backend_cpp_type()
    raw = (f'reinterpret_cast<{inner_cpp}*>('
           f'::jni_zero::internal::GetJavaJniPtrRawValue('
           f'env, ::jni_zero::AdoptRef(env, {return_rvalue})))')
    if return_type.class_without_prefix != java_types.JNI_PTR_CLASS:
      raise ValueError(
          f'{return_type.java_class.name} cannot be a @CalledByNative '
          f'return type; this should have been rejected during parsing.')
    with sb.statement():
      sb(f'return {raw}')
  elif return_type.is_primitive() or return_type.converted_type:
    with sb.statement():
      sb('return ')
      if return_type.converted_type:
        convert_type.from_jni_expression(sb,
                                         return_rvalue,
                                         return_type,
                                         release_ref=True)
      else:
        sb(return_rvalue)
  else:
    jobject_type = return_jobject_type or return_type.to_cpp()
    if jobject_type != 'jobject':
      return_rvalue = '_ret2'
      sb(f'{jobject_type} _ret2 = static_cast<{jobject_type}>(_ret);\n')

    with sb.statement():
      sb(f'return ::jni_zero::ScopedJavaLocalRef<{jobject_type}>::'
         f'Adopt(env, {return_rvalue})')


def _global_class_alias(sb, namespace, name):
  with sb.ifndef(f'_JNI_ZERO_{name}_DEFINED'):
    sb(f'using ::{namespace}::{name};\n')


def _gen_t_names(generics):
  if not generics:
    return '', ''
  if isinstance(generics, java_types.JavaTypeParamList):
    names = [p.name for p in generics]
  elif len(generics) == 1:
    names = ('T', )
  else:
    names = [f'T{n}' for n in range(1, len(generics) + 1)]
  typename_list = ', '.join(f'typename {t}' for t in names)
  template_arglist = '<' + ', '.join(names) + '>'
  template_decl = f'template <{typename_list}>\n'
  return template_decl, template_arglist


def jobject_subclass_definition(sb, java_type):
  java_class = java_type.java_class
  jobject_name = java_class.jobject_name
  # Use the JNI-mangled, unprefixed class name to match mirror_namespace (which
  # strips --package-prefix) and prevent guard collisions such as a.b_c.Foo vs
  # a_b.c.Foo or a.b.Foo$Bar vs a.b.Foo_Bar.
  definition_macro_name = (
      f'_JNI_ZERO_{java_class.class_without_prefix.to_cpp()}_DEFINED')

  template_decl, template_arglist = _gen_t_names(java_type.generics)
  with sb.ifndef(definition_macro_name):
    with sb.namespace(java_class.mirror_namespace, skip_newline=True):
      sb(template_decl.replace('typename', '::jni_zero::internal::IsJobject'))
      sb(f'class _{jobject_name} : public _jobject {{}};\n')

      sb(template_decl)
      sb(f'using {jobject_name} = _{jobject_name}{template_arglist}*;\n')

  # Alias type into the global namespace.
  _global_class_alias(sb, java_class.mirror_namespace, jobject_name)


def called_by_natives_alias(sb, jni_class):
  java_class = jni_class.java_class
  name = f'{java_class.name_with_underscores}Jni'
  template_arglist = ''
  if jni_class.type_params:
    template_arglist = '<%s>' % ', '.join('jobject'
                                          for p in jni_class.type_params)
  qualified_name = java_class.to_mirror_cpp() + template_arglist
  # Create the alias in the pacakge namespace.
  with sb.namespace(java_class.mirror_namespace, skip_newline=True):
    sb(f'using {name} = '
       f'::jni_zero_internal::_CalledByNativesStatics<{qualified_name}>;\n')

  # Alias type into the global namespace.
  _global_class_alias(sb, java_class.mirror_namespace, name)


def called_by_natives_specialization(sb, jni_class, *, is_static,
                                     omit_legacy_called_by_natives, is_muxing):
  java_class = jni_class.java_class
  java_type = jni_class.java_type
  # Static methods in java classes do not use class type params.
  type_params = () if is_static else jni_class.type_params
  template_decl, template_arglist = _gen_t_names(type_params)
  if template_arglist:
    sb(template_decl)
  else:
    sb('template<>\n')

  erased_arglist = ('<%s>' % ', '.join('jobject' for _ in jni_class.type_params)
                    if jni_class.type_params else '')
  erased_qualified = java_class.to_mirror_cpp() + erased_arglist
  qualified = (erased_qualified if is_static else java_class.to_mirror_cpp() +
               template_arglist)
  class_suffix = 'Statics' if is_static else ''
  sb(f'class _CalledByNatives{class_suffix}<{qualified}>')
  with sb.block(after=';'):
    sb('public:\n')
    for f in jni_class.fields:
      if f.static == is_static and f.const_value is not None:
        if f.java_type.is_string():
          sb(f'static inline constexpr char {f.name}[] = {_const_value(f)};\n')
        else:
          sb(f'static inline constexpr {f.java_type.to_cpp()} '
             f'{f.name} = {_const_value(f)};\n')
    for f in jni_class.fields:
      if f.static == is_static:
        _mirrored_field_getter(sb, java_type, f)
        if not f.final:
          _mirrored_field_setter(sb, java_type, f)
    # Enumerate before filtering on cbn.static so static and instance methods
    # receive distinct CachedMethodId indices.
    for idx, cbn in enumerate(jni_class.called_by_natives):
      if cbn.static != is_static:
        continue
      method_id_expr = None
      if type_params or cbn.type_params:
        # Key by erased class and method index rather than muxed_name so
        # generic instantiations share one cache without name collisions.
        method_id_expr = (f'::jni_zero::internal::CachedMethodId<'
                          f'{erased_qualified}, {idx}>()')
      _mirrored_cpp_function(
          sb,
          java_type,
          cbn,
          omit_legacy_called_by_natives=omit_legacy_called_by_natives,
          is_muxing=is_muxing and not cbn.is_test_only,
          method_id_expr=method_id_expr)
      sb('\n')
  sb('\n')


def _mirrored_field_getter(sb, java_type, field):
  jobject_type = java_type.to_mirror_cpp()
  java_class = java_type.java_class
  if field.java_type.enable_mirror():
    return_jobject_type = field.java_type.to_mirror_cpp()
    return_type_cpp = f'::jni_zero::ScopedJavaLocalRef<{return_jobject_type}>'
  else:
    return_jobject_type = field.java_type.to_cpp()
    return_type_cpp = _return_type_cpp_non_mirror(field.java_type)

  if field.static:
    sb('static ')

  sb(f'{return_type_cpp} Get_{field.name}(JNIEnv* env)')
  if not field.static:
    sb(' const')

  with sb.block():
    if field.const_value is not None and field.java_type.is_primitive():
      sb(f'return {_const_value(field)};\n')
      return

    sb('::jni_zero::internal::AssumeThreadEnv(env);\n')
    if field.static:
      class_accessor = header_common.class_accessor_expression(java_class)
      sb(f'jclass clazz = {class_accessor};\n')
      sb('JNI_ZERO_DCHECK(clazz);\n')
      receiver = 'clazz'
    else:
      sb('auto this_obj = reinterpret_cast')
      sb(f'<const ::jni_zero::JavaRef<{jobject_type}>*>(this);\n')
      receiver = 'this_obj->obj()'

    field_id_accessor = _field_id_accessor_name(java_class, field)
    sb(f'jfieldID field_id = {field_id_accessor}(env);\n')
    jni_func_name = _jni_field_function_name(field, False)
    getter_part = f'env->{jni_func_name}({receiver}, field_id)'

    with sb.statement():
      sb('return ')
      if field.java_type.converted_type:
        convert_type.from_jni_expression(sb,
                                         getter_part,
                                         field.java_type,
                                         release_ref=True)
        return
      if field.java_type.is_primitive():
        sb(getter_part)
        return

      sb(f'::jni_zero::ScopedJavaLocalRef<>::Adopt(env, {getter_part})')
      if return_jobject_type != 'jobject':
        template_keyword = 'template ' if java_type.generics else ''
        sb(f'\n    .{template_keyword}As<{return_jobject_type}>()')


def _mirrored_field_setter(sb, java_type, field):
  jobject_type = java_type.to_mirror_cpp()
  java_class = java_type.java_class
  param_type = _param_type_cpp_mirror(field.java_type)
  if field.static:
    sb('static ')

  sb(f'void Set_{field.name}(JNIEnv* env, {param_type} value)')
  if not field.static:
    sb(' const')

  with sb.block():
    sb('::jni_zero::internal::AssumeThreadEnv(env);\n')
    if field.static:
      class_accessor = header_common.class_accessor_expression(java_class)
      sb(f'jclass clazz = {class_accessor};\n')
      sb('JNI_ZERO_DCHECK(clazz);\n')
      receiver_arg = 'clazz'
    else:
      sb('auto this_obj = reinterpret_cast')
      sb(f'<const ::jni_zero::JavaRef<{jobject_type}>*>(this);\n')
      receiver_arg = 'this_obj->obj()'

    param_rvalue = 'value'
    if field.java_type.converted_type:
      if not field.java_type.is_primitive():
        param_rvalue = f'std::move({param_rvalue})'
      convert_type.to_jni_assignment(sb, 'converted_value', param_rvalue,
                                     field.java_type)
      if field.java_type.is_primitive():
        param_rvalue = 'converted_value'
      else:
        param_rvalue = 'converted_value.obj()'
    elif not field.java_type.is_primitive():
      param_rvalue = f'{param_rvalue}.obj()'
    elif field.java_type.primitive_name == 'int':
      param_rvalue = f'as_jint({param_rvalue})'

    field_id_accessor = _field_id_accessor_name(java_class, field)
    sb(f'jfieldID field_id = {field_id_accessor}(env);\n')
    with sb.statement():
      sb(f'env->{_jni_field_function_name(field, True)}({receiver_arg}, '
         f'field_id, {param_rvalue})')


def _mirrored_cpp_function(sb, java_type, cbn, *, omit_legacy_called_by_natives,
                           is_muxing, method_id_expr):
  jobject_type = java_type.to_mirror_cpp()

  template_decl, _ = _gen_t_names(cbn.type_params)
  sb(template_decl)

  if cbn.is_constructor:
    return_jobject_type = jobject_type
    return_type_cpp = f'::jni_zero::ScopedJavaLocalRef<{return_jobject_type}>'
  elif cbn.return_type.enable_mirror():
    return_jobject_type = cbn.return_type.to_mirror_cpp()
    return_type_cpp = f'::jni_zero::ScopedJavaLocalRef<{return_jobject_type}>'
  else:
    return_jobject_type = None
    return_type_cpp = _return_type_cpp_non_mirror(cbn.return_type)

  if cbn.static:
    sb('static ')
  sb(f'{return_type_cpp} {cbn.mirrored_function_name}')
  with sb.param_list() as plist:
    plist.append('JNIEnv* env')
    plist.extend(f'{_param_type_cpp_mirror(p.java_type)} {p.cpp_name()}'
                 for p in cbn.params)
  if not cbn.static:
    sb(' const')

  with sb.block():
    if not cbn.static:
      sb('auto this_obj = reinterpret_cast')
      sb(f'<const ::jni_zero::JavaRef<{jobject_type}>*>(this);\n')

    if omit_legacy_called_by_natives:
      _method_body(sb,
                   cbn,
                   receiver_obj=None if cbn.static else 'this_obj->obj()',
                   is_muxing=is_muxing,
                   return_jobject_type=return_jobject_type,
                   method_id_expr=method_id_expr)
      return

    with sb.statement():
      if not cbn.return_type.is_void():
        sb('return ')
      java_class_name = java_type.java_class.nested_name
      sb(f'Java_{java_class_name}_{cbn.method_id_function_name}')
      with sb.param_list() as plist:
        plist.append('env')
        if not cbn.static:
          plist.append('*this_obj')
        for p in cbn.params:
          expr = p.cpp_name()
          if p.java_type.is_safe_pointer():
            # JniPtr (T*) and JniRawPtr are trivially copyable and passed by
            # value; only JniUniquePtr is move-only (&&) and needs std::move().
            if (p.java_type.class_without_prefix ==
                    java_types.JNI_UNIQUE_PTR_CLASS):
              expr = f'std::move({expr})'
          elif p.java_type.converted_type:
            if not p.java_type.is_primitive():
              expr = f'std::move({expr})'
          plist.append(expr)

      if return_jobject_type:
        template_keyword = ''
        if cbn.type_params or java_type.generics:
          template_keyword = 'template '
        sb(f'\n    .{template_keyword}As<{return_jobject_type}>()')
