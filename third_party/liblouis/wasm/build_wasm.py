#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Builds standalone WebAssembly binary and table archive for Liblouis.

Uses Chromium's in-tree Clang with target wasm32-unknown-unknown and wasm-ld.
"""

import argparse
import json
import os
import re
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import expand_m4  # pylint: disable=wrong-import-position


def get_default_tools(src_root):
  llvm_bin = os.path.join(
      src_root, 'third_party', 'llvm-build', 'Release+Asserts', 'bin'
  )
  ext = '.exe' if sys.platform == 'win32' else ''
  clang = os.path.join(llvm_bin, f'clang{ext}')
  wasm_ld = os.path.join(llvm_bin, f'wasm-ld{ext}')
  return clang, wasm_ld


def read_upstream_version(configure_ac):
  """Returns the version that upstream's configure.ac declares in AC_INIT."""
  with open(configure_ac, encoding='utf-8') as f:
    match = re.search(r'AC_INIT\(\[[^\]]*\],\s*\[([^\]]+)\]', f.read())
  if not match:
    sys.exit(f'Error: Could not find the version in {configure_ac}')
  return match.group(1)


def generate_headers(liblouis_h_in, configure_ac, out_dir):
  """Generates the headers that upstream's configure step produces.

  liblouis.h is generated from upstream's liblouis.h.in, and config.h defines
  only what the sources need, so both stay in sync with src/ on every roll.
  """
  with open(liblouis_h_in, encoding='utf-8') as f:
    header = f.read()
  # widechar must match the 16-bit JavaScript strings in liblouis_wrapper.js.
  header = header.replace('@WIDECHAR_TYPE@', 'unsigned short int')
  unhandled = sorted(set(re.findall(r'@[A-Z][A-Z0-9_]*@', header)))
  if unhandled:
    sys.exit(
        f'Error: Unhandled substitutions in {liblouis_h_in}: '
        f'{", ".join(unhandled)}'
    )

  os.makedirs(out_dir, exist_ok=True)
  with open(os.path.join(out_dir, 'liblouis.h'), 'w', encoding='utf-8') as f:
    f.write(header)
  with open(os.path.join(out_dir, 'config.h'), 'w', encoding='utf-8') as f:
    f.write('#define TABLESDIR ""\n')
    f.write(
        f'#define PACKAGE_VERSION "{read_upstream_version(configure_ac)}"\n'
    )


# Matches an include statement in a braille table file.
INCLUDE_RE = re.compile(rb'^[ \t]*include[ \t]+([^#\s]+)', re.MULTILINE)


def find_table(tables_dir, name):
  """Returns the path of table name in tables_dir, or None.

  Upstream generates some tables at build time from a <table>.in template with
  `m4 -G`; for those, this returns the template.
  """
  path = os.path.join(tables_dir, name)
  template = path + '.in'
  if os.path.isfile(path) and os.path.isfile(template):
    sys.exit(f'Error: Both {path} and {template} exist')
  if os.path.isfile(path):
    return path
  if os.path.isfile(template):
    return template
  return None


def pack_tables(tables_json, tables_dir, extra_files, out_file):
  """Packs the braille tables that ChromeVox can load into out_file.

  ChromeVox only loads the tables listed in tables.json, together with
  extra_files. Those and the tables they include, transitively, are packed;
  the other upstream tables are left out. Tables generated from a .in template
  are packed under the name without .in, expanded by expand_m4.

  Returns the paths of the packed files.
  """
  with open(tables_json, encoding='utf-8') as f:
    roots = [
        name.strip()
        for table in json.load(f)
        for name in table['fileNames'].split(',')
    ]

  extra_paths = dict(extra_files)
  tables = {}
  pending = [(name, tables_json) for name in list(extra_paths) + roots]
  while pending:
    name, included_by = pending.pop()
    if name in tables:
      continue
    path = extra_paths.get(name) or find_table(tables_dir, name)
    if not path or not os.path.isfile(path):
      sys.exit(f'Error: Braille table {name} not found (from {included_by})')
    with open(path, 'rb') as f:
      data = f.read()
    if path.endswith('.in'):
      try:
        data = expand_m4.expand_bytes(data)
      except expand_m4.M4Error as e:
        sys.exit(f'Error: Could not expand {path}: {e}')
    tables[name] = (path, data)
    pending.extend((include.decode('utf-8'), path)
                   for include in INCLUDE_RE.findall(data))

  os.makedirs(os.path.dirname(os.path.abspath(out_file)), exist_ok=True)
  with open(out_file, 'wb') as out:
    out.write(b'LOUS')
    out.write(struct.pack('<I', len(tables)))
    for name in sorted(tables):
      name_bytes = name.encode('utf-8') + b'\0'
      data = tables[name][1]
      out.write(struct.pack('<H', len(name_bytes)))
      out.write(name_bytes)
      out.write(struct.pack('<I', len(data)))
      out.write(data)

  return [tables[name][0] for name in sorted(tables)]


def main():
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument(
      '--output-dir',
      required=True,
      help='Directory to output liblouis_wasm.wasm and liblouis_wasm.data',
  )
  parser.add_argument('--clang-path', help='Path to in-tree clang binary')
  parser.add_argument('--wasm-ld-path', help='Path to in-tree wasm-ld binary')
  parser.add_argument(
      '--depfile', help='Path to write depfile for Ninja build tracking'
  )
  args = parser.parse_args()

  wasm_dir = os.path.dirname(os.path.abspath(__file__))
  liblouis_dir = os.path.dirname(wasm_dir)
  src_root = os.path.abspath(os.path.join(liblouis_dir, '..', '..'))

  clang = args.clang_path
  wasm_ld = args.wasm_ld_path
  if not clang or not wasm_ld:
    default_clang, default_wasm_ld = get_default_tools(src_root)
    if not clang:
      clang = default_clang
    if not wasm_ld:
      wasm_ld = default_wasm_ld

  if not os.path.isfile(clang) or not os.path.isfile(wasm_ld):
    sys.exit(f'Error: Could not locate in-tree clang ({clang}) or wasm-ld ({wasm_ld})')

  c_src_dir = os.path.join(liblouis_dir, 'src', 'liblouis')
  liblouis_h_in = os.path.join(c_src_dir, 'liblouis.h.in')
  configure_ac = os.path.join(liblouis_dir, 'src', 'configure.ac')
  include_dir = os.path.join(wasm_dir, 'include')
  tables_dir = os.path.join(liblouis_dir, 'src', 'tables')
  cvox_common = os.path.join(liblouis_dir, 'cvox-common.cti')
  tables_json = os.path.join(liblouis_dir, 'tables.json')

  c_files = [
      os.path.join(c_src_dir, 'commonTranslationFunctions.c'),
      os.path.join(c_src_dir, 'compileTranslationTable.c'),
      os.path.join(c_src_dir, 'logging.c'),
      os.path.join(c_src_dir, 'lou_backTranslateString.c'),
      os.path.join(c_src_dir, 'lou_translateString.c'),
      os.path.join(c_src_dir, 'pattern.c'),
      os.path.join(c_src_dir, 'utils.c'),
      os.path.join(wasm_dir, 'shim.c'),
  ]

  os.makedirs(args.output_dir, exist_ok=True)
  out_wasm = os.path.join(args.output_dir, 'liblouis_wasm.wasm')
  out_data = os.path.join(args.output_dir, 'liblouis_wasm.data')

  with tempfile.TemporaryDirectory() as tmp_dir:
    generated_dir = os.path.join(tmp_dir, 'include')
    generate_headers(liblouis_h_in, configure_ac, generated_dir)

    compile_flags = [
        '--target=wasm32-unknown-unknown',
        '-nostdlib',
        '-fno-builtin',
        '-O2',
        '-DHAVE_CONFIG_H',
        f'-isystem{include_dir}',
        f'-I{wasm_dir}',
        f'-I{generated_dir}',
        f'-I{c_src_dir}',
        '-DSIZEOF_INT=4',
        '-DSIZEOF_VOID_P=4',
    ]

    obj_files = []
    for c_file in c_files:
      obj = os.path.join(tmp_dir, os.path.basename(c_file) + '.o')
      cmd = [clang] + compile_flags + ['-c', c_file, '-o', obj]
      subprocess.run(cmd, check=True)
      obj_files.append(obj)

    link_flags = [
        '--no-entry',
        '--error-limit=0',
        '-z',
        'stack-size=8388608',
        '--initial-memory=33554432',
        '--export=malloc',
        '--export=free',
        '--export=load_tables_archive',
        '--export=lou_translate',
        '--export=lou_backTranslateString',
        '--export=lou_checkTable',
        '--export=lou_free',
        '-O2',
        '-o',
        out_wasm,
    ]
    subprocess.run([wasm_ld] + link_flags + obj_files, check=True)

  # Pack braille tables archive
  table_paths = pack_tables(
      tables_json, tables_dir, [('cvox-common.cti', cvox_common)], out_data
  )

  if args.depfile:
    sys.path.insert(0, os.path.join(src_root, 'build'))
    import action_helpers

    cwd = os.getcwd()
    all_inputs = c_files + [liblouis_h_in, configure_ac] + table_paths
    rel_inputs = [os.path.relpath(p, cwd) for p in all_inputs]
    action_helpers.write_depfile(
        args.depfile, os.path.relpath(out_data, cwd), rel_inputs
    )


if __name__ == '__main__':
  main()
