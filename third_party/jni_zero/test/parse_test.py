#!/usr/bin/env python3
# Copyright 2024 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import sys
import unittest
import pprint

sys.path.insert(
    0, os.path.normpath(os.path.join(os.path.dirname(__file__), os.pardir)))

from codegen import called_by_native_header
from codegen import convert_type
from codegen import proxy_impl_java
from codegen import proxy_impl_kotlin
import common
import java_parse
import java_types
import jni_generator
import kotlin_parse
import parse_common
import proxy


def _parsed_file_to_string(parsed_file):
  sb = common.StringBuilder()
  classes = list(parsed_file.classes_with_jni)
  if parsed_file.outer_class not in classes:
    classes.append(parsed_file.outer_class)
    classes.sort()

  for parsed_class in classes:
    type_resolver = parsed_class.type_resolver
    to_java = lambda t: t.to_java(
        type_resolver=type_resolver, with_generics=True, with_annotations=True)
    to_generics = lambda t: t.type_params.to_java(type_resolver)
    param_to_str = lambda p: f'{to_java(p.java_type)} {p.name}'

    generics = to_generics(type_resolver)
    sb(f'public class {type_resolver.java_class.name_with_dots}{generics} {{\n')
    for cbn in parsed_class.called_by_natives:
      sb('  public')
      if cbn.static:
        sb(' static')
      generics = to_generics(cbn)
      if generics:
        sb(f' {generics}')
      sb(f' {to_java(cbn.signature.return_type)} {cbn.name}(')

      sb(', '.join(param_to_str(p) for p in cbn.signature.param_list))
      sb(');\n')

    for field in parsed_class.fields:
      sb('  public ')
      if field.static:
        sb('static ')
      if field.final:
        sb('final ')
      sb(f'{to_java(field.java_type)} {field.name}')
      if field.const_value:
        sb(f' = {field.const_value}')
      sb(';\n')
    sb('}\n')

  for n in parsed_file.proxy_methods:
    sb(f'native {to_java(n.signature.return_type)} {n.name}(')
    sb(', '.join(param_to_str(p) for p in n.signature.param_list))
    sb(');\n')
  return sb.to_string()


def _parse_java_file(filename, contents, enable_safe_pointers=False):
  return java_parse.parse_java_file(filename,
                                    contents,
                                    package_prefix=None,
                                    package_prefix_filter=None,
                                    allow_private_called_by_natives=False,
                                    enable_safe_pointers=enable_safe_pointers)


def _parse_and_resolve(filename, contents):
  parsed_file = _parse_java_file(filename, contents, enable_safe_pointers=True)
  java_parse.resolve_safe_pointers([parsed_file], {})
  return parsed_file


def _parse_kotlin_file(filename,
                       contents,
                       package_prefix=None,
                       allow_private_called_by_natives=False,
                       enable_safe_pointers=False):
  return kotlin_parse.parse_kotlin_file(
      filename,
      contents,
      package_prefix=package_prefix,
      package_prefix_filter=None,
      allow_private_called_by_natives=allow_private_called_by_natives,
      enable_safe_pointers=enable_safe_pointers)


class TestParse(unittest.TestCase):

  def _assert_golden(self, expected, actual):
    actual = _parsed_file_to_string(actual)
    if expected != actual:
      raise AssertionError('Actual was:\n' + actual)

  def testSplitByDelimiter(self):
    # Test basic split by comma
    self.assertEqual(parse_common.split_by_delimiter('a, b, c', ','),
                     ['a', 'b', 'c'])
    # Test split with generics
    self.assertEqual(parse_common.split_by_delimiter('a<b, c>, d', ','),
                     ['a<b, c>', 'd'])
    # Test split with nested generics
    self.assertEqual(
        parse_common.split_by_delimiter('Map<String, Map<String, String>>, int',
                                        ','),
        ['Map<String, Map<String, String>>', 'int'])
    # Test empty cases
    self.assertEqual(parse_common.split_by_delimiter('', ','), [])
    self.assertEqual(parse_common.split_by_delimiter('   ', ','), [''])
    self.assertEqual(parse_common.split_by_delimiter('a, b,', ','),
                     ['a', 'b', ''])
    # Test split by space
    self.assertEqual(parse_common.split_by_delimiter('List<String> arg0', ' '),
                     ['List<String>', 'arg0'])
    self.assertEqual(
        parse_common.split_by_delimiter(
            'Map<? super String, ? extends String> arg0', ' '),
        ['Map<? super String, ? extends String>', 'arg0'])
    # Test complex cases
    self.assertEqual(
        parse_common.split_by_delimiter('Callback<List<String>> c, int x', ','),
        ['Callback<List<String>> c', 'int x'])
    # Test edge case: no delimiters
    self.assertEqual(parse_common.split_by_delimiter('a<b>', ','), ['a<b>'])
    # Test fast path (no generics)
    self.assertEqual(parse_common.split_by_delimiter('x,y,z', ','),
                     ['x', 'y', 'z'])

  def testParseJavaClassesNestedGenericsWithNewlines(self):
    contents = """
package org.jni_zero;
import java.util.List;
public class MyClass<
  T extends List<String>,
  P extends List<String>> {
}
"""
    expected = """\
public class MyClass<T extends List<String>, P extends List<String>> {
}
"""
    parsed_file = _parse_java_file('MyClass.java', contents)
    self._assert_golden(expected, parsed_file)

  def testParseSampleProxyEdgeCases(self):
    contents = """
package org.jni_zero;
@SomeAnnotation("that contains class Foo ")
class SampleProxyEdgeCases<E extends Enum<E>> {
   void method1() {
     class Foo {}
   }
   void method2() {
     class Foo {}
   }
}
"""
    expected = """\
public class SampleProxyEdgeCases<E extends Enum<E>> {
}
"""
    parsed_file = _parse_java_file('SampleProxyEdgeCases.java', contents)
    self._assert_golden(expected, parsed_file)

  def testParseCallback2(self):
    contents = """
package org.chromium.base;
@NullMarked
public interface Callback2<T1 extends @Nullable Object, T2 extends @Nullable Object> {
    void onResult(T1 result1, T2 result2);
    abstract class JniHelper {
        @CalledByNative
        static void onResultFromNative(Callback2<T1, T2> callback, T1 r1, T2 r2) {
            callback.onResult(r1, r2);
        }
    }
}
"""
    expected = """\
public class Callback2<T1, T2> {
}
public class Callback2.JniHelper {
  public static void onResultFromNative(Callback2<T1, T2> callback, T1 r1, T2 r2);
}
"""
    parsed_file = _parse_java_file('Callback2.java', contents)
    self._assert_golden(expected, parsed_file)

  def testParseWithAnnotationsAndModifiers(self):
    contents = """
package org.jni_zero;
@Foo.Bar
@NullMarked
@Bar("baz")
public final class AnnotatedClass {
  @CalledByNative
  @Contract("_, !null -> !null")
  @Foo.Bar
  public @Foo.Bar @Nullable @JniType("std::string") String cbn() {
  }

  @NativeMethods
  interface Natives {
    List<@Foo("vec<vec<int>>") String> foo(@JniType("vec<vec<int>>") String bar);
    Outer.@Nullable Inner bar(@Nullable @JniType("string") String arg);
  }
}
"""
    expected = """\
public class AnnotatedClass {
  public @JniType("std::string") @Nullable String cbn();
}
native @Nullable Outer.Inner bar(@JniType("string") @Nullable String arg);
native List<String> foo(@JniType("vec<vec<int>>") String bar);
"""
    parsed_file = _parse_java_file('AnnotatedClass.java', contents)
    self._assert_golden(expected, parsed_file)

  def testParseMethodWithGenerics(self):
    contents = """
package org.jni_zero;
import java.util.Map;
public class Test {
    @CalledByNative
    public static Map<String, int[][]> foo() {
        return null;
    }
}
"""
    expected = """\
public class Test {
  public static @Nullable Map<String, int[][]> foo();
}
"""
    parsed_file = _parse_java_file('Test.java', contents)
    self._assert_golden(expected, parsed_file)

  def testParseNestedClassWithGenerics(self):
    contents = """
package org.jni_zero;
public class Outer<T1> {
    public static class Inner<T2> {
        // No longer accepts a value, but we still parse it to not break
        // WebRTC's copy of the annotation.
        @CalledByNative("Inner")
        public T2 foo(T1 arg) {}
    }
}
"""
    expected = """\
public class Outer<T1> {
}
public class Outer.Inner<T2> {
  public @Nullable T2 foo(@Nullable T1 arg);
}
"""
    parsed_file = _parse_java_file('Outer.java', contents)
    self._assert_golden(expected, parsed_file)

  def testParseJavapWithComplexGenerics(self):
    contents = """
@NullMarked
public class org.jni_zero.Complex<T extends java.util.List<java.lang.String>> {
  public <U extends java.lang.Runnable> T complexMethod(java.util.Map<java.lang.String, java.util.List<U>> arg);
  public <T2 extends java.lang.Object> org.jni_zero.Complex(T2);
}
"""
    expected = """\
public class Complex<T extends java.util.List<String>> {
  public <T2> void <init>(T2 p0);
  public <U extends Runnable> T complexMethod(java.util.Map<String, java.util.List<U>> arg);
}
"""
    parsed_file = java_parse.parse_javap_data('Complex.class', contents)
    self._assert_golden(expected, parsed_file)

  def testParseJavapWithNestedGenericsAndDuplicateReturnTypes(self):
    contents = """
Compiled from "List.java"
public interface java.util.List<E> extends java.util.SequencedCollection<E> {
  public abstract <T> T[] toArray(T[]);
  public default void sort(java.util.Comparator<? super E>);
  public static <E> java.util.List<E> of(E...);
  public static <E> java.util.List<E> copyOf(java.util.Collection<? extends E>);
  public default List<E> reversed();
  public default java.util.SequencedCollection reversed();
  public <T extends java.lang.Comparable<? super T>> void method2(T[]);
}
"""
    expected = """\
public class List<E> {
  public <T extends Comparable<Object>> void method2(@Nullable T[] p0);
  public @Nullable List<E> reversed();
  public void sort(@Nullable Comparator<Object> p0);
  public <T> @Nullable T[] toArray(@Nullable T[] p0);
  public static <E> @Nullable List<E> copyOf(@Nullable Collection<E> p0);
  public static <E> @Nullable List<E> of(@Nullable E[] p0);
}
"""
    parsed_file = java_parse.parse_javap_data('List.class', contents)
    self._assert_golden(expected, parsed_file)

  def testParseJavapSkipsConflictingGenericBridges(self):
    contents = """
public abstract class org.jni_zero.Box<E extends org.jni_zero.Box<E>> {
  public org.jni_zero.Box(E);
  public org.jni_zero.Box(java.lang.Object);
  public java.lang.String get();
  public java.lang.Object get();
  public java.lang.Object convert(org.jni_zero.Box);
  public java.lang.String convert(E);
  public int compareTo(java.lang.Object);
  public final int compareTo(E);
  public void setAll(E[]);
  public void setAll(java.lang.Object[]);
  public void check(E);
  public static void check(java.lang.Object);
  public <E extends java.lang.Number> void wrap(E);
  public void wrap(java.lang.Object);
  public java.lang.String remove(int);
  public boolean remove(java.lang.Object);
}
"""
    expected = """\
public class Box<E extends Box<E>> {
  public void <init>(@Nullable E p0);
  public void <init>(@Nullable Object p0);
  public void check(@Nullable E p0);
  public int compareTo(@Nullable E p0);
  public @Nullable String convert(@Nullable E p0);
  public @Nullable String get();
  public boolean remove(@Nullable Object p0);
  public @Nullable String remove(int p0);
  public void setAll(@Nullable E[] p0);
  public <E extends Number> void wrap(@Nullable E p0);
  public void wrap(@Nullable Object p0);
  public static void check(@Nullable Object p0);
}
"""
    parsed_file = java_parse.parse_javap_data('Box.class', contents)
    self._assert_golden(expected, parsed_file)

  def testParseJavapWithMap(self):
    contents = """
public interface java.util.Map<K, V> {
  public <K, V> java.util.Map<K, V> entrySet();
}
"""
    expected = """\
public class Map<K, V> {
  public <K, V> @Nullable Map<K, V> entrySet();
}
"""
    parsed_file = java_parse.parse_javap_data('Map.class', contents)
    self._assert_golden(expected, parsed_file)

  def testParseJavapWithNestedClassConstructor(self):
    contents = """
public class android.os.Debug$MemoryInfo {
  public android.os.Debug$MemoryInfo();
}
"""
    expected = """\
public class Debug.MemoryInfo {
  public void <init>();
}
"""
    parsed_file = java_parse.parse_javap_data('Debug$MemoryInfo.class',
                                              contents)
    self._assert_golden(expected, parsed_file)

  def testJavapStringConstants(self):
    cases = (
        ('EMPTY', r'""'),
        ('ENDS_D', r'"food"'),
        ('ESCAPED', r'"a\"b\\c\nd\u0000e\u00e9"'),
        ('SEMICOLON', r'"a;b\";c"'),
    )
    fields = '\n'.join(f'  public static final java.lang.String {n} = {v};'
                       for n, v in cases)
    contents = f'public class org.jni_zero.StrConsts {{\n{fields}\n}}\n'
    parsed_file = java_parse.parse_javap_data('StrConsts.class', contents)
    jni_obj = jni_generator.JniObject(parsed_file, from_javap=True)
    sb = common.StringBuilder()
    called_by_native_header.called_by_natives_specialization(
        sb,
        jni_obj.jni_classes[0],
        is_static=True,
        omit_legacy_called_by_natives=False,
        is_muxing=False)
    rendered = sb.to_string()
    for name, literal in cases:
      self.assertIn(f'static inline constexpr char {name}[] = {literal};',
                    rendered)

  def testParseWithPackagePrefix(self):
    contents = """
package org.jni_zero;
public class MyClass {
  @CalledByNative
  public static void foo(OtherClass o) {}
}
"""
    parsed_file = java_parse.parse_java_file(
        'MyClass.java',
        contents,
        package_prefix='prefix',
        package_prefix_filter=None,
        allow_private_called_by_natives=False)
    cbn = parsed_file.classes_with_jni[0].called_by_natives[0]
    param_type = cbn.signature.param_list[0].java_type
    self.assertEqual(param_type.java_class.full_name_with_slashes,
                     'prefix/org/jni_zero/OtherClass')

  def testParseInnerClassFromImport(self):
    contents = """
package org.jni_zero;
import pkg.Outer;
public class MyClass {
  @CalledByNative
  public static void foo(Outer.Inner o) {}
}
"""
    expected = """\
public class MyClass {
  public static void foo(@Nullable pkg.Outer.Inner o);
}
"""
    parsed_file = _parse_java_file('MyClass.java', contents)
    self._assert_golden(expected, parsed_file)

  def testParseCurrentClassAndNestedReferences(self):
    contents = """
package org.jni_zero;
public class MyClass {
  @CalledByNative
  public static void foo(MyClass o) {}
  @CalledByNative
  public static void bar(MyClass.Inner o) {}
}
"""
    expected = """\
public class MyClass {
  public static void bar(@Nullable MyClass.Inner o);
  public static void foo(@Nullable MyClass o);
}
"""
    parsed_file = _parse_java_file('MyClass.java', contents)
    self._assert_golden(expected, parsed_file)

  def testParseSafePointers(self):
    contents = """
package org.jni_zero;
@JniType("::foo::Outer")
public class SafePtrTest {
  @JniType("::foo::Bar")
  public interface NativeBar extends JniTypeToken {}

  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @JniType("::foo::Baz")
  public interface NativeBaz extends JniTypeToken {}

  @CalledByNative
  public static void foo(JniPtr<NativeFoo> ptr) {}

  @CalledByNative
  public static void baz(JniRawPtr<NativeBaz> ptr) {}
}
"""
    expected = """\
public class SafePtrTest {
  public static void baz(@Nullable JniRawPtr<SafePtrTest.NativeBaz> ptr);
  public static void foo(@Nullable JniPtr<SafePtrTest.NativeFoo> ptr);
}
"""
    parsed_file = _parse_java_file('SafePtrTest.java',
                                   contents,
                                   enable_safe_pointers=True)
    self._assert_golden(expected, parsed_file)

    cbn_class = parsed_file.classes_with_jni[0]
    baz_method = cbn_class.called_by_natives[0]
    foo_method = cbn_class.called_by_natives[1]

    self.assertTrue(
        baz_method.signature.param_list[0].java_type.is_safe_pointer())
    self.assertTrue(
        foo_method.signature.param_list[0].java_type.is_safe_pointer())

    self.assertEqual(
        'org/jni_zero/JniRawPtr', baz_method.signature.param_list[0].java_type.
        java_class.full_name_with_slashes)
    self.assertEqual(
        'org/jni_zero/JniPtr', foo_method.signature.param_list[0].java_type.
        java_class.full_name_with_slashes)

    self.assertIn('org/jni_zero/SafePtrTest', parsed_file.type_tokens)
    self.assertIn('org/jni_zero/SafePtrTest$NativeBar', parsed_file.type_tokens)
    self.assertEqual('::foo::Outer',
                     parsed_file.type_tokens['org/jni_zero/SafePtrTest'])
    self.assertEqual(
        '::foo::Bar',
        parsed_file.type_tokens['org/jni_zero/SafePtrTest$NativeBar'])

    baz_type = baz_method.signature.param_list[0].java_type
    self.assertEqual('jlong', baz_type.to_boundary_cpp_type())
    self.assertEqual('::jni_zero::JniRawPtr<::foo::Baz>',
                     baz_type.to_backend_cpp_type())

    foo_type = foo_method.signature.param_list[0].java_type
    self.assertEqual('jlong', foo_type.to_boundary_cpp_type())
    self.assertEqual('::foo::Foo*', foo_type.to_backend_cpp_type())

  def testParseSafePointerFlagDisabled(self):
    contents = """
package org.jni_zero;
public class FlagTest {
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @CalledByNative
  public static void foo(JniPtr<NativeFoo> ptr) {}
}
"""
    with self.assertRaisesRegex(parse_common.ParseError,
                                "Safe JNI pointers are not enabled"):
      _parse_java_file('FlagTest.java', contents, enable_safe_pointers=False)

  def testParseRawSafePointerError(self):
    contents = """
package org.jni_zero;
public class RawSafePtrTest {
  @CalledByNative
  public static void foo(JniPtr ptr) {}
}
"""
    with self.assertRaises(parse_common.ParseError):
      _parse_java_file('RawSafePtrTest.java',
                       contents,
                       enable_safe_pointers=True)

  def testParseSafePointerMissingJniTypeError(self):
    contents = """
package org.jni_zero;
public class MissingJniTypeTest {
  public interface NativeFoo extends JniTypeToken {}

  @CalledByNative
  public static void foo(JniPtr<NativeFoo> ptr) {}
}
"""
    with self.assertRaises(parse_common.ParseError):
      _parse_and_resolve('MissingJniTypeTest.java', contents)

  def testParseMaliciousGenerics(self):
    contents = """
package org.jni_zero;
public class MaliciousGenericsTest {
  @CalledByNative
  public static void foo(JniUniquePtr<? extends JniTypeToken> ptr) {}
}
"""
    with self.assertRaisesRegex(parse_common.ParseError,
                                "does not resolve to a C\\+\\+ type"):
      _parse_and_resolve('MaliciousGenericsTest.java', contents)

  def testParseSafePointerPrimitiveInnerError(self):
    contents = """
package org.jni_zero;
public class PrimitiveInnerTest {
  @CalledByNative
  public static void foo(JniUniquePtr<int> ptr) {}
}
"""
    with self.assertRaises(parse_common.ParseError):
      _parse_java_file('PrimitiveInnerTest.java',
                       contents,
                       enable_safe_pointers=True)

  def testParseProxyNativeShortBorrowReturnError(self):
    contents = """
package org.jni_zero;
public class ProxyReturnTest {
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @NativeMethods
  interface Natives {
    JniPtr<NativeFoo> get();
  }
}
"""
    with self.assertRaises(parse_common.ParseError):
      _parse_java_file('ProxyReturnTest.java',
                       contents,
                       enable_safe_pointers=True)

  def testParseCalledByNativeUniquePtrReturn(self):
    contents = """
package org.jni_zero;
public class ProxyReturnTest {
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @CalledByNative
  public static JniUniquePtr<NativeFoo> get() { return null; }
}
"""
    with self.assertRaisesRegex(
        parse_common.ParseError,
        r'@CalledByNative return types must use JniPtr'):
      _parse_java_file('ProxyReturnTest.java',
                       contents,
                       enable_safe_pointers=True)

  def testParseCalledByNativeRawPtrReturn(self):
    contents = """
package org.jni_zero;
public class ProxyReturnTest {
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @CalledByNative
  public static JniRawPtr<NativeFoo> get() { return null; }
}
"""
    with self.assertRaisesRegex(
        parse_common.ParseError,
        r'@CalledByNative return types must use JniPtr'):
      _parse_java_file('ProxyReturnTest.java',
                       contents,
                       enable_safe_pointers=True)

  def testParseCalledByNativeJniPtrReturn(self):
    contents = """
package org.jni_zero;
public class ProxyReturnTest {
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @CalledByNative
  public static JniPtr<NativeFoo> get() { return null; }
}
"""
    parsed_file = _parse_java_file('ProxyReturnTest.java',
                                   contents,
                                   enable_safe_pointers=True)
    cbn_class = parsed_file.classes_with_jni[0]
    get_method = cbn_class.called_by_natives[0]
    self.assertTrue(get_method.signature.return_type.is_safe_pointer())

  def testParseWithCatalog(self):
    contents = """
package org.jni_zero;
public class CatalogTest {
  @CalledByNative
  public static void foo(JniPtr<MyType> ptr) {}
}
"""
    catalog = {'org/jni_zero/MyType': '::my::cpp::Type'}
    parsed_file = java_parse.parse_java_file(
        'CatalogTest.java',
        contents,
        enable_safe_pointers=True,
        package_prefix=None,
        package_prefix_filter=None,
        allow_private_called_by_natives=False,
        type_catalog=catalog)

    cbn_class = parsed_file.classes_with_jni[0]
    foo_method = cbn_class.called_by_natives[0]
    param_type = foo_method.signature.param_list[0].java_type

    self.assertTrue(param_type.is_safe_pointer())
    my_type = param_type.generics[0]
    self.assertEqual('::my::cpp::Type', my_type.converted_type)

    self.assertEqual('jlong', param_type.to_boundary_cpp_type())
    self.assertEqual('::my::cpp::Type*', param_type.to_backend_cpp_type())

  def testParseSafePointerArrayError(self):
    contents = """
package org.jni_zero;
public class SafePointerArrayTest {
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @CalledByNative
  public static void foo(JniPtr<NativeFoo>[] ptrs) {}
}
"""
    with self.assertRaisesRegex(parse_common.ParseError,
                                "Arrays of safe pointers .* are not supported"):
      _parse_java_file('SafePointerArrayTest.java',
                       contents,
                       enable_safe_pointers=True)

  def testParseSafePointerArrayVariantsError(self):
    wrappers = ['JniPtr', 'JniUniquePtr', 'JniRawPtr']
    dimensions = ['[]', '[][]']
    for wrapper in wrappers:
      for dim in dimensions:
        contents_cbn_param = f"""
package org.jni_zero;
public class TestClass {{
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {{}}
  @CalledByNative
  public static void foo({wrapper}<NativeFoo>{dim} ptrs) {{}}
}}
"""
        with self.assertRaisesRegex(
            parse_common.ParseError,
            r"Arrays of safe pointers .* are not supported"):
          _parse_java_file('TestClass.java',
                           contents_cbn_param,
                           enable_safe_pointers=True)

        contents_cbn_ret = f"""
package org.jni_zero;
public class TestClass {{
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {{}}
  @CalledByNative
  public static {wrapper}<NativeFoo>{dim} foo() {{ return null; }}
}}
"""
        with self.assertRaisesRegex(
            parse_common.ParseError,
            r"Arrays of safe pointers .* are not supported"):
          _parse_java_file('TestClass.java',
                           contents_cbn_ret,
                           enable_safe_pointers=True)

        contents_native_param = f"""
package org.jni_zero;
public class TestClass {{
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {{}}
  @NativeMethods
  interface Natives {{
    void foo({wrapper}<NativeFoo>{dim} ptrs);
  }}
}}
"""
        with self.assertRaisesRegex(
            parse_common.ParseError,
            r"Arrays of safe pointers .* are not supported"):
          _parse_java_file('TestClass.java',
                           contents_native_param,
                           enable_safe_pointers=True)

        contents_native_ret = f"""
package org.jni_zero;
public class TestClass {{
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {{}}
  @NativeMethods
  interface Natives {{
    {wrapper}<NativeFoo>{dim} foo();
  }}
}}
"""
        with self.assertRaisesRegex(
            parse_common.ParseError,
            r"Arrays of safe pointers .* are not supported"):
          _parse_java_file('TestClass.java',
                           contents_native_ret,
                           enable_safe_pointers=True)

  def testParseProxyNativeUniquePtrParamError(self):
    contents = """
package org.jni_zero;
public class ProxyParamTest {
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @NativeMethods
  interface Natives {
    void set(JniUniquePtr<NativeFoo> ptr);
  }
}
"""
    with self.assertRaisesRegex(
        parse_common.ParseError,
        r'@NativeMethods parameters must use JniPtr<T>'):
      _parse_java_file('ProxyParamTest.java',
                       contents,
                       enable_safe_pointers=True)

  def testParseProxyNativeNullableMemberFirstParamError(self):
    contents = """
package org.jni_zero;
import androidx.annotation.Nullable;
public class NullableMemberTest {
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @NativeMethods
  interface Natives {
    void doSomething(@Nullable JniPtr<NativeFoo> self);
  }
}
"""
    with self.assertRaisesRegex(parse_common.ParseError,
                                r'cannot be @Nullable'):
      _parse_java_file('NullableMemberTest.java',
                       contents,
                       enable_safe_pointers=True)

  def testParseProxyNativeConflictingClassNameError(self):
    contents = """
package org.jni_zero;
public class ConflictClassTest {
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @NativeMethods
  interface Natives {
    @NativeClassQualifiedName("bar::Bar")
    void doSomething(JniPtr<NativeFoo> self);
  }
}
"""
    with self.assertRaisesRegex(
        parse_common.ParseError,
        r'specifies both @NativeClassQualifiedName and a safe pointer'):
      _parse_java_file('ConflictClassTest.java',
                       contents,
                       enable_safe_pointers=True)

  def testParseProxyNativeSafePtrNativePrefixError(self):
    contents = """
package org.jni_zero;
public class NativePrefixMemberTest {
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @NativeMethods
  interface Natives {
    void doSomething(JniPtr<NativeFoo> nativeFoo);
  }
}
"""
    with self.assertRaisesRegex(
        parse_common.ParseError,
        r'Use "self" to dispatch to a C\+\+ member function'):
      _parse_java_file('NativePrefixMemberTest.java',
                       contents,
                       enable_safe_pointers=True)

  def testParseProxyNativeRawPtrParamError(self):
    contents = """
package org.jni_zero;
public class ProxyParamTest {
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {}

  @NativeMethods
  interface Natives {
    void set(JniRawPtr<NativeFoo> ptr);
  }
}
"""
    with self.assertRaisesRegex(
        parse_common.ParseError,
        r'@NativeMethods parameters must use JniPtr<T>'):
      _parse_java_file('ProxyParamTest.java',
                       contents,
                       enable_safe_pointers=True)

  def testParseNonTemplatizedVectorError(self):
    contents = """
package org.jni_zero;
public class VectorTest {
  @CalledByNative
  public static void foo(@JniType("std::vector") String str) {}
}
"""
    with self.assertRaisesRegex(
        parse_common.ParseError,
        r'Found non-templatized @JniType\("std::vector"\)'):
      _parse_java_file('VectorTest.java', contents, enable_safe_pointers=True)

  def testParseVectorShorthand(self):
    contents = """
package org.jni_zero;
import java.util.Collection;
import java.util.List;
import java.util.Set;
public class VectorTest<T extends Foo> {
  @CalledByNative
  public static void arrays(
      @JniType("std::vector") int[] ints,
      @JniType("std::vector") String[] strs,
      @JniType("std::vector") Foo[] foos,
      @JniType("std::vector") Foo[][] foos2d,
      @JniType("std::vector") byte[][] bytes2d,
      @JniType("std::vector") List<String>[] listArray,
      @JniType("std::vector") Class<?>[] classes,
      @JniType("std::vector") Throwable[] throwables) {}

  @CalledByNative
  public void collections(
      @JniType("std::vector") List<Foo> listFoo,
      @JniType("std::vector") List<?> listWildcard,
      @JniType("std::vector") List<? extends Foo> listExtends,
      @JniType("std::vector") List<? super Foo> listSuper,
      @JniType("std::vector") List rawList,
      @JniType("std::vector") Set<String> setStr,
      @JniType("std::vector") Collection<Foo> collFoo,
      @JniType("std::vector") List<T> listTypeParam) {}
}
"""
    parsed = _parse_java_file('VectorTest.java', contents)
    by_name = {
        p.name: p.java_type.converted_type
        for m in parsed.outer_class.called_by_natives
        for p in m.signature.param_list
    }

    def ref(t):
      return f'std::vector<jni_zero::ScopedJavaLocalRef<{t}>>'

    self.assertEqual(
        by_name,
        {
            'ints': 'std::vector<int32_t>',
            'strs': ref('jstring'),
            'foos': ref('::JNI::org::jni_zero::JFoo'),
            'foos2d': ref('JArray<::JNI::org::jni_zero::JFoo>'),
            'bytes2d': ref('JArray<int8_t>'),
            'listArray': ref('::JNI::java::util::JList<jstring>'),
            'classes': ref('jclass'),
            'throwables': ref('jthrowable'),
            'listFoo': ref('::JNI::org::jni_zero::JFoo'),
            'listWildcard': ref('jobject'),
            'listExtends': ref('::JNI::org::jni_zero::JFoo'),
            'listSuper': ref('jobject'),
            'rawList': ref('jobject'),
            'setStr': ref('jstring'),
            'collFoo': ref('::JNI::org::jni_zero::JFoo'),
            'listTypeParam': ref('::JNI::org::jni_zero::JFoo'),
        },
    )

  def testParseKotlinComments(self):
    # Uses ''' since the Kotlin code contains """.
    contents = '''
/* Block comment. */
package org.jni_zero
// comment
class MyClass {
    /* Comment with a "quote" in it. */
    val s = """a"b/*"""
    @NativeMethods
    interface Natives {
        fun foo(): Int
    }
    val t = "*/"
}
'''
    expected = """\
public class MyClass {
}
native int foo();
"""
    parsed_file = _parse_kotlin_file('MyClass.kt', contents)
    self._assert_golden(expected, parsed_file)

  def testParseKotlinPackageAndImports(self):
    contents = """
package org.jni_zero

import org.chromium.base.Callback

class ImportTest {
    @NativeMethods
    interface Natives {
        fun takeCallback(c: Callback<String>)
    }
}
"""
    expected = """\
public class ImportTest {
}
native void takeCallback(Callback<String> c);
"""
    parsed_file = _parse_kotlin_file('ImportTest.kt', contents)
    self._assert_golden(expected, parsed_file)

  def testParseKotlinTypesAndNullability(self):
    contents = """
package org.jni_zero

class SampleTypes {
    @NativeMethods
    interface Natives {
        fun testArrays(
            b: ByteArray,
            bNull: ByteArray?,
            i: IntArray,
            boxed: Array<Int>,
            strs: Array<String>,
            strsNull: Array<String>?,
            nested: Array<IntArray>,
        ): ByteArray
        fun testBoxed(
            z: Boolean?,
            b: Byte?,
            c: Char?,
            s: Short?,
            i: Int?,
            l: Long?,
            f: Float?,
            d: Double?,
        ): Int?
        fun testCollections(
            list: List<String>,
            map: Map<String, Int>,
            set: Set<String>,
            mList: MutableList<String>,
            mMap: MutableMap<String, Int>,
            mSet: MutableSet<String>,
        ): List<String>?
        fun testOtherCollections(
            collection: Collection<String>,
            mCollection: MutableCollection<String>,
            arrayList: ArrayList<String>,
            hashMap: HashMap<String, Int>,
            hashSet: HashSet<String>,
        )
        fun testPrimitives(
            z: Boolean,
            b: Byte,
            c: Char,
            s: Short,
            i: Int,
            l: Long,
            f: Float,
            d: Double,
        )
        fun testProjections(
            star: List<*>,
            covariant: MutableList<out String>,
            contravariant: MutableList<in String>,
        )
        fun testStrings(
            s: String,
            sNull: String?,
            o: Any,
            oNull: Any?,
        ): String
    }
}
"""
    expected = """\
public class SampleTypes {
}
native byte[] testArrays(byte[] b, @Nullable byte[] bNull, int[] i, Integer[] boxed, String[] strs, @Nullable String[] strsNull, int[][] nested);
native @Nullable Integer testBoxed(@Nullable Boolean z, @Nullable Byte b, @Nullable Character c, @Nullable Short s, @Nullable Integer i, @Nullable Long l, @Nullable Float f, @Nullable Double d);
native @Nullable java.util.List<String> testCollections(java.util.List<String> list, java.util.Map<String, Integer> map, java.util.Set<String> set, java.util.List<String> mList, java.util.Map<String, Integer> mMap, java.util.Set<String> mSet);
native void testOtherCollections(java.util.Collection<String> collection, java.util.Collection<String> mCollection, java.util.ArrayList<String> arrayList, java.util.HashMap<String, Integer> hashMap, java.util.HashSet<String> hashSet);
native void testPrimitives(boolean z, byte b, char c, short s, int i, long l, float f, double d);
native void testProjections(java.util.List<Object> star, java.util.List<String> covariant, java.util.List<Object> contravariant);
native String testStrings(String s, @Nullable String sNull, Object o, @Nullable Object oNull);
"""
    parsed_file = _parse_kotlin_file('SampleTypes.kt', contents)
    self._assert_golden(expected, parsed_file)

  def testParseKotlinAnnotationsAndNativePtr(self):
    contents = """
package org.jni_zero

@JNINamespace("sample")
class SampleAnnotations {
    @NativeMethods
    interface Natives {
        @NativeClassQualifiedName("MyCppClass")
        fun customCppClass(nativePtr: Long)
        fun init(nativeSampleAnnotations: Long)
        fun omittedReturn()
        fun passCppString(str: @JniType("std::string") String)
        fun passVectors(
            ints: @JniType("std::vector") IntArray,
            strs: @JniType("std::vector") Array<String>,
            list: @JniType("std::vector") List<String>,
        ): @JniType("std::vector") IntArray
        fun returnCppString(): @JniType("std::string") String
    }
}
"""
    expected = """\
public class SampleAnnotations {
}
native void customCppClass(long nativePtr);
native void init(long nativeSampleAnnotations);
native void omittedReturn();
native void passCppString(@JniType("std::string") String str);
native @JniType("std::vector<int32_t>") int[] passVectors(@JniType("std::vector<int32_t>") int[] ints, @JniType("std::vector<jni_zero::ScopedJavaLocalRef<jstring>>") String[] strs, @JniType("std::vector<jni_zero::ScopedJavaLocalRef<jstring>>") java.util.List<String> list);
native @JniType("std::string") String returnCppString();
"""
    parsed_file = _parse_kotlin_file('SampleAnnotations.kt', contents)
    self._assert_golden(expected, parsed_file)
    self.assertEqual(parsed_file.jni_namespace, 'sample')
    self.assertEqual(parsed_file.proxy_visibility, 'public')

  def testParseKotlinOuterClassGenerics(self):
    contents = """
package org.jni_zero

class MyClass<T : List<String>, out P : Any> {
    @NativeMethods
    interface Natives {
        fun foo()
    }
}
"""
    expected = """\
public class MyClass<T extends java.util.List<String>, P> {
}
native void foo();
"""
    parsed_file = _parse_kotlin_file('MyClass.kt', contents)
    self._assert_golden(expected, parsed_file)

  def testParseKotlinNestedClasses(self):
    contents = """
package org.jni_zero

class MyClass
@JvmOverloads
internal constructor(
    val id: Int = 0,
) {
    data class Point(val x: Int, val y: Int)

    class Inner {
        val x = 1
    }

    @NativeMethods
    interface Natives {
        fun foo(p: Point, i: Inner, e: Empty, t: TopLevel)
    }

    class Empty
}

data class TopLevel(val x: Int)
"""
    expected = """\
public class MyClass {
}
native void foo(MyClass.Point p, MyClass.Inner i, MyClass.Empty e, TopLevel t);
"""
    parsed_file = _parse_kotlin_file('MyClass.kt', contents)
    self._assert_golden(expected, parsed_file)

  def testParseKotlinPackagePrefix(self):
    contents = """
package org.jni_zero

class MyClass {
    @NativeMethods
    interface Natives {
        fun foo(o: OtherClass)
    }
}
"""
    parsed_file = _parse_kotlin_file('MyClass.kt',
                                     contents,
                                     package_prefix='prefix')

    param_type = parsed_file.proxy_methods[0].signature.param_list[0].java_type
    self.assertEqual(param_type.java_class.full_name_with_slashes,
                     'prefix/org/jni_zero/OtherClass')

  def testParseKotlinErrors(self):
    with self.assertRaisesRegex(parse_common.ParseError,
                                'Unable to find "package" line'):
      _parse_kotlin_file('MyClass.kt', 'class MyClass {}')

    with self.assertRaisesRegex(parse_common.ParseError, 'No classes found'):
      _parse_kotlin_file('MyClass.kt', 'package foo\n')

    with self.assertRaisesRegex(
        parse_common.ParseError,
        'Found class "YourClass" but expected "MyClass"'):
      _parse_kotlin_file('MyClass.kt', 'package foo\nclass YourClass {}')

    # Generic methods are not supported (nor are they in Java), and must not be
    # silently skipped.
    with self.assertRaisesRegex(
        parse_common.ParseError,
        'Could not parse all methods within @NativeMethod interface'):
      _parse_kotlin_file(
          'MyClass.kt', 'package foo\nclass MyClass {\n@NativeMethods\n'
          'interface A {\nfun <T> a(t: T)\nfun b()\n}\n}')

  def testParseKotlinSafePointers(self):
    contents_valid = """
package org.jni_zero

class SafePointerTest {
    @JniType("::my::cpp::Foo")
    interface NativeFoo : JniTypeToken

    @NativeMethods
    interface Natives {
        fun createFoo(): JniUniquePtr<NativeFoo>
        fun useFoo(self: JniPtr<NativeFoo>)
    }
}
"""
    parsed_file = _parse_kotlin_file('SafePointerTest.kt',
                                     contents_valid,
                                     enable_safe_pointers=True)
    self.assertEqual(
        parsed_file.type_tokens,
        {'org/jni_zero/SafePointerTest$NativeFoo': '::my::cpp::Foo'})

    contents_ret_ptr = """
package org.jni_zero

class SafePointerTest {
    @NativeMethods
    interface Natives {
        fun getPtr(): JniPtr<NativeFoo>
    }
}
"""
    with self.assertRaisesRegex(
        parse_common.ParseError,
        r'returns JniPtr, but a short-borrow pointer is auto-invalidated'):
      _parse_kotlin_file('SafePointerTest.kt',
                         contents_ret_ptr,
                         enable_safe_pointers=True)

    contents_nullable_self = """
package org.jni_zero

class SafePointerTest {
    @NativeMethods
    interface Natives {
        fun foo(self: JniPtr<NativeFoo>?)
    }
}
"""
    with self.assertRaisesRegex(parse_common.ParseError,
                                r'cannot be @Nullable'):
      _parse_kotlin_file('SafePointerTest.kt',
                         contents_nullable_self,
                         enable_safe_pointers=True)

  def testParseKotlinCalledByNative(self):
    contents = """
package org.jni_zero

class MyFeature @CalledByNative constructor(val id: Long) {
    @CalledByNative
    constructor(name: String) : this(0)

    @get:CalledByNative
    val count: Int = 42

    @get:CalledByNative
    val isEnabled: Boolean = true

    @CalledByNative
    fun onEvent(code: Int, message: String): Boolean {
        return true
    }

    @CalledByNativeForTesting
    fun onForTesting() {}

    @CalledByNativeUnchecked
    fun onUnchecked(): Int = 1

    companion object Factory {
        @JvmStatic
        @CalledByNative
        fun create(id: Long): MyFeature = MyFeature(id)

        @get:JvmStatic
        @get:CalledByNative
        val staticCount: Int = 42
    }

    object Helper {
        @JvmStatic
        @CalledByNative
        fun help() {}
    }

    sealed interface State
    data object Idle : State
    open class Base

    class Inner @CalledByNative constructor() {
        @CalledByNative
        fun innerMethod(): Int = 2
    }
}
"""
    expected = """\
public class MyFeature {
  public void <init>(long id);
  public void <init>(String name);
  public int getCount();
  public boolean isEnabled();
  public boolean onEvent(int code, String message);
  public void onForTesting();
  public int onUnchecked();
  public static MyFeature create(long id);
  public static int getStaticCount();
}
public class MyFeature.Helper {
  public static void help();
}
public class MyFeature.Inner {
  public void <init>();
  public int innerMethod();
}
"""
    parsed_file = _parse_kotlin_file('MyFeature.kt', contents)
    self._assert_golden(expected, parsed_file)
    unchecked = [
        cbn.name for c in parsed_file.classes_with_jni
        for cbn in c.called_by_natives if cbn.unchecked
    ]
    self.assertEqual(unchecked, ['onUnchecked'])

  def testParseKotlinCalledByNativeSingletonObject(self):
    contents = """
package org.jni_zero

object MySingleton {
    @JvmStatic
    @CalledByNative
    fun foo(): Int = 1
}
"""
    expected = """\
public class MySingleton {
  public static int foo();
}
"""
    parsed_file = _parse_kotlin_file('MySingleton.kt', contents)
    self._assert_golden(expected, parsed_file)

  def testParseKotlinCalledByNativeErrors(self):

    def parse_members(members, **kwargs):
      contents = f'package org.jni_zero\nclass MyFeature {{\n{members}}}\n'
      return _parse_kotlin_file('MyFeature.kt', contents, **kwargs)

    private_members = '@CalledByNative\nprivate fun secret() {}\n'
    with self.assertRaisesRegex(parse_common.ParseError, 'must not be private'):
      parse_members(private_members)
    parsed_file = parse_members(private_members,
                                allow_private_called_by_natives=True)
    self.assertEqual(len(parsed_file.classes_with_jni[0].called_by_natives), 1)

    # Declarations that would be mistranslated must not be silently skipped.
    for members in [
        '@set:CalledByNative\nvar count: Int = 0\n',
        # Kotlin mangles the JVM names of internal members.
        '@CalledByNative\ninternal fun foo() {}\n',
        '@CalledByNative\nfun <T> foo(t: T) {}\n',
        # Types are inferred when not explicit.
        '@CalledByNative\nfun foo() = 1\n',
        '@get:CalledByNative\nval count = 1\n',
    ]:
      with self.assertRaisesRegex(parse_common.ParseError,
                                  'Could not parse @CalledByNative'):
        parse_members(members)

    with self.assertRaisesRegex(parse_common.ParseError,
                                'return types must use JniPtr'):
      parse_members(
          '@CalledByNative\nfun get(): JniUniquePtr<NativeFoo> = TODO()\n',
          enable_safe_pointers=True)

  def testParseAccessedByNativeFields(self):
    contents = """
package org.jni_zero;
import java.util.List;
@NullMarked
public class FieldTest {
  private int mIgnoredField = 42;

  @AccessedByNative
  private static volatile long sCount = 0;

  @AccessedByNative
  public static final String CONST_NAME = computeName();

  @SuppressWarnings({"NullAway", "unused;"})
  @JniType("std::string")
  @AccessedByNative
  private @Nullable String mConverted;

  private @AccessedByNative transient Outer.@Nullable Inner[] mNestedArray;

  @AccessedByNative
  private List<String> mList;

  static class Inner {
    @AccessedByNative("Inner")
    int mInnerField;
  }
}
"""
    expected = """\
public class FieldTest {
  public @JniType("std::string") @Nullable String mConverted;
  public List<String> mList;
  public @Nullable Outer.Inner[] mNestedArray;
  public static long sCount;
  public static final String CONST_NAME;
}
public class FieldTest.Inner {
  public int mInnerField;
}
"""
    parsed_file = _parse_java_file('FieldTest.java', contents)
    self._assert_golden(expected, parsed_file)

  def testParseAccessedByNativeErrors(self):

    def parse_members(members, **kwargs):
      contents = f'package org.jni_zero;\npublic class FieldTest {{\n{members}}}\n'
      return _parse_java_file('FieldTest.java', contents, **kwargs)

    for members in [
        '@AccessedByNative\nvoid notAField() {}\n',
        '@AccessedByNative\nint a, b;\n',
        'void broken() @AccessedByNative int x;\n',
    ]:
      with self.assertRaisesRegex(parse_common.ParseError,
                                  'Could not parse @AccessedByNative field'):
        parse_members(members)

    for wrapper in ['JniPtr', 'JniRawPtr', 'JniUniquePtr']:
      members = f"""
  @JniType("::foo::Foo")
  public interface NativeFoo extends JniTypeToken {{}}
  @AccessedByNative
  private {wrapper}<NativeFoo> mPtr;
"""
      with self.assertRaisesRegex(
          parse_common.ParseError,
          '@AccessedByNative is not supported on safe pointer fields'):
        parse_members(members, enable_safe_pointers=True)

  def testCollectClassesThatRequireAccessorsArrays(self):
    contents = """
package org.jni_zero;
import pkg.FinalFieldArr;
import pkg.CbnRetArr;
import pkg.NativeParamArr;
import pkg.ProxyRetArr;
public class ArrayAccessorTest {
  @AccessedByNative
  public final @JniType("std::vector<Cpp>") FinalFieldArr[] mFinalArr = null;

  @CalledByNative
  public static @JniType("std::vector<Cpp>") CbnRetArr[] getCbnArr() {
    return null;
  }

  @NativeMethods
  interface Natives {
    void passArr(@JniType("std::vector<Cpp>") NativeParamArr[] arr);
    @JniType("std::vector<Cpp>") ProxyRetArr[] getProxyArr();
  }
}
"""
    parsed_file = _parse_java_file('ArrayAccessorTest.java', contents)
    non_proxy_ret_type = java_types.JavaType(
        array_dimensions=1,
        java_class=java_types.JavaClass('pkg/NonProxyRet'),
        converted_type='std::vector<Cpp>')
    parsed_file.outer_class.non_proxy_methods.append(
        parse_common.ParsedNative(static=True,
                                  name='nativeGetNonProxy',
                                  signature=java_types.JavaSignature(
                                      return_type=non_proxy_ret_type,
                                      param_types=(),
                                      param_list=java_types.EMPTY_PARAM_LIST)))
    jni_obj = jni_generator.JniObject(parsed_file, from_javap=False)
    accessor_names = {
        c.full_name_with_slashes
        for c in jni_obj.CollectClassesThatRequireAccessors()
    }
    self.assertIn('pkg/NonProxyRet', accessor_names)
    # Final fields, @CalledByNative returns, @NativeMethods params, and
    # app-class @NativeMethods array returns (which receive Foo.class implicitly
    # from the Java proxy) do not need generated class accessors.
    self.assertNotIn('pkg/FinalFieldArr', accessor_names)
    self.assertNotIn('pkg/CbnRetArr', accessor_names)
    self.assertNotIn('pkg/NativeParamArr', accessor_names)
    self.assertNotIn('pkg/ProxyRetArr', accessor_names)

  def testParseFBoundedTypeParam(self):
    java_contents = """
package org.jni_zero;
public class MyClass<E extends Enum<E>> {
  @CalledByNative
  public E getValue() { return null; }
}
"""
    parsed_java = _parse_java_file('MyClass.java', java_contents)
    ret_type = parsed_java.classes_with_jni[0].called_by_natives[
        0].signature.return_type
    self.assertTrue(ret_type.java_class.is_generic_type())
    self.assertTrue(ret_type.java_class.upper_bound_type.generics[0].java_class.
                    is_generic_type())
    self.assertEqual(ret_type.to_jni_cpp_type(),
                     '::JNI::java::lang::JEnum<jobject>')
    lazy_java = {
        t.java_class.full_name_with_slashes
        for t in jni_generator.JniObject(
            parsed_java, from_javap=False).CollectTypesToBeLazilyDefined()
    }
    self.assertEqual(lazy_java, {'org/jni_zero/MyClass', 'java/lang/Enum'})

    kt_contents = """
package org.jni_zero
class MyClass<E : Enum<E>> {
  @CalledByNative
  fun getValue(): E? = null
}
"""
    parsed_kt = _parse_kotlin_file('MyClass.kt', kt_contents)
    kt_ret = parsed_kt.classes_with_jni[0].called_by_natives[
        0].signature.return_type
    self.assertTrue(kt_ret.java_class.is_generic_type())
    self.assertEqual(kt_ret.to_jni_cpp_type(),
                     '::JNI::java::lang::JEnum<jobject>')
    lazy_kt = {
        t.java_class.full_name_with_slashes
        for t in jni_generator.JniObject(
            parsed_kt, from_javap=False).CollectTypesToBeLazilyDefined()
    }
    self.assertEqual(lazy_kt, {'org/jni_zero/MyClass', 'java/lang/Enum'})

    chained_contents = """
package org.jni_zero;
import pkg.Foo;
public class Chained<B extends A, A extends Foo> {
  @CalledByNative
  public <C extends B> B getValues(C[] items) { return null; }
}
"""
    parsed_chained = _parse_java_file('Chained.java', chained_contents)
    cbn = parsed_chained.classes_with_jni[0].called_by_natives[0]
    self.assertEqual(cbn.signature.return_type.to_descriptor(), 'Lpkg/Foo;')
    self.assertEqual(cbn.signature.return_type.to_jni_cpp_type(),
                     '::JNI::pkg::JFoo')
    self.assertEqual(cbn.signature.param_types[0].to_descriptor(), '[Lpkg/Foo;')
    self.assertEqual(cbn.signature.param_types[0].to_jni_cpp_type(),
                     'JArray<::JNI::pkg::JFoo>')
    chained_obj = jni_generator.JniObject(parsed_chained, from_javap=False)
    self.assertEqual(
        {
            t.java_class.full_name_with_slashes
            for t in chained_obj.CollectTypesToBeLazilyDefined()
        }, {'org/jni_zero/Chained', 'pkg/Foo'})
    self.assertEqual(
        {
            c.full_name_with_slashes
            for c in chained_obj.CollectClassesThatRequireAccessors()
        }, {'org/jni_zero/Chained', 'pkg/Foo'})

  def testFromJniBooleanCast(self):
    contents = """
package org.jni_zero;
public class BoolTest {
  @CalledByNative
  public static @JniType("MyBool") boolean getBool() { return false; }

  @CalledByNative
  public static @JniType("MyInt") int getInt() { return 0; }
}
"""
    parsed = _parse_java_file('BoolTest.java', contents)
    by_name = {
        m.name: m.signature.return_type
        for m in parsed.classes_with_jni[0].called_by_natives
    }
    sb_bool = common.StringBuilder()
    convert_type.from_jni_expression(sb_bool, '_ret', by_name['getBool'])
    self.assertEqual(sb_bool.to_string(),
                     'jni_zero::FromJniType<MyBool>(static_cast<bool>(_ret))')

    sb_int = common.StringBuilder()
    convert_type.from_jni_expression(sb_int, '_ret', by_name['getInt'])
    self.assertEqual(sb_int.to_string(), 'jni_zero::FromJniType<MyInt>(_ret)')

  def testNeedsImplicitArrayElementClassParam(self):
    contents = """
package org.jni_zero;
import pkg.Foo;
public class ArrayReturns {
  @NativeMethods
  interface Natives {
    @JniType("std::vector<int32_t>") int[] getIntArray();
    @JniType("std::vector<std::vector<int32_t>>") int[][] get2dIntArray();
    @JniType("std::vector<std::string>") String[] getStringArray();
    @JniType("std::vector<jni_zero::ScopedJavaLocalRef<jobject>>") Object[] getObjectArray();
    @JniType("std::vector<CppFoo>") Foo[] getFooArray();
    @JniType("std::vector<std::vector<CppFoo>>") Foo[][] get2dFooArray();
  }
}
"""
    parsed = _parse_java_file('ArrayReturns.java', contents)
    by_name = {m.name: m.signature.return_type for m in parsed.proxy_methods}
    self.assertFalse(
        proxy.needs_implicit_array_element_class_param(by_name['getIntArray']))
    self.assertIsNone(by_name['get2dIntArray'].java_class)
    self.assertFalse(
        proxy.needs_implicit_array_element_class_param(
            by_name['get2dIntArray']))
    self.assertFalse(
        proxy.needs_implicit_array_element_class_param(
            by_name['getStringArray']))
    self.assertFalse(
        proxy.needs_implicit_array_element_class_param(
            by_name['getObjectArray']))
    self.assertTrue(
        proxy.needs_implicit_array_element_class_param(by_name['getFooArray']))
    self.assertTrue(
        proxy.needs_implicit_array_element_class_param(
            by_name['get2dFooArray']))

    # Verify 2D @JniType codegen (to_jni_expression & from_jni_expression) and
    # leaf class emission in Java/Kotlin proxies (Foo.class, not Foo[].class).
    jni_obj = jni_generator.JniObject(parsed, from_javap=False)
    natives_by_name = {n.name: n for n in jni_obj.proxy_natives}
    self.assertEqual(
        proxy_impl_java._implicit_array_class_param(
            natives_by_name['get2dFooArray'], jni_obj.type_resolver),
        'Foo.class')
    self.assertEqual(
        proxy_impl_kotlin._implicit_array_class_param(
            natives_by_name['get2dFooArray'], jni_obj.type_resolver),
        'Foo::class.java')

    sb = common.StringBuilder()
    convert_type.to_jni_expression(sb, 'v', by_name['get2dIntArray'])
    self.assertEqual(sb.to_string(),
                     'jni_zero::ToJniType<JArray<JArray<int32_t>>>(v)')

    sb = common.StringBuilder()
    convert_type.to_jni_expression(sb, 'v', by_name['get2dFooArray'],
                                   'jarrayClazz')
    self.assertEqual(
        sb.to_string(),
        'jni_zero::ToJniType<JArray<JArray<::JNI::pkg::JFoo>>>(v, jarrayClazz)')

    sb = common.StringBuilder()
    convert_type.from_jni_expression(sb, 'v', by_name['get2dFooArray'])
    self.assertEqual(
        sb.to_string(),
        'jni_zero::FromJniType<std::vector<std::vector<CppFoo>>>(\n'
        '    jni_zero::CreateLeaky(env, '
        'static_cast<JArray<JArray<::JNI::pkg::JFoo>>>(v)))')

  def testJavaTypeOrderingWithRawAndParameterizedGenerics(self):
    raw = java_types.LIST_CLASS.as_type()
    param = java_types.JavaType(java_class=java_types.LIST_CLASS,
                                generics=(java_types.STRING, ))
    self.assertEqual(raw.generics, ())
    self.assertLess(raw, param)
    self.assertFalse(param < raw)

    # from-source still rejects mixed raw and parameterized uses with the
    # explicit arity error instead of crashing with TypeError while sorting.
    contents = """
package org.jni_zero;
import java.util.List;
public class MixedRaw {
  @CalledByNative
  static List<String> read(int a) { return null; }
  @CalledByNative
  static List read() { return null; }
}
"""
    parsed = _parse_java_file('MixedRaw.java', contents)
    jni_obj = jni_generator.JniObject(parsed, from_javap=False)
    with self.assertRaisesRegex(Exception, 'different number of generics'):
      jni_obj.CollectTypesToBeLazilyDefined()

  def testParseJavapNormalizesMixedRawAndParameterizedTypes(self):
    contents = """
public final class android.os.FakeParcel<T extends java.lang.Comparable> {
  public java.util.List rawField;
  public static android.os.FakeParcel createRaw();
  public T getItem();
  public <U extends java.lang.Comparable> U echo(U);
  public <W extends java.util.Set<java.lang.String>> void onlyInBound(java.lang.Class<W>);
  public void takeRawSet(java.util.Set);
  public java.lang.String getBridge(java.util.List<?>);
  public java.lang.Object getBridge(java.util.List);
  public java.util.ArrayList readArrayList(java.lang.ClassLoader);
  public <E> java.util.ArrayList<E> readArrayList(java.lang.ClassLoader, java.lang.Class<? extends E>);
  public void readMap(java.util.Map, java.lang.ClassLoader);
  public <K, V> void readMap(java.util.Map<? super K, ? super V>, java.lang.ClassLoader, java.lang.Class<K>, java.lang.Class<V>);
  public void takeNested(java.util.List<java.util.Map>);
  public void takeComparable(java.lang.Comparable<java.lang.String>);
}
"""
    expected = """\
public class FakeParcel<T extends Comparable<Object>> {
  public <U extends Comparable<Object>> @Nullable U echo(@Nullable U p0);
  public @Nullable String getBridge(@Nullable java.util.List<Object> p0);
  public @Nullable T getItem();
  public <W extends java.util.Set<String>> void onlyInBound(@Nullable Class p0);
  public <E> @Nullable java.util.ArrayList<E> readArrayList(@Nullable ClassLoader p0, @Nullable Class p1);
  public @Nullable java.util.ArrayList<Object> readArrayList(@Nullable ClassLoader p0);
  public void readMap(@Nullable java.util.Map<Object, Object> p0, @Nullable ClassLoader p1);
  public <K, V> void readMap(@Nullable java.util.Map<Object, Object> p0, @Nullable ClassLoader p1, @Nullable Class p2, @Nullable Class p3);
  public void takeComparable(@Nullable Comparable<String> p0);
  public void takeNested(@Nullable java.util.List<java.util.Map<Object, Object>> p0);
  public void takeRawSet(@Nullable java.util.Set<Object> p0);
  public static @Nullable FakeParcel<Object> createRaw();
  public @Nullable java.util.List<Object> rawField;
}
"""
    parsed = java_parse.parse_javap_data('android/os/FakeParcel.class',
                                         contents)
    self._assert_golden(expected, parsed)
    jni_obj = jni_generator.JniObject(parsed, from_javap=True)
    arities = {
        t.java_class.full_name_with_slashes: t.num_generics
        for t in jni_obj.CollectTypesToBeLazilyDefined()
    }
    self.assertEqual(arities['android/os/FakeParcel'], 1)
    self.assertEqual(arities['java/lang/Comparable'], 1)
    self.assertEqual(arities['java/util/ArrayList'], 1)
    self.assertEqual(arities['java/util/List'], 1)
    self.assertEqual(arities['java/util/Map'], 2)
    self.assertEqual(arities['java/util/Set'], 1)


if __name__ == '__main__':
  unittest.main()
