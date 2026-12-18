#!/usr/bin/env python3
# Copyright 2012 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""
A simple wrapper for protoc.
Script for //third_party/protobuf/proto_library.gni .
Features:
- Inserts #include for extra header automatically.
- Prevents bad proto names.
"""

from __future__ import print_function
import argparse
import itertools
import os
import re
import shutil
import subprocess
import sys

PROTOC_INCLUDE_POINT = "// @@protoc_insertion_point(includes)"

# ------------------------------------------------------------------------------
# Post-processing for protoc's `lite_implicit_weak_fields` C++ generator mode
# ------------------------------------------------------------------------------
#
# When invoked with `--cpp_out=lite_implicit_weak_fields:<dir>`, protoc splits
# each `<stem>.proto` into:
#   - `<stem>.pb.cc`: shared prelude + file-level enums/descriptors/globals, and
#   - `<stem>.out/0.cc .. <M-1>.cc`: one standalone `.cc` per message/extension.
#
# Because GN requires statically declared output filenames, we collect all
# `.out/*.cc` files across the target's protos and write them into
# `<shard_prefix><0..num_shards-1>.pb.cc` (staying mtime-stable via
# `action_helpers.atomic_output`). In official builds (`num_shards ==
# max_shards`), each message goes verbatim into its own shard TU and unused
# headroom shards get a 1-line empty stub. In non-official builds (where
# `num_shards` is capped at 10 while `max_shards` holds the declared count),
# multiple `.out/*.cc` files are merged per shard and duplicate weak-pointer
# fallbacks are deduplicated. If protoc produces more shards than `max_shards`,
# we fail with the required count.

_NS_OPEN_RE = re.compile(r"^namespace (\w+) \{$")
_NS_CLOSE_RE = re.compile(r"^\}  // namespace (\w+)$")
_WEAK_PTR_RE = re.compile(
  r"^(\s*)PROTOBUF_CONSTINIT __attribute__\(\(weak\)\) const void\* (\w+) =(.*)"
)
_STRONG_PTR_RE = re.compile(r"^\s*PROTOBUF_CONSTINIT const void\* (\w+) = ")
_STATIC_INIT_RE = re.compile(r"\b(_static_init\d+_)\b")


def _DeduplicateWeakPtrs(content):
  """Deduplicates weak globals pointer definitions when merging shards.

  When multiple `<stem>.out/*.cc` files are concatenated into a single TU,
  protoc may emit duplicate weak fallback definitions (or both a weak fallback
  and the message's strong definition) in the same namespace, e.g.:

    namespace foo {
    PROTOBUF_CONSTINIT __attribute__((weak)) const void* Bar_globals_ptr_ =
        &::_pbi::implicit_weak_message_globals;
    }  // namespace foo
    ...
    namespace foo {
    PROTOBUF_CONSTINIT const void* Bar_globals_ptr_ = &Bar_globals_;
    }  // namespace foo

  Replaces any weak fallback that duplicates an earlier weak fallback or
  collides with a strong definition in the same namespace with an `extern`
  declaration (`extern const void* Bar_globals_ptr_;`).
  """
  lines = content.splitlines(keepends=True)

  # Pass 1: find all strong pointer definitions in this merged TU.
  defined = set()
  ns_stack = []
  for line in lines:
    stripped = line.rstrip("\r\n")
    if m := _NS_OPEN_RE.match(stripped):
      ns_stack.append(m.group(1))
    elif m := _NS_CLOSE_RE.match(stripped):
      if ns_stack and ns_stack[-1] == m.group(1):
        ns_stack.pop()
    elif m := _STRONG_PTR_RE.match(stripped):
      defined.add((tuple(ns_stack), m.group(1)))

  # Pass 2: replace colliding or duplicate weak fallbacks with `extern`.
  out = []
  ns_stack = []
  lines_iter = iter(lines)
  for line in lines_iter:
    stripped = line.rstrip("\r\n")
    if m := _NS_OPEN_RE.match(stripped):
      ns_stack.append(m.group(1))
    elif m := _NS_CLOSE_RE.match(stripped):
      if ns_stack and ns_stack[-1] == m.group(1):
        ns_stack.pop()
    elif m := _WEAK_PTR_RE.match(stripped):
      indent, name, rest = m.group(1), m.group(2), m.group(3)
      key = (tuple(ns_stack), name)
      if key in defined:
        out.append(f"{indent}extern const void* {name};\n")
        if not rest.rstrip().endswith(";"):
          next(lines_iter, None)
        continue
      defined.add(key)
    out.append(line)
  return "".join(out)


def _CleanImplicitWeakOutDirs(cc_out_dir, protos):
  """Removes `<stem>.out/` dirs produced by protoc."""
  for filename in protos:
    out_subdir = os.path.join(
      cc_out_dir, StripProtoExtension(filename) + ".out"
    )
    if os.path.isdir(out_subdir):
      shutil.rmtree(out_subdir)


def _PackImplicitWeakShards(
  cc_out_dir, protos, num_shards, shard_prefix, max_shards
):
  """Packs `<stem>.out/*.cc` files into `num_shards` declared `.pb.cc`s."""
  # Lazy import so //build/action_helpers.py is only needed in GN `inputs` when
  # implicit-weak sharding is enabled (avoiding unnecessary rebuilds and remote
  # worker mismatches for subprojects that roll protoc_wrapper independently).
  build_dir = os.path.join(
    os.path.dirname(os.path.abspath(__file__)), "..", "..", "build"
  )
  if build_dir not in sys.path:
    sys.path.insert(1, build_dir)
  import action_helpers

  entries = []
  for filename in protos:
    out_subdir = os.path.join(
      cc_out_dir, StripProtoExtension(filename) + ".out"
    )
    if os.path.isdir(out_subdir):
      entries.extend(
        path
        for _, path in sorted(
          (int(name[:-3]), os.path.join(out_subdir, name))
          for name in os.listdir(out_subdir)
          if name.endswith(".cc")
        )
      )

  try:
    if len(entries) > max_shards:
      # Suggest ~10% headroom (at least 1 shard, rounded up to a multiple of 5)
      # so small proto additions don't immediately break the build.
      recommended = ((len(entries) + max(1, len(entries) // 10) + 4) // 5) * 5
      raise RuntimeError(
        f"Generated {len(entries)} implicit-weak message shards, exceeding "
        f"cc_lite_implicit_weak_field_shards={max_shards}.\n"
        f"Set cc_lite_implicit_weak_field_shards = {recommended} "
        f"(minimum: {len(entries)})."
      )
    # Partition entries contiguously across `num_shards` buckets so messages
    # from the same `.proto` stay together (fewer headers parsed per TU).
    buckets = [[] for _ in range(num_shards)]
    if len(entries) <= num_shards:
      for idx, path in enumerate(entries):
        buckets[idx].append(path)
    else:
      for idx, path in enumerate(entries):
        buckets[idx * num_shards // len(entries)].append(path)

    for shard_idx, bucket in enumerate(buckets):
      shard_path = f"{shard_prefix}{shard_idx}.pb.cc"
      if not bucket:
        content = b"// Empty implicit-weak shard.\n"
      elif len(bucket) == 1:
        with open(bucket[0], "rb") as f:
          content = f.read()
      else:
        parts = []
        for part_idx, path in enumerate(bucket):
          with open(path, "r", encoding="utf-8") as f:
            # Disambiguate file-scope `_static_init{1,2}_` extension
            # registration symbols when multiple extension shards from the same
            # `.proto` land in one merged TU.
            parts.append(_STATIC_INIT_RE.sub(rf"\g<1>{part_idx}_", f.read()))
        # Each `.out/*.cc` includes `port_def.inc` without a trailing
        # `port_undef.inc`, so close it between merged parts to avoid
        # `#error "port_def.inc included multiple times"`.
        joined = '\n#include "google/protobuf/port_undef.inc"\n'.join(parts)
        content = _DeduplicateWeakPtrs(joined).encode("utf-8")
      with action_helpers.atomic_output(shard_path) as f:
        f.write(content)
  finally:
    _CleanImplicitWeakOutDirs(cc_out_dir, protos)


def FormatGeneratorOptions(options):
  if not options:
    return ""
  if options.endswith(":"):
    return options
  return options + ":"


def VerifyProtoNames(protos):
  for filename in protos:
    if "-" in filename:
      raise RuntimeError(
        "Proto file names must not contain hyphens "
        "(see http://crbug.com/386125 for more information)."
      )


def StripProtoExtension(filename):
  if not filename.endswith(".proto"):
    raise RuntimeError(
      "Invalid proto filename extension: {0} .".format(filename)
    )
  return filename.rsplit(".", 1)[0]


# Rewrites import lines containing '@bufbuild/protobuf/*' to
# '/@bufbuild/protobuf/*/index.js' in generated .ts files.
def RewriteImports(ts_files):
  for file_path in ts_files:
    try:
      with open(file_path, 'r+', encoding='utf-8') as f:
        lines = f.readlines()
        modified = False
        for i, line in enumerate(itertools.islice(lines, 50)):
          if "@bufbuild/protobuf/" in line:
            lines[i] = re.sub(
              r"'@bufbuild\/protobuf\/(\w+)'",
              r"'/@bufbuild/protobuf/\1/index.js'",
              line,
            )
            modified = True
        if modified:
          f.seek(0)
          f.writelines(lines)
          f.truncate()
    except FileNotFoundError:
      print(f"Error: File not found at path: {file_path}")


def WriteIncludes(headers, include):
  for filename in headers:
    include_point_found = False
    contents = []
    with open(filename) as f:
      for line in f:
        stripped_line = line.strip()
        contents.append(stripped_line)
        if stripped_line == PROTOC_INCLUDE_POINT:
          if include_point_found:
            raise RuntimeError("Multiple include points found.")
          include_point_found = True
          extra_statement = "#include \"{0}\"".format(include)
          contents.append(extra_statement)

      if not include_point_found:
        raise RuntimeError(
          "Include point not found in header: {0} .".format(filename)
        )

    with open(filename, "w") as f:
      for line in contents:
        print(line, file=f)


def BuildProtocEnv():
  """Returns an environment with the current Python binary's directory on PATH.

  This ensures protoc plugins invoked via `#!/usr/bin/env python3` (or `python3`
  on Windows) resolve the hermetic Python interpreter even when no system
  python3 is installed in the execution environment (e.g. trimmed RBE
  containers).
  """
  env = os.environ.copy()
  if not sys.executable:
    return env
  python_dir = os.path.dirname(os.path.abspath(sys.executable))
  path_key = next((k for k in env if k.upper() == "PATH"), "PATH")
  existing_path = env.get(path_key, "")
  existing_entries = existing_path.split(os.pathsep) if existing_path else []
  if not existing_entries or existing_entries[0] != python_dir:
    env[path_key] = (
      os.pathsep.join([python_dir, existing_path])
      if existing_path
      else python_dir
    )
  return env


def main(argv):
  parser = argparse.ArgumentParser()
  parser.add_argument(
    "--protoc", required=True, help="Relative path to compiler."
  )

  parser.add_argument(
    "--proto-in-dir", required=True, help="Base directory with source protos."
  )
  parser.add_argument(
    "--cc-out-dir", help="Output directory for standard C++ generator."
  )
  parser.add_argument(
    "--py-out-dir", help="Output directory for standard Python generator."
  )
  parser.add_argument(
    "--js-out-dir", help="Output directory for standard JS generator."
  )
  parser.add_argument(
    "--protoc-gen-js", help="Relative path to javascript compiler."
  )
  parser.add_argument(
    "--ts-out-dir", help="Output directory for standard TS generator."
  )
  parser.add_argument(
    "--protoc-gen-ts", help="Relative path to typescript compiler."
  )

  parser.add_argument(
    "--plugin-out-dir", help="Output directory for custom generator plugin."
  )

  parser.add_argument(
    '--enable-kythe-annotations',
    action='store_true',
    help='Enable generation of Kythe kzip, used for codesearch.',
  )
  parser.add_argument(
    "--plugin", help="Relative path to custom generator plugin."
  )
  parser.add_argument(
    "--plugin-options", help="Custom generator plugin options."
  )
  parser.add_argument("--cc-options", help="Standard C++ generator options.")
  parser.add_argument(
    "--lite-implicit-weak-shards",
    type=int,
    help="Enable protoc's lite_implicit_weak_fields option and materialize "
    "this many target-level shard .pb.cc outputs.",
  )
  parser.add_argument(
    "--lite-implicit-weak-max-shards",
    type=int,
    help="Declared cc_lite_implicit_weak_field_shards upper bound to validate "
    "against when --lite-implicit-weak-shards is capped (defaults to "
    "--lite-implicit-weak-shards).",
  )
  parser.add_argument(
    "--lite-implicit-weak-shard-prefix",
    help="Path prefix for materialized implicit-weak shard .pb.cc files "
    "(defaults to <cc_out_dir>/weak_).",
  )
  parser.add_argument(
    "--include", help="Name of include to insert into generated headers."
  )
  parser.add_argument(
    "--import-dir",
    action="append",
    default=[],
    help="Extra import directory for protos, can be repeated.",
  )
  parser.add_argument(
    "--descriptor-set-out", help="Path to write a descriptor."
  )
  parser.add_argument(
    "--descriptor-set-dependency-file",
    help="Path to write the dependency file for descriptor set.",
  )
  # The meaning of this flag is flipped compared to the corresponding protoc
  # flag due to this script previously passing --include_imports. Removing the
  # --include_imports is likely to have unintended consequences.
  parser.add_argument(
    "--exclude-imports",
    help="Do not include imported files into generated descriptor.",
    action="store_true",
    default=False,
  )
  parser.add_argument('--fatal_warnings', action='store_true')

  parser.add_argument(
    "protos", nargs="+", help="Input protobuf definition file(s)."
  )

  options = parser.parse_args(argv)
  if (
    options.lite_implicit_weak_shards is not None
    and options.lite_implicit_weak_shards < 0
  ):
    parser.error("--lite-implicit-weak-shards must be >= 0")

  proto_dir = os.path.relpath(options.proto_in_dir)
  protoc_cmd = [os.path.realpath(options.protoc)]

  protos = options.protos
  headers = []
  ts_protos = []
  VerifyProtoNames(protos)

  if options.fatal_warnings:
    protoc_cmd += ["--fatal_warnings"]

  if options.py_out_dir:
    protoc_cmd += ["--python_out", options.py_out_dir]

  if options.js_out_dir:
    protoc_cmd += [
      "--js_out",
      "one_output_file_per_input_file,binary:" + options.js_out_dir,
      "--plugin=protoc-gen-js=" + os.path.realpath(options.protoc_gen_js),
    ]
  if options.ts_out_dir:
    protoc_cmd += [
      "--ts_proto_out=" + options.ts_out_dir,
      "--ts_proto_opt=env=browser,esModuleInterop=true,importSuffix=.js",
      "--ts_proto_opt=useOptionals=all",
      "--plugin=protoc-gen-ts_proto=" + os.path.realpath(options.protoc_gen_ts),
    ]
    for filename in protos:
      stripped_name = StripProtoExtension(filename)
      ts_protos.append(os.path.join(options.ts_out_dir, stripped_name + ".ts"))

  if options.cc_out_dir:
    cc_out_dir = options.cc_out_dir
    cc_options_list = []
    if options.enable_kythe_annotations:
      cc_options_list.extend(
        [
          'annotate_headers',
          'annotation_pragma_name=kythe_metadata',
          'annotation_guard_name=KYTHE_IS_RUNNING',
        ]
      )
    if options.lite_implicit_weak_shards is not None:
      cc_options_list.append('lite_implicit_weak_fields')

    # cc_options will likely have trailing colon so needs to be inserted at the
    # end.
    if options.cc_options:
      cc_options_list.append(options.cc_options)

    cc_options = FormatGeneratorOptions(','.join(cc_options_list))
    protoc_cmd += ["--cpp_out", cc_options + cc_out_dir]
    for filename in protos:
      stripped_name = StripProtoExtension(filename)
      headers.append(os.path.join(cc_out_dir, stripped_name + ".pb.h"))

  if options.plugin_out_dir:
    plugin_options = FormatGeneratorOptions(options.plugin_options)
    protoc_cmd += [
      "--plugin",
      "protoc-gen-plugin=" + os.path.relpath(options.plugin),
      "--plugin_out",
      plugin_options + options.plugin_out_dir,
    ]

  protoc_cmd += ["--proto_path", proto_dir]
  for path in options.import_dir:
    # TODO: crbug.com/1477926 - Do not specify unused `--import-dir`s.
    # On a remote worker, it shows `warning: directory does not exist` when
    # there are no dependencies under the directory.
    if os.path.exists(path):
      protoc_cmd += ["--proto_path", path]

  protoc_cmd += [os.path.join(proto_dir, name) for name in protos]

  if options.descriptor_set_out:
    protoc_cmd += ["--descriptor_set_out", options.descriptor_set_out]
    if not options.exclude_imports:
      protoc_cmd += ["--include_imports"]

  if options.descriptor_set_out and options.descriptor_set_dependency_file:
    protoc_cmd += ['--dependency_out', options.descriptor_set_dependency_file]

  if options.cc_out_dir and options.lite_implicit_weak_shards is not None:
    _CleanImplicitWeakOutDirs(options.cc_out_dir, protos)

  ret = subprocess.call(protoc_cmd, env=BuildProtocEnv())
  if ret != 0:
    if ret <= -100:
      # Windows error codes such as 0xC0000005 and 0xC0000409 are much easier to
      # recognize and differentiate in hex. In order to print them as unsigned
      # hex we need to add 4 Gig to them.
      error_number = "0x%08X" % (ret + (1 << 32))
    else:
      error_number = "%d" % ret
    raise RuntimeError(
      "Protoc has returned non-zero status: {0}".format(error_number)
    )

  if options.cc_out_dir and options.lite_implicit_weak_shards is not None:
    shard_prefix = options.lite_implicit_weak_shard_prefix or os.path.join(
      options.cc_out_dir, "weak_"
    )
    max_shards = (
      options.lite_implicit_weak_max_shards
      if options.lite_implicit_weak_max_shards is not None
      else options.lite_implicit_weak_shards
    )
    _PackImplicitWeakShards(
      options.cc_out_dir,
      protos,
      options.lite_implicit_weak_shards,
      shard_prefix,
      max_shards,
    )

  RewriteImports(ts_protos)

  if options.include:
    WriteIncludes(headers, options.include)


if __name__ == "__main__":
  try:
    main(sys.argv[1:])
  except RuntimeError as e:
    print(e, file=sys.stderr)
    sys.exit(1)
