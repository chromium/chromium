# Copyright 2025 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Shared utilities for orderfile generation."""

import collections
import re
from typing import Optional
import android_profile_tool
import cluster
import process_profiles
import symbol_extractor

_ARM64_OUTLINE_ATOMIC_PREFIX = '__aarch64_'
# Matches Itanium C++ ABI virtual (non-virtual/virtual offset) and covariant
# return thunks, capturing the target function's encoding after "_Z".
_VIRTUAL_THUNK_RE = re.compile(
  r'^_ZT(?:hn?\d+_|vn?\d+_n?\d+_|c(?:hn?\d+_|vn?\d+_n?\d+_){2})(.+)$'
)


def _ResolveThunkTarget(target, ordered_set, alias_to_ordered):
  """Resolves a virtual thunk target to an ordered symbol name, if any."""
  if target in ordered_set:
    return target
  if target in alias_to_ordered:
    return alias_to_ordered[target]
  # Virtual destructor thunks mangle with D1Ev, while Clang's
  # -mconstructor-aliases can emit only D2Ev for TU-local classes.
  base, dot, suffix = target.partition('.')
  if base.endswith('D1Ev'):
    d2_target = base[:-4] + 'D2Ev' + dot + suffix
    if d2_target in ordered_set:
      return d2_target
    return alias_to_ordered.get(d2_target)
  return None


def AugmentArm64OrderfileSymbols(ordered_symbols, symbol_infos):
  """Adds uninstrumented ARM64 hot symbols omitted by cygprofile tracing.

  Compiler-rt outline atomics (__aarch64_*), the V8 embedded builtins assembly
  section, and compiler-generated C++ virtual thunks do not receive
  -finstrument-function-entry-bare calls, so they never appear in raw profile
  dumps. Discover them dynamically from the binary's symbol table and place
  them in the ordered region (atomics and V8 builtins first; virtual thunks
  immediately before their already-ordered target methods).

  Args:
    ordered_symbols: Sequence of clustered symbol names.
    symbol_infos: Sequence of symbol_extractor.SymbolInfo from the binary.

  Returns:
    Deduplicated list of ordered symbol names with blind spots included.
  """
  available_names = {s.name for s in symbol_infos}
  ordered_set = set(ordered_symbols)

  # Restrict offset-alias mapping to nonzero-size symbols so size-0 anchors
  # cannot alias unrelated functions at the same offset.
  ordered_by_offset = {}
  for s in symbol_infos:
    if s.size > 0 and s.name in ordered_set:
      ordered_by_offset.setdefault(s.offset, s.name)
  alias_to_ordered = {
    s.name: ordered_by_offset[s.offset]
    for s in symbol_infos
    if s.size > 0 and s.offset in ordered_by_offset
  }

  thunks_by_target = collections.defaultdict(list)
  for name in available_names:
    if name in ordered_set or not name.startswith(('_ZTh', '_ZTv', '_ZTc')):
      continue
    match = _VIRTUAL_THUNK_RE.match(name)
    if match:
      resolved = _ResolveThunkTarget(
        '_Z' + match.group(1), ordered_set, alias_to_ordered
      )
      if resolved is not None:
        thunks_by_target[resolved].append(name)

  prefix = sorted(
    name
    for name in available_names
    if name.startswith(_ARM64_OUTLINE_ATOMIC_PREFIX) and name not in ordered_set
  )
  if (
    symbol_extractor.V8_EMBEDDED_BLOB_CODE_SYMBOL in available_names
    and symbol_extractor.V8_EMBEDDED_BLOB_CODE_SYMBOL not in ordered_set
  ):
    prefix.append(symbol_extractor.V8_EMBEDDED_BLOB_CODE_SYMBOL)

  result = list(prefix)
  seen = set(result)
  for sym in ordered_symbols:
    for thunk in sorted(thunks_by_target.get(sym, ())):
      if thunk not in seen:
        result.append(thunk)
        seen.add(thunk)
    if sym not in seen:
      result.append(sym)
      seen.add(sym)
  return result


def ReadNonEmptyStrippedFromFile(file_name):
  """Reads a file, strips leading/trailing whitespace and removes empty lines."""
  stripped_lines = []
  with open(file_name, 'r') as file:
    for line in file:
      stripped_line = line.strip()
      if stripped_line:
        stripped_lines.append(stripped_line)
  return stripped_lines


def AddDummyFunctions(unpatched_orderfile_path, orderfile_path):
  """Adds dummy functions to the orderfile."""
  symbols = ReadNonEmptyStrippedFromFile(unpatched_orderfile_path)
  with open(orderfile_path, 'w') as f:
    # Make sure the anchor functions are located in the right place, here and
    # after everything else.
    # See the comment in //base/android/library_loader/anchor_functions.cc.
    f.write('dummy_function_start_of_ordered_text\n')
    f.writelines(s + '\n' for s in symbols)
    f.write('dummy_function_end_of_ordered_text\n')


def ProcessProfiles(
  profile_files,
  lib_chrome_so_path,
  arch: str,
  profile_webview: bool = False,
):
  """Processes profiles to get an ordered list of symbols."""
  profiles = process_profiles.ProfileManager(profile_files)
  processor = process_profiles.SymbolOffsetProcessor(lib_chrome_so_path)
  ordered_symbols = cluster.ClusterOffsets(profiles, processor)
  if not ordered_symbols:
    raise Exception('Failed to get ordered symbols')
  for sym in ordered_symbols:
    assert not sym.startswith('OUTLINED_FUNCTION_'), (
      'Outlined function found in instrumented function, very likely '
      'something has gone very wrong!'
    )
  if arch == 'arm64' and not profile_webview:
    ordered_symbols = AugmentArm64OrderfileSymbols(
      ordered_symbols, processor.SymbolInfos()
    )
  symbols_size = processor.SymbolsSize(ordered_symbols)
  return ordered_symbols, symbols_size


def CollectProfiles(
  profiler: android_profile_tool.AndroidProfileTool,
  profile_webview: bool,
  arch: str,
  apk_path_or_browser_name: str,
  out_dir_str: Optional[str] = None,
  webview_installer_path: Optional[str] = None,
):
  """Collects profiles from the device."""
  if profile_webview:
    if not webview_installer_path:
      raise ValueError(
        'webview_installer_path must be provided for webview profiling'
      )
    profiler.InstallAndSetWebViewProvider(webview_installer_path)
    return profiler.CollectWebViewStartupProfile(arch, out_dir_str)

  if arch == 'arm64':
    return profiler.CollectSpeedometerProfile(
      apk_path_or_browser_name, out_dir_str
    )
  return profiler.CollectSystemHealthProfile(
    apk_path_or_browser_name, out_dir_str
  )


def GetLibchromeSoPath(out_dir, profile_webview=False):
  """Returns the path to the unstripped native library."""
  libchrome_target = GetLibchromeTarget(profile_webview)
  return str(out_dir / f'lib.unstripped/{libchrome_target}.so')


def GetLibchromeTarget(profile_webview=False):
  """Returns the native library target name."""
  if profile_webview:
    return 'libwebviewchromium'
  return 'libchrome'


def AddCommonArguments(parser):
  """Adds common arguments to the parser."""
  parser.add_argument(
    '--target-arch',
    dest='arch',
    required=True,
    choices=['arm', 'arm64', 'x86', 'x64'],
    help='The target architecture for which to build.',
  )
  parser.add_argument(
    '--profile-webview',
    action='store_true',
    default=False,
    help='Use the WebView benchmark profiles to generate the orderfile.',
  )
  parser.add_argument(
    '--streamline-for-debugging',
    action='store_true',
    help=('Streamline the run for faster debugging.'),
  )
  parser.add_argument(
    '-v',
    '--verbose',
    dest='verbosity',
    action='count',
    default=0,
    help='Increase verbosity for debugging.',
  )
  parser.add_argument(
    '--save-profile-data',
    action='store_true',
    default=False,
    help='Avoid deleting the generated profile data.',
  )
