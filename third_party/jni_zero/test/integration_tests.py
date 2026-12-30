#!/usr/bin/env python3
# Copyright 2012 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for jni_zero.py.

This test suite contains various tests for the JNI generator.
It exercises the low-level parser all the way up to the
code generator and ensures the output matches a golden
file.
"""

import collections
import concurrent.futures
import copy
import difflib
import functools
import glob
import json
import logging
import os
import pathlib
import pickle
import re
import shlex
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import zipfile

_SCRIPT_DIR = os.path.normpath(os.path.dirname(__file__))
_GOLDENS_DIR = os.path.join(_SCRIPT_DIR, 'golden')
_EXTRA_INCLUDES = 'extra_include.h'
_JAVA_SRC_DIR = os.path.join(_SCRIPT_DIR, 'java', 'src', 'org', 'jni_zero')
sys.path.append(os.path.normpath(os.path.join(_SCRIPT_DIR, os.pardir)))
sys.path.append(
    os.path.join(_SCRIPT_DIR, os.pardir, os.pardir, os.pardir, 'build',
                 'android'))
import java_home  # noqa: E402

_JAVAP_PATH = os.path.normpath(
    os.path.join(_SCRIPT_DIR, os.pardir, os.pardir, 'jdk', 'javap.sh'))

# Set this environment variable in order to regenerate the golden text
# files.
_REBASELINE = os.environ.get('REBASELINE', '0') != '0'

_accessed_goldens = set()
_accessed_goldens_lock = threading.Lock()


class CliOptions:

  def __init__(self,
               is_final=False,
               is_javap=False,
               is_gen_register_natives=False,
               **kwargs):
    if is_final:
      self.action = 'generate-final'
    elif is_javap:
      self.action = 'from-jar'
    elif is_gen_register_natives:
      self.action = 'gen-register-natives'
    else:
      self.action = 'from-source'

    self.input_files = []
    self.jar_file = None
    self.jar_files = []
    self.output_dir = None
    self.shared_header_files = None if is_final else []
    self.unshared_header_files = None if is_final else []
    self.header_path = None
    self.linker_script_path = None
    self.register_natives_name = None
    self.class_blocklist = None
    self.enable_jni_multiplexing = False
    self.enable_safe_pointers = False
    self.dep_jni_pickles = None
    self.dep_jni_pickles_file = None
    self.weak_called_by_natives = False
    self.omit_legacy_called_by_natives = False
    self.package_prefix = None
    self.package_prefix_filter = None
    self.use_proxy_hash = False
    self.extra_include = None if is_final else _EXTRA_INCLUDES
    self.module_name = None
    self.add_stubs_for_missing_native = False
    self.include_test_only = False
    self.manual_jni_registration = False
    self.header_path = None
    self.impl_path = None
    self.jni_pickle = None
    self.remove_uncalled_methods = False
    self.needs_javap = is_javap or is_gen_register_natives
    self.__dict__.update(kwargs)

  def to_args(self):
    ret = [
        os.path.join(_SCRIPT_DIR, os.pardir, 'jni_zero.py'),
        self.action,
        '--include-path-prefix=overridden/',
    ]

    if self.enable_jni_multiplexing:
      ret.append('--enable-jni-multiplexing')
    if self.weak_called_by_natives:
      ret.append('--weak-called-by-natives')
    if self.omit_legacy_called_by_natives:
      ret.append('--omit-legacy-called-by-natives')
    if self.package_prefix:
      ret += ['--package-prefix', self.package_prefix]
    if self.package_prefix_filter:
      ret += ['--package-prefix-filter', self.package_prefix_filter]
    if self.use_proxy_hash:
      ret.append('--use-proxy-hash')
    if self.output_dir:
      ret += ['--output-dir', self.output_dir]
    if self.input_files:
      for f in self.input_files:
        ret += ['--input-file', f]
    if self.shared_header_files:
      for f in self.shared_header_files:
        ret += ['--shared-header-name', f]
    if self.unshared_header_files:
      for f in self.unshared_header_files:
        ret += ['--unshared-header-name', f]
    if self.jar_file:
      ret += ['--jar-file', self.jar_file]
    if self.extra_include:
      ret += ['--extra-include', self.extra_include]
    if self.add_stubs_for_missing_native:
      ret.append('--add-stubs-for-missing-native')
    if self.header_path:
      ret += ['--header-path', self.header_path]
    if self.impl_path:
      ret += ['--impl-path', self.impl_path]
    if self.jni_pickle:
      ret += ['--jni-pickle', self.jni_pickle]
    if self.linker_script_path:
      ret += ['--linker-script-path', self.linker_script_path]
    if self.register_natives_name:
      ret += ['--register-natives-name', self.register_natives_name]
    if self.class_blocklist:
      ret += ['--class-blocklist', self.class_blocklist]
    if self.include_test_only:
      ret.append('--include-test-only')
    if self.manual_jni_registration:
      ret.append('--manual-jni-registration')
    if self.module_name:
      ret += ['--module-name', self.module_name]
    if self.remove_uncalled_methods:
      ret.append('--remove-uncalled-methods')
    if self.enable_safe_pointers and self.action != 'generate-final':
      ret.append('--enable-safe-pointers')
    if self.dep_jni_pickles:
      for pickle_path in self.dep_jni_pickles:
        ret += ['--dep-jni-pickle', pickle_path]
    if self.dep_jni_pickles_file:
      ret += ['--dep-jni-pickles-file', self.dep_jni_pickles_file]
    if self.action == 'gen-register-natives':
      ret += self.jar_files
    if self.needs_javap:
      ret += ['--javap', _JAVAP_PATH]
    return ret


def _MakePrefixes(options):
  package_prefix = ''
  if options.package_prefix:
    package_prefix = options.package_prefix.replace('.', '/') + '/'
  module_prefix = ''
  if options.module_name:
    module_prefix = f'{options.module_name}_'
  return package_prefix, module_prefix


def _WriteMetadataJson(path, pickle_paths, *, bazel_format):
  if bazel_format:
    data = [{'java_files': pickle_paths, 'module_name': ''}]
  else:
    data = pickle_paths
  path.write_text(json.dumps(data))


def _WriteJniPickle(pickle_path, sources, **kwargs):
  """Runs from-source on |sources| to create a .jni.pickle."""
  from_source_options = CliOptions(input_files=sources,
                                   jni_pickle=pickle_path,
                                   **kwargs)
  cmd = from_source_options.to_args() + ['--allow-private-called-by-natives']
  logging.info('Running: %s', shlex.join(cmd))
  subprocess.check_call(cmd)


def _WriteUnusedTypePickle(tdir):
  """Creates a .jni.pickle defining an unused @JniType token."""
  unused_java = os.path.join(tdir, 'SampleTypeUnused.java')
  pathlib.Path(unused_java).write_text(
      'package org.jni_zero;\n'
      '@JniType("::my::cpp::Unused")\n'
      'public interface SampleTypeUnused extends JniTypeToken {}\n')
  pickle_path = os.path.join(tdir, 'catalog1.jni.pickle')
  _WriteJniPickle(pickle_path, [unused_java], enable_safe_pointers=True)
  return pickle_path


def _SourcesToPickles(tdir, prefix, sources, options):
  """Converts .java/.kt/.jni.pickle paths into .jni.pickle paths."""
  ret = []
  by_module = collections.defaultdict(list)
  for src in dict.fromkeys(sources):
    if src.endswith('.jni.pickle'):
      ret.append(src)
    else:
      module_name = 'module' if 'SampleModule.java' in src else None
      by_module[module_name].append(os.path.join(_JAVA_SRC_DIR, src))
  for idx, (module_name, srcs) in enumerate(by_module.items()):
    pickle_path = os.path.join(tdir, f'{prefix}_{idx}.jni.pickle')
    _WriteJniPickle(pickle_path,
                    srcs,
                    module_name=module_name,
                    package_prefix=options.package_prefix,
                    package_prefix_filter=options.package_prefix_filter,
                    enable_safe_pointers=options.enable_safe_pointers)
    ret.append(pickle_path)
  return ret


class BaseTest(unittest.TestCase):

  def _CheckSrcjarGoldens(self, srcjar_path, name_to_goldens):
    with zipfile.ZipFile(srcjar_path, 'r') as srcjar:
      self.assertEqual(set(srcjar.namelist()), set(name_to_goldens))
      for name in srcjar.namelist():
        self.assertTrue(
            name in name_to_goldens,
            f'Found {name} output, but not present in name_to_goldens map.')
        contents = srcjar.read(name).decode('utf-8')
        self.AssertGoldenTextEquals(contents, name_to_goldens[name])

  def _CheckPlaceholderSrcjarGolden(self, srcjar_path, golden_path):
    expected_contents = [
        'This is the concatenated contents of all files '
        'inside the placeholder srcjar.\n\n'
    ]
    with zipfile.ZipFile(srcjar_path, 'r') as srcjar:
      for name in srcjar.namelist():
        file_contents = srcjar.read(name).decode('utf-8')
        expected_contents += [f'## Contents of {name}:', file_contents, '\n']

    self.AssertGoldenTextEquals('\n'.join(expected_contents), golden_path)

  def _TestGenerateJni(self,
                       input_files,
                       *,
                       srcjar=False,
                       generate_placeholders=False,
                       enable_jni_multiplexing=False,
                       per_file_natives=False,
                       **kwargs):
    is_javap = input_files[0].endswith('.class')
    golden_name = self._testMethodName
    options = CliOptions(is_javap=is_javap, **kwargs)
    name_to_goldens = {}
    if srcjar:
      dir_prefix, file_prefix = _MakePrefixes(options)
      # GEN_JNI ends up in placeholder srcjar instead if passed.
      if not per_file_natives:
        name_to_goldens.update({
            f'{dir_prefix}org/jni_zero/{file_prefix}GEN_JNI.java':
            f'{golden_name}-Placeholder-GEN_JNI.java.golden',
        })
    with tempfile.TemporaryDirectory() as tdir:
      for i in input_files:
        basename_and_folder, ext = os.path.splitext(i)
        basename = os.path.basename(basename_and_folder)
        options.shared_header_files.append(f'{basename}_shared_jni.h')
        options.unshared_header_files.append(f'{basename}_jni.h')
        if srcjar:
          out_ext = '.kt' if ext == '.kt' else '.java'
          name_to_goldens.update({
              f'org/jni_zero/{basename_and_folder}Jni{out_ext}':
              f'{golden_name}-{basename}Jni{out_ext}.golden',
          })

        relative_input_file = os.path.join(_JAVA_SRC_DIR, i)
        if is_javap:
          jar_path = os.path.join(tdir, 'input.jar')
          with zipfile.ZipFile(jar_path, 'w') as z:
            z.write(relative_input_file, i)
          options.jar_file = jar_path
          options.input_files.append(i)
        else:
          options.input_files.append(relative_input_file)

      options.output_dir = tdir
      cmd = options.to_args()
      if not is_javap:
        cmd += ['--allow-private-called-by-natives']

      if srcjar:
        srcjar_path = os.path.join(tdir, 'srcjar.jar')
        cmd += ['--srcjar-path', srcjar_path]
      if generate_placeholders:
        placeholder_srcjar_path = os.path.join(tdir, 'placeholders.srcjar')
        cmd += ['--placeholder-srcjar-path', placeholder_srcjar_path]
      if enable_jni_multiplexing:
        cmd += ['--enable-jni-multiplexing']
      if per_file_natives:
        cmd += ['--per-file-natives']

      logging.info('Running: %s', shlex.join(cmd))
      subprocess.check_call(cmd)
      for o in (options.shared_header_files + options.unshared_header_files):
        output_path = os.path.join(tdir, o)
        with open(output_path, 'r') as f:
          contents = f.read()
          basename = os.path.splitext(o)[0]
          header_golden = f'{golden_name}-{basename}.h.golden'
          self.AssertGoldenTextEquals(contents, header_golden)

      if srcjar:
        self._CheckSrcjarGoldens(srcjar_path, name_to_goldens)
      if generate_placeholders:
        placeholder_srcjar_golden = f'{golden_name}-placeholder.srcjar.golden'
        self._CheckPlaceholderSrcjarGolden(placeholder_srcjar_path,
                                           placeholder_srcjar_golden)

  def _TestGenerateFinal(self,
                         input_files,
                         golden_name=None,
                         src_files_for_asserts_and_stubs=None,
                         priority_java_files=None,
                         bazel_metadata_format=False,
                         inspection_func=None,
                         **kwargs):
    golden_name = golden_name or self._testMethodName
    options = CliOptions(is_final=True, **kwargs)
    dir_prefix, file_prefix = _MakePrefixes(options)
    name_to_goldens = {
        f'{dir_prefix}org/jni_zero/{file_prefix}GEN_JNI.java':
        f'{golden_name}-Final-GEN_JNI.java.golden',
    }
    if options.use_proxy_hash or options.enable_jni_multiplexing:
      name_to_goldens[f'{dir_prefix}J/{file_prefix}N.java'] = (
          f'{golden_name}-Final-N.java.golden')
    header_golden = None
    if options.manual_jni_registration:
      header_golden = f'{golden_name}-Final.h.golden'
    impl_golden = None
    if options.manual_jni_registration or options.enable_jni_multiplexing:
      impl_golden = f'{golden_name}-Final.cc.golden'

    with tempfile.TemporaryDirectory() as tdir:
      native_pickles = _SourcesToPickles(tdir, 'native', input_files, options)
      if src_files_for_asserts_and_stubs:
        java_pickles = _SourcesToPickles(tdir, 'java',
                                         src_files_for_asserts_and_stubs,
                                         options)
      else:
        java_pickles = native_pickles
      priority_pickles = _SourcesToPickles(tdir, 'priority', priority_java_files
                                           or [], options)

      cmd = options.to_args()

      java_sources_file = pathlib.Path(tdir) / 'java_sources.json'
      _WriteMetadataJson(java_sources_file,
                         java_pickles,
                         bazel_format=bazel_metadata_format)
      cmd += ['--java-sources-file', str(java_sources_file)]
      if native_pickles:
        native_sources_file = pathlib.Path(tdir) / 'native_sources.json'
        _WriteMetadataJson(native_sources_file,
                           native_pickles,
                           bazel_format=bazel_metadata_format)
        cmd += ['--native-sources-file', str(native_sources_file)]
      if priority_pickles:
        priority_java_file = pathlib.Path(tdir) / 'java_priority_sources.json'
        _WriteMetadataJson(priority_java_file,
                           priority_pickles,
                           bazel_format=bazel_metadata_format)
        cmd += ['--priority-java-sources-file', str(priority_java_file)]
      if priority_java_files is not None:
        cmd += ['--never-omit-switch-num']

      srcjar_path = os.path.join(tdir, 'srcjar.jar')
      cmd += ['--srcjar-path', srcjar_path]
      if impl_golden:
        impl_path = os.path.join(tdir, 'impl.cc')
        cmd += ['--impl-path', impl_path]
      if header_golden:
        header_path = os.path.join(tdir, 'header.h')
        cmd += ['--header-path', header_path]

      logging.info('Running: %s', shlex.join(cmd))
      subprocess.check_call(cmd)

      self._CheckSrcjarGoldens(srcjar_path, name_to_goldens)

      if impl_golden:
        with open(impl_path, 'r') as f:
          contents = f.read().replace(
              tdir.replace('/', '_').upper(), 'TEMP_DIR')
          self.AssertGoldenTextEquals(contents, impl_golden)

      if header_golden:
        with open(header_path, 'r') as f:
          contents = f.read().replace(
              tdir.replace('/', '_').upper(), 'TEMP_DIR')
          self.AssertGoldenTextEquals(contents, header_golden)
      if inspection_func:
        inspection_func(tdir)

  def _TestParseError(self, error_snippet, input_data):
    with tempfile.TemporaryDirectory() as tdir:
      input_file = os.path.join(tdir, 'MyFile.java')
      pathlib.Path(input_file).write_text(input_data)
      options = CliOptions()
      options.input_files = [input_file]
      options.shared_header_files = [f'{input_file}_shared_jni.h']
      options.unshared_header_files = [f'{input_file}_jni.h']
      options.output_dir = tdir
      cmd = options.to_args()

      logging.info('Running: %s', shlex.join(cmd))
      result = subprocess.run(cmd, capture_output=True, check=False, text=True)
      if 'Traceback' in result.stderr:
        sys.stderr.write(result.stderr)
        result.check_returncode()
      self.assertIn('MyFile.java', result.stderr)
      self.assertIn(error_snippet, result.stderr)
      self.assertEqual(result.returncode, 1)
      return result.stderr

  def _ReadGoldenFile(self, path):
    with _accessed_goldens_lock:
      _accessed_goldens.add(path)
    if not os.path.exists(path):
      return None
    with open(path, 'r') as f:
      return f.read()

  def AssertTextEquals(self, golden_text, generated_text):
    if not self.CompareText(golden_text, generated_text):
      self.fail('Golden text mismatch.')

  def CompareText(self, golden_text, generated_text):

    def FilterText(text):
      return [
          l.strip() for l in text.split('\n')
          if not l.startswith('// Copyright')
      ]

    stripped_golden = FilterText(golden_text)
    stripped_generated = FilterText(generated_text)
    if stripped_golden == stripped_generated:
      return True
    print(self.id())
    for line in difflib.context_diff(stripped_golden, stripped_generated):
      print(line)
    print('\n\nGenerated')
    print('=' * 80)
    print(generated_text)
    print('=' * 80)
    print('Run with:')
    print('REBASELINE=1', sys.argv[0])
    print('to regenerate the data files.')

  def AssertGoldenTextEquals(self, generated_text, golden_file):
    """Compares generated text with the corresponding golden_file

    It will instead compare the generated text with
    script_dir/golden/golden_file."""
    golden_path = os.path.join(_GOLDENS_DIR, golden_file)
    golden_text = self._ReadGoldenFile(golden_path)
    if _REBASELINE:
      if golden_text != generated_text:
        print('Updated', golden_path)
        with open(golden_path, 'w') as f:
          f.write(generated_text)
      return
    # golden_text is None if no file is found. Better to fail than in
    # AssertTextEquals so we can give a clearer message.
    if golden_text is None:
      self.fail('Golden file does not exist: ' + golden_path)
    self.AssertTextEquals(golden_text, generated_text)


@unittest.skipIf(os.name == 'nt', 'Not intended to work on Windows')
class Tests(BaseTest):

  def testGenerics(self):
    self._TestGenerateJni(['SampleGenerics.java'], srcjar=True)

  def testBidirectionalClass(self):
    self._TestGenerateJni(['SampleForTests.java'], srcjar=True)
    self._TestGenerateFinal(['SampleForTests.java'])

  def testKotlin(self):
    self._TestGenerateJni(['SampleForKotlinTests.kt'],
                          srcjar=True,
                          generate_placeholders=True)

  def testKotlinPerFileNatives(self):
    self._TestGenerateJni(['SampleForKotlinTests.kt'],
                          srcjar=True,
                          per_file_natives=True)

  def testFromClassFile(self):
    self._TestGenerateJni(['JavapClass.class'])

  def testOmitLegacyCalledByNativesGenerics(self):
    self._TestGenerateJni(['SampleGenerics.java'],
                          omit_legacy_called_by_natives=True)

  def testOmitLegacyCalledByNativesFromClassFile(self):
    self._TestGenerateJni(['JavapClass.class'],
                          omit_legacy_called_by_natives=True)

  def testJavaUtilList(self):
    self._TestGenerateJni(['List.class'])

  def testUniqueAnnotations(self):
    self._TestGenerateJni(['SampleUniqueAnnotations.java'], srcjar=True)

  def testPerFileNatives(self):
    self._TestGenerateJni(['SampleForAnnotationProcessor.java'],
                          srcjar=True,
                          per_file_natives=True)

  def testEndToEndProxyHashed(self):
    self._TestGenerateJni(['SampleForAnnotationProcessor.java'],
                          srcjar=True,
                          generate_placeholders=True)
    self._TestGenerateFinal(['SampleForAnnotationProcessor.java'],
                            use_proxy_hash=True)

  def testEndToEndManualRegistration(self):
    self._TestGenerateFinal(['SampleForAnnotationProcessor.java'],
                            manual_jni_registration=True)

  def testEndToEndProxyJniWithModules(self):
    self._TestGenerateJni(['SampleModule.java'],
                          srcjar=True,
                          use_proxy_hash=True,
                          module_name='module')
    self._TestGenerateFinal(
        ['SampleForAnnotationProcessor.java', 'SampleModule.java'],
        use_proxy_hash=True,
        manual_jni_registration=True,
        module_name='module')

  def testModulesWithMultiplexing(self):
    self._TestGenerateFinal(
        ['SampleForAnnotationProcessor.java', 'SampleModule.java'],
        enable_jni_multiplexing=True,
        manual_jni_registration=True,
        module_name='module')

  def testStubRegistration(self):
    input_java_files = ['SampleForAnnotationProcessor.java']
    stubs_java_files = input_java_files + [
        'TinySample.java', 'SampleProxyEdgeCases.java'
    ]
    extra_input_java_files = ['TinySample2.java']
    self._TestGenerateFinal(input_java_files + extra_input_java_files,
                            src_files_for_asserts_and_stubs=stubs_java_files,
                            add_stubs_for_missing_native=True,
                            remove_uncalled_methods=True)

  def testPriorityRegistration(self):
    input_java_files = [
        'TinySample2.java', 'TinySample.java', 'SampleProxyEdgeCases.java'
    ]
    # Add an entry not in input_java_files to simulate one that is in native
    # sources but not java source (e.g. contains only @CalledByNative)
    priority_java_files = ['TinySample2.java', 'SampleModule.java']

    hash_holder = []

    def inspection_func(tdir):
      impl_path = os.path.join(tdir, 'impl.cc')
      impl_text = pathlib.Path(impl_path).read_text()
      whole = re.findall(r'HashWhole.*?= (.*?);', impl_text)[0]
      priority = re.findall(r'HashPriority.*?= (.*?);', impl_text)[0]
      hash_holder.append((whole, priority))

    self._TestGenerateFinal(input_java_files,
                            priority_java_files=priority_java_files,
                            inspection_func=inspection_func,
                            enable_jni_multiplexing=True)

    self._TestGenerateFinal(priority_java_files,
                            golden_name='testPriorityRegistrationPart2',
                            priority_java_files=[],
                            inspection_func=inspection_func,
                            enable_jni_multiplexing=True)
    self.assertEqual(hash_holder[0][1], hash_holder[1][0])

  def testFullStubs(self):
    self._TestGenerateFinal([],
                            src_files_for_asserts_and_stubs=['TinySample.java'],
                            add_stubs_for_missing_native=True)

  def testForTestingKeptHash(self):
    input_java_file = 'SampleProxyEdgeCases.java'
    self._TestGenerateJni([input_java_file], srcjar=True)
    self._TestGenerateFinal([input_java_file],
                            use_proxy_hash=True,
                            include_test_only=True)

  def testForTestingRemovedHash(self):
    self._TestGenerateFinal(['SampleProxyEdgeCases.java'],
                            use_proxy_hash=True,
                            include_test_only=False)

  def testForTestingKeptMultiplexing(self):
    input_java_file = 'SampleProxyEdgeCases.java'
    self._TestGenerateJni([input_java_file],
                          enable_jni_multiplexing=True,
                          srcjar=True)
    self._TestGenerateFinal([input_java_file],
                            enable_jni_multiplexing=True,
                            include_test_only=True)

  def testForTestingRemovedMultiplexing(self):
    self._TestGenerateFinal(['SampleProxyEdgeCases.java'],
                            enable_jni_multiplexing=True,
                            include_test_only=False)

  def testPackagePrefixGenerator(self):
    self._TestGenerateJni(['SampleForTests.java'],
                          srcjar=True,
                          package_prefix='this.is.a.package.prefix',
                          generate_placeholders=True)

  def testPackagePrefixWithFilter(self):
    self._TestGenerateJni(['SampleForTests.java'],
                          srcjar=True,
                          package_prefix='this.is.a.package.prefix',
                          package_prefix_filter='org.jni_zero')

  def testPackagePrefixWithSafePointers(self):
    self._TestGenerateJni(['SampleSafePointersKotlin.kt'],
                          srcjar=True,
                          package_prefix='internal',
                          package_prefix_filter='org.jni_zero',
                          enable_safe_pointers=True,
                          generate_placeholders=True)

  def testPackagePrefixWithManualRegistration(self):
    self._TestGenerateFinal(['SampleForAnnotationProcessor.java'],
                            package_prefix='this.is.a.package.prefix',
                            manual_jni_registration=True)

  def testPackagePrefixWithMultiplexing(self):
    self._TestGenerateFinal(['SampleForAnnotationProcessor.java'],
                            package_prefix='this.is.a.package.prefix',
                            enable_jni_multiplexing=True)

  def testPackagePrefixWithManualRegistrationWithMultiplexing(self):
    self._TestGenerateFinal(['SampleForAnnotationProcessor.java'],
                            package_prefix='this.is.a.package.prefix',
                            enable_jni_multiplexing=True,
                            manual_jni_registration=True)

  def testPlaceholdersOverlapping(self):
    self._TestGenerateJni([
        'TinySample.java',
        'extrapackage/ImportsTinySample.java',
    ],
                          srcjar=True,
                          generate_placeholders=True)

  def testMultiplexing(self):
    with tempfile.TemporaryDirectory() as tdir:
      sample_for_tests_pickle = os.path.join(tdir,
                                             'sample_for_tests.jni.pickle')
      self._TestGenerateJni(['SampleForTests.java'],
                            enable_jni_multiplexing=True,
                            weak_called_by_natives=True,
                            jni_pickle=sample_for_tests_pickle)
      self.assertEqual(
          pathlib.Path(sample_for_tests_pickle).read_bytes()[:2],
          bytes([0x80, pickle.HIGHEST_PROTOCOL]))
      sample_for_annotation_processor_pickle = os.path.join(
          tdir, 'sample_for_annotation_processor.jni.pickle')
      self._TestGenerateJni(['SampleForAnnotationProcessor.java'],
                            enable_jni_multiplexing=True,
                            srcjar=True,
                            jni_pickle=sample_for_annotation_processor_pickle)
      for bazel_metadata_format in (False, True):
        with self.subTest(bazel_metadata_format=bazel_metadata_format):
          self._TestGenerateFinal([
              sample_for_annotation_processor_pickle,
              sample_for_tests_pickle,
          ],
                                  bazel_metadata_format=bazel_metadata_format,
                                  enable_jni_multiplexing=True)

  def testGenRegisterNatives(self):
    with tempfile.TemporaryDirectory() as tdir:
      java_file = os.path.join(_JAVA_SRC_DIR, 'SampleForLinker.java')

      javac_cmd = java_home.ToolCmd('javac') + ['-d', tdir, java_file]
      logging.info('Running: %s', shlex.join(javac_cmd))
      subprocess.check_call(javac_cmd)

      jar_path = os.path.join(tdir, 'test.jar')
      class_relative_path = 'org/jni_zero/SampleForLinker.class'
      class_absolute_path = os.path.join(tdir, class_relative_path)
      with zipfile.ZipFile(jar_path, 'w') as z:
        z.write(class_absolute_path, class_relative_path)

      header_path = os.path.join(tdir, 'header.h')
      linker_script_path = os.path.join(tdir, 'linker_script.txt')

      options = CliOptions(is_gen_register_natives=True)
      options.jar_files = [jar_path]
      options.header_path = header_path
      options.linker_script_path = linker_script_path
      options.register_natives_name = 'RegisterNativesForTest'

      cmd = options.to_args()

      logging.info('Running: %s', shlex.join(cmd))
      subprocess.check_call(cmd)

      self.assertTrue(os.path.exists(header_path))
      self.assertTrue(os.path.exists(linker_script_path))

      header_content = pathlib.Path(header_path).read_text().replace(
          tdir.replace('/', '_').upper(), 'TEMP_DIR')
      linker_content = pathlib.Path(linker_script_path).read_text()

      self.AssertGoldenTextEquals(header_content,
                                  'testGenRegisterNatives-Final.h.golden')
      self.AssertGoldenTextEquals(
          linker_content, 'testGenRegisterNatives-LinkerScript.txt.golden')

  def testParseError_noPackage(self):
    data = """
class MyFile {}
"""
    self._TestParseError('Unable to find "package" line', data)

  def testParseError_noClass(self):
    data = """
package foo;
"""
    self._TestParseError('No classes found', data)

  def testParseError_wrongClass(self):
    data = """
package foo;
class YourFile {}
"""
    self._TestParseError('Found class "YourFile" but expected "MyFile"', data)

  def testSharedHeaderOnly_noMethods(self):
    # Verifies that a Java interface with no @NativeMethods/@CalledByNative
    # annotations still generates a valid *_shared_jni.h declaring its jobject
    # subclass (used by C++ headers that specialize ToJniTrait/FromJniTrait for
    # pure Java interfaces like Callback<T>).
    data = """
package foo;
interface MyPureInterface<T> {
  void onEvent(T value);
}
"""
    with tempfile.TemporaryDirectory() as tdir:
      java_path = os.path.join(tdir, "MyPureInterface.java")
      pathlib.Path(java_path).write_text(data)
      options = CliOptions(input_files=[java_path],
                           output_dir=tdir,
                           shared_header_files=["MyPureInterface_shared_jni.h"],
                           unshared_header_files=["MyPureInterface_jni.h"])
      subprocess.check_call(options.to_args())
      shared_content = pathlib.Path(tdir,
                                    "MyPureInterface_shared_jni.h").read_text()
      self.assertIn("class _JMyPureInterface : public _jobject {};",
                    shared_content)
      self.assertIn("using JMyPureInterface = _JMyPureInterface<T>*;",
                    shared_content)

  def testParseError_noInterfaceMethods(self):
    data = """
package foo;
class MyFile {
  @NativeMethods
  interface A {}
}
"""
    self._TestParseError('Found no methods within', data)

  def testParseError_twoInterfaces(self):
    data = """
package foo;
class MyFile {
  @NativeMethods
  interface A {
    void a();
  }
  @NativeMethods
  interface B {
    void b();
  }
}
"""
    self._TestParseError('Multiple @NativeMethod interfaces', data)

  def testParseError_twoNamespaces(self):
    data = """
package foo;
@JNINamespace("one")
@JNINamespace("two")
class MyFile {
  @NativeMethods
  interface A {
    void a();
  }
}
"""
    self._TestParseError('Found multiple @JNINamespace', data)

  def testParseError_jniTypeInGenerics(self):
    data = """
package foo;
class MyFile {
  @CalledByNative
  void foo(List<@JniType("bar") String> arg) {}
}
"""
    self._TestParseError('@JniType not allowed within generics', data)

  def testTypeCatalog(self):
    with tempfile.TemporaryDirectory() as tdir:
      pickle_path = os.path.join(tdir, "define.jni.pickle")
      options_def = CliOptions(
          input_files=[os.path.join(_JAVA_SRC_DIR, "SampleTypeDefine.java")],
          output_dir=tdir,
          shared_header_files=["SampleTypeDefine_shared_jni.h"],
          unshared_header_files=["SampleTypeDefine_jni.h"],
          jni_pickle=pickle_path,
          enable_safe_pointers=True)
      subprocess.check_call(options_def.to_args())
      self.assertTrue(os.path.exists(pickle_path))
      with open(pickle_path, 'rb') as f:
        _, _, parsed_files = pickle.load(f)
      catalog = {}
      for pf in parsed_files:
        catalog.update(pf.type_tokens)
      self.AssertGoldenTextEquals(json.dumps(catalog, indent=2, sort_keys=True),
                                  'testTypeCatalog-catalog.json.golden')

      options_use = CliOptions(
          input_files=[os.path.join(_JAVA_SRC_DIR, "SampleTypeUse.java")],
          output_dir=tdir,
          shared_header_files=["SampleTypeUse_shared_jni.h"],
          unshared_header_files=["SampleTypeUse_jni.h"],
          dep_jni_pickles=[pickle_path],
          enable_safe_pointers=True)
      subprocess.check_call(options_use.to_args())

      header_path = os.path.join(tdir, "SampleTypeUse_jni.h")
      self.assertTrue(os.path.exists(header_path))
      self.AssertGoldenTextEquals(
          pathlib.Path(header_path).read_text(),
          'testTypeCatalog-SampleTypeUse_jni.h.golden')

  def testTypeCatalog_MissingCatalogFails(self):
    with tempfile.TemporaryDirectory() as tdir:
      options_no_catalog = CliOptions(
          input_files=[os.path.join(_JAVA_SRC_DIR, "SampleTypeUse.java")],
          output_dir=tdir,
          shared_header_files=["SampleTypeUse_shared_jni.h"],
          unshared_header_files=["SampleTypeUse_jni.h"],
          enable_safe_pointers=True)
      with self.assertRaises(subprocess.CalledProcessError):
        subprocess.check_call(options_no_catalog.to_args(),
                              stderr=subprocess.DEVNULL)

  def testTypeCatalogAggregation(self):
    with tempfile.TemporaryDirectory() as tdir:
      # Not referenced by SampleTypeUse.java: exercises merging of
      # unrelated dep pickles.
      pickle1_path = _WriteUnusedTypePickle(tdir)
      # Only present in the second pickle, so resolution succeeds only if
      # both pickles merged.
      pickle2_path = os.path.join(tdir, "catalog2.jni.pickle")
      _WriteJniPickle(pickle2_path,
                      [os.path.join(_JAVA_SRC_DIR, "SampleTypeDefine.java")],
                      enable_safe_pointers=True)

      dep_pickles_file = pathlib.Path(tdir) / "dep_pickles.json"
      dep_pickles_file.write_text(json.dumps([pickle1_path, pickle2_path]))

      options_multi = CliOptions(
          input_files=[os.path.join(_JAVA_SRC_DIR, "SampleTypeUse.java")],
          output_dir=tdir,
          shared_header_files=["SampleTypeUse_shared_jni.h"],
          unshared_header_files=["SampleTypeUse_jni.h"],
          dep_jni_pickles_file=str(dep_pickles_file),
          enable_safe_pointers=True)
      subprocess.check_call(options_multi.to_args())

      header_path = os.path.join(tdir, "SampleTypeUse_jni.h")
      self.assertTrue(os.path.exists(header_path))
      self.AssertGoldenTextEquals(
          pathlib.Path(header_path).read_text(),
          'testTypeCatalog-SampleTypeUse_jni.h.golden')

  def testTypeCatalogAggregation_PartialCatalogFails(self):
    with tempfile.TemporaryDirectory() as tdir:
      pickle1_path = _WriteUnusedTypePickle(tdir)
      options_partial = CliOptions(
          input_files=[os.path.join(_JAVA_SRC_DIR, "SampleTypeUse.java")],
          output_dir=tdir,
          shared_header_files=["SampleTypeUse_shared_jni.h"],
          unshared_header_files=["SampleTypeUse_jni.h"],
          dep_jni_pickles=[pickle1_path],
          enable_safe_pointers=True)
      with self.assertRaises(subprocess.CalledProcessError):
        subprocess.check_call(options_partial.to_args(),
                              stderr=subprocess.DEVNULL)

  def testTypeTokensFromCurrentTargetInputs(self):
    # Resolution must succeed for either input ordering via post-parse
    # resolution, without any external --dep-jni-pickle. SampleTypeDefine.java
    # also has no native methods, so this covers _CheckNotEmpty.
    use_file = os.path.join(_JAVA_SRC_DIR, "SampleTypeUse.java")
    define_file = os.path.join(_JAVA_SRC_DIR, "SampleTypeDefine.java")
    for input_files in ([use_file, define_file], [define_file, use_file]):
      with self.subTest(order=[os.path.basename(f) for f in input_files]):
        with tempfile.TemporaryDirectory() as tdir:
          shared_headers = [
              f"{os.path.splitext(os.path.basename(f))[0]}_shared_jni.h"
              for f in input_files
          ]
          unshared_headers = [
              f"{os.path.splitext(os.path.basename(f))[0]}_jni.h"
              for f in input_files
          ]
          options = CliOptions(input_files=input_files,
                               output_dir=tdir,
                               shared_header_files=shared_headers,
                               unshared_header_files=unshared_headers,
                               enable_safe_pointers=True)
          subprocess.check_call(options.to_args())

          header_path = os.path.join(tdir, "SampleTypeUse_jni.h")
          self.AssertGoldenTextEquals(
              pathlib.Path(header_path).read_text(),
              'testTypeCatalog-SampleTypeUse_jni.h.golden')

  def testSafePointersLinkStepNeedsNoCatalog(self):
    # generate-final is never given a type catalog, so its output must not
    # depend on a token's C++ type. A golden makes any such dependence visible.
    self._TestGenerateFinal(['SampleTypeUse.java', 'SampleTypeDefine.java'],
                            enable_safe_pointers=True)

  def testDuplicateSourceAcrossPickles(self):
    with tempfile.TemporaryDirectory() as tdir:
      src = os.path.join(_JAVA_SRC_DIR, 'SampleForAnnotationProcessor.java')
      native_pickle = os.path.join(tdir, 'native.jni.pickle')
      java_pickle = os.path.join(tdir, 'java.jni.pickle')
      _WriteJniPickle(native_pickle, [src])
      _WriteJniPickle(java_pickle, [src])
      self._TestGenerateFinal([native_pickle],
                              golden_name='testEndToEndProxyHashed',
                              src_files_for_asserts_and_stubs=[java_pickle],
                              use_proxy_hash=True)

  def testGenericArityMismatchAcrossPickles(self):
    with tempfile.TemporaryDirectory() as tdir:
      generic_java = pathlib.Path(tdir) / 'Box.java'
      generic_java.write_text('package foo;\n'
                              'public class Box<T> {\n'
                              '  @CalledByNative\n'
                              '  static Box<String> create() { return null; }\n'
                              '}\n')
      # Use a ForTesting method to verify the check runs before test-only
      # natives are stripped (since *_shared_jni.h still emits their types).
      raw_java = pathlib.Path(tdir) / 'RawUser.java'
      raw_java.write_text('package foo;\n'
                          'public class RawUser {\n'
                          '  @NativeMethods\n'
                          '  interface Natives {\n'
                          '    void takeForTesting(Box box);\n'
                          '  }\n'
                          '}\n')
      wildcard_java = pathlib.Path(tdir) / 'WildcardUser.java'
      wildcard_java.write_text('package foo;\n'
                               'public class WildcardUser {\n'
                               '  @NativeMethods\n'
                               '  interface Natives {\n'
                               '    void take(Box<?> box);\n'
                               '  }\n'
                               '}\n')
      generic_pickle = os.path.join(tdir, 'generic.jni.pickle')
      raw_pickle = os.path.join(tdir, 'raw.jni.pickle')
      module_raw_pickle = os.path.join(tdir, 'module_raw.jni.pickle')
      wildcard_pickle = os.path.join(tdir, 'wildcard.jni.pickle')
      _WriteJniPickle(generic_pickle, [str(generic_java)])
      _WriteJniPickle(raw_pickle, [str(raw_java)])
      _WriteJniPickle(module_raw_pickle, [str(raw_java)], module_name='module')
      _WriteJniPickle(wildcard_pickle, [str(wildcard_java)])

      def run_final(pickles):
        sources_file = pathlib.Path(tdir) / 'sources.json'
        _WriteMetadataJson(sources_file, pickles, bazel_format=False)
        cmd = CliOptions(is_final=True).to_args() + [
            '--java-sources-file',
            str(sources_file),
            '--srcjar-path',
            os.path.join(tdir, 'out.srcjar'),
        ]
        return subprocess.run(cmd, capture_output=True, text=True)

      result = run_final([generic_pickle, raw_pickle])
      self.assertEqual(result.returncode, 1, result.stderr)
      self.assertIn('foo.Box', result.stderr)
      self.assertIn('0 type arg(s)', result.stderr)
      self.assertIn('1 type arg(s)', result.stderr)

      # module_name only namespaces GEN_JNI, not C++ mirror types.
      result = run_final([generic_pickle, module_raw_pickle])
      self.assertEqual(result.returncode, 1, result.stderr)
      self.assertIn('foo.Box', result.stderr)

      result = run_final([generic_pickle, wildcard_pickle])
      self.assertEqual(result.returncode, 0, result.stderr)

  def testStaticAndInstanceOverloadMangling(self):
    with tempfile.TemporaryDirectory() as tdir:
      java_file = pathlib.Path(tdir) / 'Overloads.java'
      java_file.write_text(
          'package foo;\n'
          'public class Overloads {\n'
          '  @CalledByNative Overloads dup() { return null; }\n'
          '  @CalledByNative static Overloads dup(Object fd) { return null; }\n'
          '  @CalledByNative void set(boolean flag) {}\n'
          '  @CalledByNative static void set(Object target, boolean flag) {}\n'
          '  @CalledByNative void distinct(int x) {}\n'
          '  @CalledByNative static void distinct(String s) {}\n'
          '}\n')
      options = CliOptions(input_files=[str(java_file)],
                           output_dir=tdir,
                           shared_header_files=['Overloads_shared_jni.h'],
                           unshared_header_files=['Overloads_jni.h'])
      subprocess.check_call(options.to_args())
      header = pathlib.Path(tdir, 'Overloads_jni.h').read_text()

      # Instance dup() and static dup(Object) both take 1 arg after env.
      self.assertIn('Java_Overloads_dup(', header)
      self.assertIn('Java_Overloads_dup__Object(', header)
      # Instance set(boolean) and static set(Object, boolean) both take 2 args.
      self.assertIn('Java_Overloads_set__boolean(', header)
      self.assertIn('Java_Overloads_set__Object__boolean(', header)
      self.assertNotIn('Java_Overloads_set(', header)
      # Instance distinct(int) (2 args) and static distinct(String) (1 arg)
      # have different C++ arities, so neither needs mangling.
      self.assertEqual(header.count('static void Java_Overloads_distinct('), 2)
      self.assertNotIn('Java_Overloads_distinct__', header)

  def testOmitLegacyCalledByNativesModes(self):
    source = ('package foo;\n'
              'import org.jni_zero.CalledByNative;\n'
              'import org.jni_zero.CalledByNativeUnchecked;\n'
              'import org.jni_zero.JNINamespace;\n'
              'import org.jni_zero.JniPtr;\n'
              'import org.jni_zero.JniType;\n'
              'import org.jni_zero.JniTypeToken;\n'
              'import org.jni_zero.JniUniquePtr;\n'
              '@JNINamespace("test_ns::inner")\n'
              'public class Modes {\n'
              '  @JniType("::test_ns::inner::Obj")\n'
              '  interface ObjToken extends JniTypeToken {}\n'
              '  @CalledByNative Modes() {}\n'
              '  @CalledByNativeUnchecked void unchecked() {}\n'
              '  @CalledByNative Modes withFrame(\n'
              '      @JniType("std::string") String a,\n'
              '      @JniType("std::string") String b,\n'
              '      @JniType("std::string") String c) { return null; }\n'
              '  @CalledByNative static void takePtrs(\n'
              '      JniPtr<ObjToken> p, JniUniquePtr<ObjToken> u) {}\n'
              '  @CalledByNative <T> T echo(T x) { return x; }\n'
              '  @CalledByNative <T> T echoForTesting(T x) { return x; }\n'
              '  static class Inner {\n'
              '    @CalledByNative static Inner create() { return null; }\n'
              '  }\n'
              '}\n')
    with tempfile.TemporaryDirectory() as tdir:
      java_file = pathlib.Path(tdir) / 'Modes.java'
      java_file.write_text(source, encoding='utf-8')

      def generate(**kwargs):
        out_dir = tempfile.mkdtemp(dir=tdir)
        options = CliOptions(input_files=[str(java_file)],
                             output_dir=out_dir,
                             shared_header_files=['Modes_shared_jni.h'],
                             unshared_header_files=['Modes_jni.h'],
                             enable_safe_pointers=True,
                             omit_legacy_called_by_natives=True,
                             **kwargs)
        subprocess.check_call(options.to_args())
        return pathlib.Path(out_dir, 'Modes_jni.h').read_text(encoding='utf-8')

      echo_cache = 'CachedMethodId<::JNI::foo::JModes, 1>()'
      echo_test_cache = 'CachedMethodId<::JNI::foo::JModes, 2>()'
      prefixed = generate(package_prefix='pref')
      self.assertNotIn('Java_Modes_', prefixed)
      self.assertNotIn('Java_Inner_', prefixed)
      self.assertNotIn('As<', prefixed)
      self.assertIn('namespace test_ns::inner {\n}', prefixed)
      self.assertIn('using namespace ::test_ns::inner;', prefixed)
      self.assertIn('ScopedJavaLocalFrame _local_frame;', prefixed)
      self.assertIn('_ret = _local_frame.Pop(_ret);', prefixed)
      self.assertIn('ReleaseJavaJniPtr(', prefixed)
      self.assertIn('CreateJavaJniUniquePtr(', prefixed)
      self.assertIn('JniJavaCallContext<false>', prefixed)
      self.assertIn(echo_cache, prefixed)
      self.assertIn(echo_test_cache, prefixed)
      self.assertIn(
          'ScopedJavaLocalRef<::JNI::foo::JModes_Inner>::Adopt(env, _ret2)',
          prefixed)

      muxed = generate(enable_jni_multiplexing=True)
      self.assertNotIn('Java_Modes_', muxed)
      self.assertNotIn('Java_Inner_', muxed)
      self.assertIn('CallStaticMethodMuxed<', muxed)
      self.assertIn('CallInstanceMethodMuxed<', muxed)
      self.assertIn('kCbnIdx_foo_Modes_echo__T', muxed)
      self.assertNotIn(echo_cache, muxed)
      # ForTesting methods stay non-muxed, so generic ones still share a cache.
      self.assertIn(echo_test_cache, muxed)

      weak = generate(enable_jni_multiplexing=True, weak_called_by_natives=True)
      self.assertNotIn('Java_Modes_', weak)
      self.assertNotIn('Java_Inner_', weak)
      self.assertIn('::JniWeak_foo_Modes_unchecked(env, this_obj->obj())', weak)
      self.assertNotIn(echo_cache, weak)
      self.assertIn(echo_test_cache, weak)

      # Without @JNINamespace, no empty namespace or using-directive is emitted.
      java_file.write_text(source.replace('@JNINamespace("test_ns::inner")\n',
                                          ''),
                           encoding='utf-8')
      no_ns = generate()
      self.assertNotIn('namespace {\n}', no_ns)
      self.assertNotIn('namespace  {', no_ns)
      self.assertNotIn('using namespace ::', no_ns)

      # Natives-only files still declare @JNINamespace for DEFINE_JNI_FOR_*().
      java_file.write_text(
          'package foo;\n'
          'import org.jni_zero.JNINamespace;\n'
          'import org.jni_zero.NativeMethods;\n'
          '@JNINamespace("test_ns::inner")\n'
          'public class Modes {\n'
          '  @NativeMethods\n'
          '  interface Natives {\n'
          '    void ping();\n'
          '  }\n'
          '}\n',
          encoding='utf-8')
      natives_only = generate()
      self.assertIn('namespace test_ns::inner {\n}', natives_only)
      self.assertIn('using namespace test_ns::inner;', natives_only)
      self.assertNotIn('namespace jni_zero_internal', natives_only)

      # from-jar omits both JNI_<Class> and an explicit --namespace.
      jar_path = os.path.join(tdir, 'input.jar')
      with zipfile.ZipFile(jar_path, 'w') as z:
        z.write(os.path.join(_JAVA_SRC_DIR, 'JavapClass.class'),
                'JavapClass.class')
      jar_out = tempfile.mkdtemp(dir=tdir)
      jar_opts = CliOptions(is_javap=True,
                            jar_file=jar_path,
                            input_files=['JavapClass.class'],
                            output_dir=jar_out,
                            shared_header_files=['JavapClass_shared_jni.h'],
                            unshared_header_files=['JavapClass_jni.h'],
                            omit_legacy_called_by_natives=True)
      subprocess.check_call(jar_opts.to_args() +
                            ['--unchecked-exceptions', '--namespace=custom_ns'])
      jar_header = pathlib.Path(jar_out,
                                'JavapClass_jni.h').read_text(encoding='utf-8')
      self.assertNotIn('Java_JavapClass_', jar_header)
      self.assertNotIn('JNI_JavapClass', jar_header)
      self.assertNotIn('custom_ns', jar_header)
      self.assertIn('JniJavaCallContext<false>', jar_header)

  def testSubcommandHelp(self):
    jni_zero_py = os.path.join(_SCRIPT_DIR, os.pardir, 'jni_zero.py')
    for subcommand in ('from-source', 'from-jar', 'generate-final',
                       'gen-register-natives'):
      with self.subTest(subcommand=subcommand):
        result = subprocess.run(
            [sys.executable, jni_zero_py, subcommand, '--help'],
            capture_output=True,
            text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('usage:', result.stdout)


def _IterTests(suite):
  for item in suite:
    if isinstance(item, unittest.TestSuite):
      yield from _IterTests(item)
    else:
      yield item


def _RunOneTest(test, verbose):
  result = unittest.TestResult()
  test(result)
  if verbose:
    if result.errors:
      status = 'ERROR'
    elif result.failures:
      status = 'FAIL'
    elif result.skipped:
      status = 'skipped'
    else:
      status = 'ok'
    print(f'{test.id()} ... {status}')
  return result


def _ReportResults(results, elapsed_seconds):
  merged = unittest.TestResult()
  for result in results:
    merged.testsRun += result.testsRun
    merged.failures.extend(result.failures)
    merged.errors.extend(result.errors)
    merged.skipped.extend(result.skipped)
    merged.expectedFailures.extend(result.expectedFailures)
    merged.unexpectedSuccesses.extend(result.unexpectedSuccesses)

  for label, entries in (('FAIL', merged.failures), ('ERROR', merged.errors)):
    for test, formatted_traceback in entries:
      print('=' * 70)
      print(f'{label}: {test}')
      print('-' * 70)
      print(formatted_traceback)

  plural = '' if merged.testsRun == 1 else 's'
  print(f'Ran {merged.testsRun} test{plural} in {elapsed_seconds:.3f}s\n')
  if merged.wasSuccessful():
    print('OK')
  else:
    print(f'FAILED (failures={len(merged.failures)}, '
          f'errors={len(merged.errors)})')
  return merged


class ConcurrentTestRunner:
  """Runs tests concurrently on a thread pool."""

  def __init__(self, verbosity=1, **_kwargs):
    self._verbose = verbosity > 1

  def run(self, suite):
    tests = list(_IterTests(suite))
    start_seconds = time.perf_counter()
    with concurrent.futures.ThreadPoolExecutor() as executor:
      results = list(
          executor.map(functools.partial(_RunOneTest, verbose=self._verbose),
                       tests))
    return _ReportResults(results, time.perf_counter() - start_seconds)


def main():
  try:
    unittest.main(testRunner=ConcurrentTestRunner)
  finally:
    if _REBASELINE and not any(not x.startswith('-') for x in sys.argv[1:]):
      for path in glob.glob(os.path.join(_GOLDENS_DIR, '*.golden')):
        if path not in _accessed_goldens:
          print('Removing obsolete golden:', path)
          os.unlink(path)


if __name__ == '__main__':
  main()
