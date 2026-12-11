#!/usr/bin/env python3
# Copyright 2025 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import glob
import os
import shutil
import subprocess
import sys
import tempfile

_SCRIPT_DIR = os.path.dirname(__file__)
_PARSER_SCRIPT = os.path.join(
  _SCRIPT_DIR, '../public/tools/mojom/mojom_parser.py'
)
_GENERATOR_SCRIPT = os.path.join(
  _SCRIPT_DIR, '../public/tools/bindings/mojom_bindings_generator.py'
)


def generate_for_corpus(corpus_dir, generators, output_dir, import_dir=None):
  with tempfile.TemporaryDirectory() as tmp_dir:
    tmp_modules_dir = os.path.join(tmp_dir, 'modules')
    tmp_bytecode_dir = os.path.join(tmp_dir, 'bytecode')
    tmp_bindings_dir = os.path.join(tmp_dir, 'bindings')
    os.mkdir(tmp_modules_dir)
    os.mkdir(tmp_bytecode_dir)
    os.mkdir(tmp_bindings_dir)

    mojom_files = sorted(glob.glob(os.path.join(corpus_dir, '*.test-mojom')))
    parser_args = [
      'python3',
      _PARSER_SCRIPT,
      '--input-root',
      corpus_dir,
    ]
    all_mojom_files = list(mojom_files)
    if import_dir:
      parser_args += ['--input-root', import_dir]
      all_mojom_files += sorted(
        glob.glob(os.path.join(import_dir, '*.test-mojom'))
      )
    subprocess.run(
      [
        *parser_args,
        '--add-module-metadata',
        'webui_module_path="golden://test"',
        '--output-root',
        tmp_modules_dir,
        '--mojoms',
        *all_mojom_files,
      ],
      check=True,
    )
    subprocess.run(
      ['python3', _GENERATOR_SCRIPT, '-o', tmp_bytecode_dir, 'precompile'],
      check=True,
    )

    for generator in generators:
      language_flags = []
      # Some flags require re-running the generator with extra flags. This list
      # contains lists of flags that are passed onto each run.
      # It is initialized with an empty flag instance for the default run.
      runs_with_flags = [[]]

      lang_tmp_output = f'{tmp_bindings_dir}/{generator}'
      lang_output = f'{output_dir}/{generator}'

      if generator == 'java':
        language_flags += [
          '--java_output_directory=' + lang_tmp_output,
          '--java_generate_jni',
        ]
      elif generator == 'fuzzilli':
        # Assume that the primary interface is always named "Primary"
        language_flags += ['--fuzzilli_primary_interface_name=Primary']
      elif generator in ('c++', 'mojolpm'):
        # Generates the shared C++ / MojoLPM proto files.
        runs_with_flags += [['--generate_non_variant_code']]

      # Paths to module files relative to the bindings output directory.
      mojom_modules = [
        os.path.join('../../modules', os.path.basename(mojom_file))
        for mojom_file in mojom_files
      ]

      for run_flags in runs_with_flags:
        subprocess.run(
          [
            'python3',
            _GENERATOR_SCRIPT,
            '-o',
            lang_tmp_output,
            'generate',
            '--bytecode_path',
            tmp_bytecode_dir,
            '--generators',
            generator,
            # typemap is hardcoded for now.
            '--typemap',
            f'{corpus_dir}/typemap.json',
            *language_flags,
            *mojom_modules,
            *run_flags,
          ],
          check=True,
        )
      # Append '.golden' file extension to avoid presubmit checks.
      for root, dirs, files in os.walk(lang_tmp_output):
        for file in files:
          path = root + '/'.join(dirs) + '/' + file
          os.rename(path, path + '.golden')
      shutil.copytree(lang_tmp_output, lang_output, dirs_exist_ok=True)


class TrailingWhitespaceError(Exception):
  """Raised when generated golden files contain trailing whitespace."""


def find_trailing_whitespace(directory):
  violations = []
  for root, dirs, files in os.walk(directory):
    dirs.sort()
    for filename in sorted(files):
      path = os.path.join(root, filename)
      rel_path = os.path.relpath(path, directory).replace(os.sep, '/')
      with open(path, encoding='utf-8') as f:
        for line_num, line in enumerate(f, start=1):
          if line.rstrip('\r\n') != line.rstrip():
            violations.append((rel_path, line_num))
  return violations


def generate_bindings(input_dir, output_dir):
  if not os.path.isdir(output_dir):
    raise NotADirectoryError(f'Output directory "{output_dir}" must exist')

  with tempfile.TemporaryDirectory() as staging_dir:
    standard_generators = ['typescript', 'c++', 'java']
    generate_for_corpus(input_dir, standard_generators, staging_dir)

    cpp_corpus = os.path.join(input_dir, 'c++')
    generate_for_corpus(cpp_corpus, ['c++'], staging_dir, import_dir=input_dir)

    fuzzilli_corpus = os.path.join(input_dir, 'fuzzilli')
    generate_for_corpus(fuzzilli_corpus, ['fuzzilli'], staging_dir)

    jni_corpus = os.path.join(input_dir, 'jni')
    generate_for_corpus(jni_corpus, ['jni'], staging_dir)

    mojolpm_corpus = os.path.join(input_dir, 'mojolpm')
    generate_for_corpus(
      mojolpm_corpus, ['mojolpm'], staging_dir, import_dir=input_dir
    )

    violations = find_trailing_whitespace(staging_dir)
    if violations:
      details = '\n'.join(f'  {path}:{line}' for path, line in violations)
      raise TrailingWhitespaceError(
        'Generated golden files contain trailing whitespace:\n' + details
      )

    shutil.copytree(staging_dir, output_dir, dirs_exist_ok=True)


def main():
  parser = argparse.ArgumentParser(
    description='Generate mojo binding golden files.'
  )
  parser.add_argument(
    '--input-dir',
    default=os.path.join(_SCRIPT_DIR, 'corpus'),
    dest='input_dir',
    help='directory containing input .mojom files',
  )
  parser.add_argument(
    '--output-dir',
    default=os.path.join(_SCRIPT_DIR, 'generated/'),
    dest='output_dir',
    help='empty directory in which to write generated bindings',
  )
  args = parser.parse_args(sys.argv[1:])

  try:
    generate_bindings(args.input_dir, args.output_dir)
  except TrailingWhitespaceError as e:
    print(e, file=sys.stderr)
    sys.exit(1)


if __name__ == "__main__":
  main()
