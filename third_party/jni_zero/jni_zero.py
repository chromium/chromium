#!/usr/bin/env python3
# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""A bindings generator for JNI on Android."""

import argparse
import os
import posixpath
import shutil
import sys

import common
import gen_register_natives
import jni_generator
import jni_registration_generator

# jni_zero.py requires Python 3.8+.
_MIN_PYTHON_MINOR = 8

_THIS_DIR = posixpath.abspath(posixpath.dirname(__file__))
_ROOT_DIR = posixpath.dirname(posixpath.dirname(_THIS_DIR))


def _add_io_args(parser, *, is_final=False, is_javap=False):
  inputs = parser.add_argument_group(title='Inputs')
  outputs = parser.add_argument_group(title='Outputs')
  if is_final:
    inputs.add_argument(
        '--java-sources-file',
        required=True,
        help='JSON file listing .jni.pickle files produced by from-source, '
        'taken from Java dependency tree.')
    inputs.add_argument(
        '--priority-java-sources-file',
        help='Same format as java-sources-file, only used by multiplexing to '
        'pick certain methods to be the first N numbers in the switch table.')
    inputs.add_argument(
        '--never-omit-switch-num',
        action='store_true',
        help='Only used by multiplexing. Whether to disable optimization of '
        'omitting switch_num for unique signatures.')
    inputs.add_argument(
        '--native-sources-file',
        help='Same format as java-sources-file, taken from Native dependency '
        'tree.')
  else:
    if is_javap:
      inputs.add_argument(
          '--jar-file',
          help='Extract the list of input files from a specified jar file. '
          'Uses javap to extract the methods from a pre-compiled class.')

      help_text = 'Paths within the .jar'
    else:
      inputs.add_argument(
          '--dep-jni-pickle',
          action='append',
          dest='dep_jni_pickles',
          help='Path to .jni.pickle files from dependencies (for resolving '
          '@JniType tokens).')
      inputs.add_argument(
          '--dep-jni-pickles-file',
          help='JSON file containing a list of paths to .jni.pickle files from '
          'dependencies.')
      help_text = 'Paths to .java or .kt files to parse.'
    inputs.add_argument('--input-file',
                        action='append',
                        required=True,
                        dest='input_files',
                        help=help_text)
    outputs.add_argument(
        '--shared-header-name',
        action='append',
        required=is_javap,
        dest='shared_header_names',
        help='Output filenames of shared headers within output directory.')
    outputs.add_argument(
        '--unshared-header-name',
        action='append',
        required=is_javap,
        dest='unshared_header_names',
        help='Output filenames of unshared headers within output directory.')
    outputs.add_argument('--output-dir',
                         required=is_javap,
                         help='Output directory. '
                         'Existing .h files in this directory will be assumed '
                         'stale and removed.')
    outputs.add_argument('--placeholder-srcjar-path',
                         help='Path to output srcjar with placeholders for '
                         'all referenced classes in |input_files|')
    if not is_javap:
      outputs.add_argument('--resolved-types-path',
                           help='Path to output list of resolved types '
                           '(for use by the annotation processor)')
      outputs.add_argument('--jni-pickle',
                           help='Path to write the parsed form of input files '
                           'to (for use by generate-final and downstream '
                           'from-source actions).')

  outputs.add_argument('--header-path', help='Path to output header file.')

  if is_javap:
    inputs.add_argument('--javap', help='The path to javap command.')
  else:
    outputs.add_argument(
        '--srcjar-path',
        help='Path to output srcjar for GEN_JNI.java (and J/N.java if proxy'
        ' hash is enabled).')
  if is_final:
    outputs.add_argument('--impl-path',
                         help='Path to output C++ implementation file.')


def _add_codegen_args(parser, *, is_final=False, is_javap=False):
  group = parser.add_argument_group(title='Codegen Options')
  # argparse raises ValueError when formatting help for an empty group, and
  # from-jar adds no mode flags.
  mode_group = None if is_javap else parser.add_mutually_exclusive_group()
  group.add_argument(
      '--module-name',
      default='',
      help='Only look at natives annotated with a specific module name.')
  default_path_prefix = os.path.relpath(_THIS_DIR, _ROOT_DIR) + '/'
  group.add_argument('--include-path-prefix',
                     help='Value for #include "${PREFIX}jni_zero.h" '
                     f'(default={default_path_prefix})',
                     default=default_path_prefix)
  group.add_argument('--extra-include',
                     action='append',
                     dest='extra_includes',
                     help='Header file to #include in the generated header.')
  if is_final:
    group.add_argument(
        '--add-stubs-for-missing-native',
        action='store_true',
        help='Adds stub methods for any --java-sources-file which are missing '
        'from --native-sources-files. If not passed, we will assert that none '
        'of these exist.')
    group.add_argument(
        '--remove-uncalled-methods',
        action='store_true',
        help='Removes --native-sources-files which are not in '
        '--java-sources-file. If not passed, we will assert that none of these '
        'exist.')
    group.add_argument(
        '--namespace',
        help='Native namespace to wrap the registration functions into.')
    group.add_argument('--manual-jni-registration',
                       action='store_true',
                       help='Generate a call to RegisterNatives()')
    group.add_argument('--register-natives-name',
                       default='RegisterNatives',
                       help='Name of the main RegisterNatives function.')
    group.add_argument('--include-test-only',
                       action='store_true',
                       help='Whether to maintain ForTesting JNI methods.')
  elif not is_javap:
    group.add_argument(
        '--split-name',
        help='Split name that the Java classes should be loaded from.')
    group.add_argument('--allow-private-called-by-natives',
                       action='store_true',
                       help='Whether to allow private @CalledByNative symbols.')
    mode_group.add_argument(
        '--per-file-natives',
        action='store_true',
        help='Generate .srcjar and .h such that a final generate-final '
        'step is not necessary')
    group.add_argument(
        '--weak-called-by-natives',
        action='store_true',
        help='When using --enable-jni-multiplexing, emit weak definitions for '
        '@CalledByNative methods, so that they will function even if no '
        'generate_final_jni() exists.')
    group.add_argument(
        '--enable-safe-pointers',
        action='store_true',
        help='Enables parsing and generation of safe JNI pointers.')

  if is_javap:
    group.add_argument('--unchecked-exceptions',
                       action='store_true',
                       help='Do not check that no exceptions were thrown.')
  else:
    mode_group.add_argument(
        '--use-proxy-hash',
        action='store_true',
        help='Enables hashing of the native declaration for methods in '
        'a @NativeMethods interface')
    mode_group.add_argument(
        '--enable-jni-multiplexing',
        action='store_true',
        help='Enables JNI multiplexing for Java native methods')
    group.add_argument(
        '--package-prefix',
        help='Adds a prefix to the classes fully qualified-name. Effectively '
        'changing a class name from foo.bar -> prefix.foo.bar')
    group.add_argument(
        '--package-prefix-filter',
        help=
        ': separated list of java packages to apply the --package-prefix to.')

  if not is_final:
    if is_javap:
      instead_msg = ('instead of the javap class name. Ignored when '
                     '--omit-legacy-called-by-natives is set.')
    else:
      instead_msg = 'when there is no @JNINamespace set'

    group.add_argument('--namespace',
                       help='Uses as a namespace in the generated header ' +
                       instead_msg)
    group.add_argument(
        '--omit-legacy-called-by-natives',
        action='store_true',
        help='Do not emit legacy Java_<Class>_<method>() free functions; emit '
        'call bodies directly in _CalledByNatives / _CalledByNativesStatics.')


def _maybe_relaunch_with_newer_python():
  # If "python3" is < python3.8, but a newer version is available, then use
  # that.
  py_version = sys.version_info
  if py_version < (3, _MIN_PYTHON_MINOR):
    if os.environ.get('JNI_ZERO_RELAUNCHED'):
      sys.stderr.write('JNI_ZERO_RELAUNCHED failure.\n')
      sys.exit(1)
    for i in range(_MIN_PYTHON_MINOR, 30):
      name = f'python3.{i}'
      if shutil.which(name):
        cmd = [name] + sys.argv
        env = os.environ.copy()
        env['JNI_ZERO_RELAUNCHED'] = '1'
        os.execvpe(cmd[0], cmd, env)
    sys.stderr.write(
        f'jni_zero requires Python 3.{_MIN_PYTHON_MINOR} or greater.\n')
    sys.exit(1)


def _add_args(parser, *, is_final=False, is_javap=False):
  _add_io_args(parser, is_final=is_final, is_javap=is_javap)
  _add_codegen_args(parser, is_final=is_final, is_javap=is_javap)


def _add_gen_register_natives_args(parser):
  inputs = parser.add_argument_group(title='Inputs')
  outputs = parser.add_argument_group(title='Outputs')

  inputs.add_argument('--javap', help='The path to javap command.')
  inputs.add_argument(
      '--class-blocklist',
      help='A comma-separated list of globs matching class names to exclude. '
      'If specified, matching classes will be ignored.')
  inputs.add_argument('jar_files',
                      nargs='+',
                      help='Path to .jar files to scan for native methods.')

  outputs.add_argument('--header-path',
                       required=True,
                       help='Path to output header file.')

  outputs.add_argument('--linker-script-path',
                       help='Path to output linker version script.')

  group = parser.add_argument_group(title='Codegen Options')
  group.add_argument('--namespace',
                     help='Uses as a namespace in the generated header.')

  group.add_argument('--register-natives-name',
                     default='RegisterNatives',
                     help='Name of the main RegisterNatives function.')

  default_path_prefix = os.path.relpath(_THIS_DIR, _ROOT_DIR) + '/'
  group.add_argument('--include-path-prefix',
                     help='Value for #include "${PREFIX}jni_zero.h" '
                     f'(default={default_path_prefix})',
                     default=default_path_prefix)
  group.add_argument('--extra-include',
                     action='append',
                     dest='extra_includes',
                     help='Header file to #include in the generated header.')


def main():
  parser = argparse.ArgumentParser(description=__doc__)
  subparsers = parser.add_subparsers(required=True)

  subp = subparsers.add_parser(
      'from-source', help='Generates files for a set of .java sources.')
  _add_args(subp)
  subp.set_defaults(func=jni_generator.GenerateFromSource)

  subp = subparsers.add_parser(
      'from-jar', help='Generates files from a .jar of .class files.')
  _add_args(subp, is_javap=True)
  subp.set_defaults(func=jni_generator.GenerateFromJar)

  subp = subparsers.add_parser(
      'generate-final',
      help='Generates files that require knowledge of all intermediates.')
  _add_args(subp, is_final=True)
  subp.set_defaults(func=jni_registration_generator.main)

  subp = subparsers.add_parser(
      'gen-register-natives',
      help='Generates RegisterNatives header from a list of .jar files.')
  _add_gen_register_natives_args(subp)
  subp.set_defaults(func=gen_register_natives.GenerateRegisterNativesFromJars)

  # Default to showing full help text when no args are passed.
  if len(sys.argv) == 1:
    parser.print_help()
  elif len(sys.argv) == 2 and sys.argv[1] in subparsers.choices:
    parser.parse_args(sys.argv[1:] + ['-h'])
  else:
    args = parser.parse_args()

    bool_arg = lambda name: getattr(args, name, False)
    jni_mode = common.JniMode(is_hashing=bool_arg('use_proxy_hash'),
                              is_muxing=bool_arg('enable_jni_multiplexing'),
                              is_per_file=bool_arg('per_file_natives'))
    args.func(parser, args, jni_mode)


if __name__ == '__main__':
  _maybe_relaunch_with_newer_python()
  main()
