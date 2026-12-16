# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import collections
import json
import os
import re
import shlex
import sys
import io
import subprocess

_CWD = os.getcwd()
_HERE_DIR = os.path.dirname(__file__)
_SRC_DIR = os.path.normpath(os.path.join(_HERE_DIR, '..', '..'))

sys.path.append(os.path.join(_SRC_DIR, 'third_party', 'typescript'))
import typescript

from path_utils import isInAshFolder, getTargetPath
from validate_tsconfig import (
  validateTsconfigJson,
  validateJavaScriptAllowed,
  validateRootDir,
  isUnsupportedJsTarget,
  isMappingAllowed,
  validateDefinitionDeps,
)


def _write_tsconfig_json(gen_dir, tsconfig, tsconfig_file):
  if not os.path.exists(gen_dir):
    os.makedirs(gen_dir)

  with open(
    os.path.join(gen_dir, tsconfig_file), 'w', encoding='utf-8', newline='\n'
  ) as generated_tsconfig:
    json.dump(tsconfig, generated_tsconfig, indent=2)
  return


# Normalize `input_path` from being relative to _CWD, to being relative to
# _SRC_DIR.
def _relative_to_src(input_path):
  return os.path.relpath(
    os.path.normpath(os.path.join(_CWD, input_path)), _SRC_DIR
  )


def main(argv):
  parser = argparse.ArgumentParser()
  parser.add_argument('--deps', nargs='*')
  parser.add_argument('--gen_dir', required=True)
  parser.add_argument('--path_mappings', nargs='*')
  parser.add_argument('--path_mappings_file')

  parser.add_argument('--root_gen_dir', required=True)
  parser.add_argument('--root_src_dir', required=True)

  parser.add_argument('--root_dir', required=True)
  parser.add_argument('--out_dir', required=True)
  parser.add_argument('--tsconfig_base')
  parser.add_argument('--in_files', nargs='*')
  parser.add_argument('--in_files_file')
  parser.add_argument('--manifest_excludes', nargs='*')
  parser.add_argument('--definitions', nargs='*')
  parser.add_argument('--composite', action='store_true')
  parser.add_argument(
    '--platform', choices=['other', 'ios', 'chromeos_ash'], default='other'
  )
  parser.add_argument('--enable_source_maps', action='store_true')
  parser.add_argument('--map_root_dir_paths', action='store_true')
  parser.add_argument('--output_suffix', required=True)
  args = parser.parse_args(argv)

  if args.in_files_file:
    assert args.in_files is None, (
      '--in_files and --in_files_file are mutually exclusive.'
    )
    with open(args.in_files_file, 'r', encoding='utf-8') as f:
      args.in_files = shlex.split(f.read())
    assert args.in_files, f'No files listed in {args.in_files_file}.'

  root_dir = os.path.relpath(args.root_dir, args.gen_dir).replace('\\', '/')
  out_dir = os.path.relpath(args.out_dir, args.gen_dir).replace('\\', '/')

  is_root_dir_valid, error = validateRootDir(
    args.root_dir, args.gen_dir, args.root_gen_dir, args.platform == 'ios'
  )
  if not is_root_dir_valid:
    raise AssertionError(error)

  TSCONFIG_BASE_PATH = os.path.join(_HERE_DIR, 'tsconfig_base.json')

  tsconfig = collections.OrderedDict()

  tsconfig['extends'] = (
    args.tsconfig_base.replace('\\', '/')
    if args.tsconfig_base is not None
    else os.path.relpath(TSCONFIG_BASE_PATH, args.gen_dir).replace('\\', '/')
  )

  tsconfig_base_file = os.path.normpath(
    os.path.join(args.gen_dir, tsconfig['extends'])
  )

  tsconfig['compilerOptions'] = collections.OrderedDict()

  # Recursively iterate all inherited tsconfig files, walking up the
  # inheritance chain.
  parent_tsconfig_file = tsconfig_base_file
  parent_tsconfig_counter = 0
  has_skip_lib_check = False
  while parent_tsconfig_file != None:
    with io.open(parent_tsconfig_file, encoding='utf-8', mode='r') as f:
      parent_tsconfig = json.loads(f.read())

      # Validate each encountered tsconfig files against a set of constraints.
      parent_tsconfig_file_normalized = _relative_to_src(parent_tsconfig_file)
      is_base_tsconfig = parent_tsconfig_file_normalized.endswith(
        os.path.normpath('tools/typescript/tsconfig_base.json')
      )
      is_tsconfig_valid, error = validateTsconfigJson(
        parent_tsconfig, parent_tsconfig_file_normalized, is_base_tsconfig
      )
      if not is_tsconfig_valid:
        raise AssertionError(error)

      # Detect whether 'skipLibCheck' is explicitly specified in the inheritance
      # chain, used further below to automatically populate 'skipLibCheck' where
      # possible.
      if not has_skip_lib_check:
        has_skip_lib_check = (
          'compilerOptions' in parent_tsconfig
          and 'skipLibCheck' in parent_tsconfig['compilerOptions']
        )

      # Work-around for https://github.com/microsoft/TypeScript/issues/30024.
      # Need to append 'trusted-types' in cases where the default
      # configuration's 'types' field is overridden, because of the Chromium
      # patch at third_party/node/patches/typescript.patch. Only look in the
      # last tsconfig in the chain for any 'types' overrides as it seems
      # sufficent since shared tsconfigs in tools/typescript/ already include
      # 'trusted-types'.
      # TODO(dpapad): Remove if/when the TypeScript bug has been fixed.
      if parent_tsconfig_counter == 0:
        if (
          'compilerOptions' in parent_tsconfig
          and 'types' in parent_tsconfig['compilerOptions']
        ):
          types = parent_tsconfig['compilerOptions']['types']

          if 'trusted-types' not in types:
            # Ensure that typeRoots is not overridden in an incompatible way.
            ERROR_MSG = (
              'Need to include \'third_party/node/node_modules/@types\' '
              'when overriding the default typeRoots'
            )
            assert 'typeRoots' in parent_tsconfig['compilerOptions'], ERROR_MSG
            type_roots = parent_tsconfig['compilerOptions']['typeRoots']
            has_type_root = any(
              r.endswith('third_party/node/node_modules/@types')
              for r in type_roots
            )
            assert has_type_root, ERROR_MSG

            augmented_types = types.copy()
            augmented_types.append('trusted-types')
            tsconfig['compilerOptions']['types'] = augmented_types

      # Calculate next step in the inheritance chain.
      extends = parent_tsconfig.get('extends', None)
      if extends != None:
        parent_tsconfig_file = os.path.normpath(
          os.path.join(os.path.dirname(parent_tsconfig_file), extends)
        )
        parent_tsconfig_counter += 1
      else:
        parent_tsconfig_file = None

  tsconfig['compilerOptions']['rootDir'] = root_dir
  tsconfig['compilerOptions']['outDir'] = out_dir

  includes_js = False
  if args.in_files:
    for file in args.in_files:
      if file.endswith('.js'):
        includes_js = True

  if includes_js or isUnsupportedJsTarget(args.gen_dir, args.root_gen_dir):
    source_dir = os.path.realpath(
      os.path.join(_CWD, args.gen_dir, root_dir)
    ).replace('\\', '/')
    out_dir = os.path.realpath(
      os.path.join(_CWD, args.gen_dir, out_dir)
    ).replace('\\', '/')
    is_js_allowed, error = validateJavaScriptAllowed(
      source_dir, out_dir, args.platform
    )
    if not is_js_allowed:
      raise AssertionError(error)
    tsconfig['compilerOptions']['allowJs'] = True

  if args.composite:
    tsbuildinfo_name = f'tsconfig_{args.output_suffix}.tsbuildinfo'
    tsconfig['compilerOptions']['composite'] = True
    tsconfig['compilerOptions']['declaration'] = True
    tsconfig['compilerOptions']['tsBuildInfoFile'] = tsbuildinfo_name

  if args.enable_source_maps:
    tsconfig['compilerOptions']['inlineSourceMap'] = True
    tsconfig['compilerOptions']['inlineSources'] = True
    tsconfig['compilerOptions']['sourceRoot'] = os.path.realpath(
      os.path.join(_CWD, args.gen_dir, root_dir)
    )

  tsconfig['files'] = []
  if args.in_files is not None:
    # Source .ts files are always resolved as being relative to |root_dir|.
    tsconfig['files'].extend(
      [os.path.join(root_dir, f).replace('\\', '/') for f in args.in_files]
    )

  has_local_definitions = False
  if args.definitions is not None:
    for d in args.definitions:
      assert d.endswith('.d.ts'), (
        f'Invalid definition \'{d}\'. Should end with \'.d.ts\''
      )
    tsconfig['files'].extend(args.definitions)

    SHARED_DEFINITIONS_FOLDER = os.path.join(
      args.root_src_dir, 'tools/typescript/definitions'
    ).replace('\\', '/')
    local_definitions = list(
      filter(
        lambda d: not d.startswith(SHARED_DEFINITIONS_FOLDER), args.definitions
      )
    )
    has_local_definitions = len(local_definitions) > 0

  # Set 'skipLibCheck' to true if not specified in any parent config and if no
  # definitions outside of tools/typescript/definitions exist, to speed up the
  # build.
  if not has_skip_lib_check and not has_local_definitions:
    tsconfig['compilerOptions']['skipLibCheck'] = True

  target_path = getTargetPath(args.gen_dir, args.root_gen_dir)
  is_ash_target = isInAshFolder(target_path)

  if args.deps is not None:
    tsconfig['references'] = [{'path': dep} for dep in args.deps]

  path_mappings = collections.defaultdict(list)
  # Load all mappings from the input file, if one exists.
  if args.path_mappings_file is not None:
    path_mappings_path = os.path.join(args.gen_dir, args.path_mappings_file)
    with open(path_mappings_path, 'r', encoding='utf-8') as f:
      file_mappings = json.loads(f.read())
      for url in file_mappings:
        path_mappings[url] = file_mappings[url]

  # Add target-specified mappings.
  if args.path_mappings is not None:
    for m in args.path_mappings:
      mapping = m.split('|')
      mapping_path = os.path.relpath(mapping[1], args.root_src_dir).replace(
        '\\', '/'
      )
      assert isMappingAllowed(is_ash_target, target_path, mapping_path), (
        f'Cannot use mapping to Ash-specific folder {mapping_path} from '
        f'non-Ash target {target_path}'
      )
      path_mappings[mapping[0]].append(
        os.path.join('./', mapping[1]).replace('\\', '/')
      )

  # When enabled, map the target's own repository path prefix to its root_dir so
  # files within the target (including generated .html.ts, .css.ts, and
  # .mojom-webui.ts) can be imported via repository-structure paths. Prepend so
  # the target's own files resolve first if `<target_path>/*` already has
  # mappings from a sibling dependency.
  if args.map_root_dir_paths and target_path and target_path != '.':
    target_wildcard = f'{target_path}/*'
    mapped_root = './*' if root_dir == '.' else f'./{root_dir}/*'
    if mapped_root not in path_mappings[target_wildcard]:
      path_mappings[target_wildcard].insert(0, mapped_root)

  tsconfig['compilerOptions']['paths'] = path_mappings

  tsconfig_file = f'tsconfig_{args.output_suffix}.json'
  _write_tsconfig_json(args.gen_dir, tsconfig, tsconfig_file)

  # Detect and delete obsolete files that can cause build problems.
  if args.in_files is not None:
    for f in args.in_files:
      [pathname, extension] = os.path.splitext(f)

      # Delete any obsolete .ts files (from previous builds) corresponding to
      # .js |in_files| in the |root_dir| folder, as they would cause the
      # following error to be thrown:
      #
      # "error TS5056: Cannot write file '...' because it would be overwritten
      # by multiple input files."
      #
      # This can happen when a ts_library() is migrating JS to TS one file at a
      # time and a bot is switched from building a later CL to building an
      # earlier CL.
      if extension == '.js':
        to_check = os.path.join(args.root_dir, pathname + '.ts')
        if os.path.exists(to_check):
          os.remove(to_check)

      # Delete any obsolete .d.ts files (from previous builds) corresponding to
      # .ts |in_files| in |root_dir| folder.
      #
      # This can happen when a ts_library() is migrating JS to TS one file at a
      # time and a previous checked-in or auto-generated .d.ts file is now
      # obsolete.
      if extension == '.ts':
        to_check = os.path.join(args.root_dir, pathname + '.d.ts')
        if os.path.exists(to_check):
          os.remove(to_check)

        # Delete any obsolete .ts files (from previous builds) corresponding to
        # .ts |in_files| in |out_dir| folder, only done when |root_dir| and
        # |out_dir| are different folders.
        if args.root_dir != args.out_dir:
          to_check = os.path.join(args.out_dir, f)
          if os.path.exists(to_check):
            os.remove(to_check)

  try:
    typescript.RunTypeScript(
      ['--project', os.path.join(args.gen_dir, tsconfig_file)]
    )
  finally:
    if args.composite:
      # `.tsbuildinfo` is generated by TypeScript for incremenetal compilation
      # freshness checks. Since GN already decides which ts_library() targets
      # are dirty, `.tsbuildinfo` is not needed for our purposes and is
      # deleted.
      #
      # Moreover `.tsbuildinfo` can cause flakily failing builds since the TS
      # compiler checks the `.tsbuildinfo` file and sees that none of the
      # source files are changed and does not regenerate any output, without
      # checking whether output files have been modified/deleted, which can
      # lead to bad builds (missing files or picking up obsolete generated
      # files).
      tsbuildinfo_path = os.path.join(args.gen_dir, tsbuildinfo_name)
      if os.path.exists(tsbuildinfo_path):
        os.remove(tsbuildinfo_path)

  # Invoke the TS compiler again, with the --listFilesOnly flag, to detect any
  # files that are used by the build, but not properly declared as dependencies.
  out = typescript.RunTypeScript(
    [
      '--project',
      os.path.join(args.gen_dir, tsconfig_file),
      '--listFilesOnly',
    ]
  )

  files_list = out.split('\n')
  definitions_files = list(filter(lambda f: f.endswith('.d.ts'), files_list))
  definitions = args.definitions if args.definitions is not None else []
  list_valid, error_msg = validateDefinitionDeps(
    definitions_files, target_path, args.gen_dir, args.root_gen_dir, definitions
  )
  if not list_valid:
    raise AssertionError(error_msg)

  if args.in_files is not None:
    manifest_path = os.path.join(
      args.gen_dir, f'{args.output_suffix}_manifest.json'
    )
    with open(
      manifest_path, 'w', encoding='utf-8', newline='\n'
    ) as manifest_file:
      manifest_data = {}
      manifest_data['base_dir'] = args.out_dir
      manifest_files = args.in_files
      if args.manifest_excludes is not None:
        manifest_files = filter(
          lambda f: f not in args.manifest_excludes, args.in_files
        )
      manifest_data['files'] = [
        re.sub(r'\.ts$', '.js', f) for f in manifest_files
      ]
      json.dump(manifest_data, manifest_file)


if __name__ == '__main__':
  main(sys.argv[1:])
