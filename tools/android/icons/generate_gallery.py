#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Generates a self-contained HTML gallery of Android icons.

Scans Android VectorDrawable XML files and logical drawable PNG sets across the
Chromium tree, resolves their GN resource targets, renders inline SVGs and
grouped PNG previews, detects duplicate normalized pathData clusters, and emits
an offline-ready HTML file with Browse and Migration/Audit tabs, Light/Dark +
dynamic color palette previews, RTL toggle, Code Search links, and Google
Symbols links.

Note: This is an AI-generated developer tool (not shipped production code);
always verify produced output.
"""

import argparse
import base64
from collections import defaultdict
from collections.abc import Sequence
import dataclasses
import datetime
import json
import pathlib
import re
import subprocess
import sys
from typing import Any, Optional
import urllib.parse

_SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
_STATIC_DIR = _SCRIPT_DIR / 'static'

sys.path.insert(0, str(_SCRIPT_DIR))
import icon_utils  # noqa: E402

DEFAULT_SYMBOL_URL_TEMPLATE = 'https://fonts.google.com/icons?icon.query={name}'
DEFAULT_ICONS_CATALOG_URL = 'https://fonts.google.com/icons'
DEFAULT_ICONS_CATALOG_LABEL = 'Google Symbols'
DEFAULT_CODESEARCH_URL_TEMPLATE = (
  'https://source.chromium.org/chromium/chromium/src/+/main:{path}'
)
DEFAULT_COMMIT_URL_TEMPLATE = 'https://crrev.com/{commit}'
_ADD_ICON_SKILL_PATH = 'agents/skills/add-android-icon/SKILL.md'

_ANDROID_RES_TARGET_RE = re.compile(
  r'android_resources\s*\(\s*["\']([^"\']+)["\']\s*\)'
)
_GN_IMPORT_RE = re.compile(r'import\s*\(\s*["\']([^"\']+\.gni)["\']\s*\)')
_GN_LIST_ASSIGN_RE = re.compile(r'([A-Za-z_][A-Za-z0-9_]*)\s*\+?=\s*\[')
_GN_SOURCES_RHS_RE = re.compile(r'\bsources\s*\+?=\s*([^\n]+)')
_GN_IDENT_RE = re.compile(r'\b([A-Za-z_][A-Za-z0-9_]*)\b')
_GALLERY_PLACEHOLDER_RE = re.compile(r'__GALLERY_(?:CSS|PAYLOAD|JS)__')
_DENSITY_SCALES: dict[str, float] = {
  'xxxhdpi': 4.0,
  'xxhdpi': 3.0,
  'xhdpi': 2.0,
  'hdpi': 1.5,
  'mdpi': 1.0,
}
_DENSITY_PRIORITY = (
  'xxxhdpi',
  'xxhdpi',
  'xhdpi',
  'hdpi',
  'mdpi',
  'nodpi',
  'default',
)
_MAX_EMBED_PNG_BYTES = 100 * 1024


@dataclasses.dataclass(frozen=True)
class GitCommitInfo:
  """Commit metadata for linking the gallery header to crrev.com."""

  short_sha: str
  full_sha: str
  local_commits: int = 0


def _area_bucket(rel_path: str) -> str:
  """Returns a coarse area label for icons outside canonical locations."""
  prefixes = (
    'components/browser_ui',
    'components/autofill',
    'components/permissions',
    'chrome/android',
    'chrome/browser',
    'ui/android',
    'content/',
  )
  for prefix in prefixes:
    if rel_path.startswith(prefix):
      return prefix.rstrip('/')
  parts = rel_path.split('/')
  return '/'.join(parts[:2]) if len(parts) >= 2 else rel_path


def _strip_gn_comments(text: str) -> str:
  """Removes `#` line comments outside double-quoted GN string literals."""
  out: list[str] = []
  for line in text.splitlines():
    in_str = False
    escaped = False
    cut = len(line)
    for idx, ch in enumerate(line):
      if escaped:
        escaped = False
      elif ch == '\\' and in_str:
        escaped = True
      elif ch == '"':
        in_str = not in_str
      elif ch == '#' and not in_str:
        cut = idx
        break
    out.append(line[:cut])
  return '\n'.join(out)


def _find_matching_delim(
  text: str, start: int, open_ch: str, close_ch: str
) -> int:
  """Finds the matching closing delimiter skipping double-quoted strings."""
  depth = 0
  in_str = False
  escaped = False
  for idx in range(start, len(text)):
    ch = text[idx]
    if escaped:
      escaped = False
      continue
    if ch == '\\' and in_str:
      escaped = True
      continue
    if ch == '"':
      in_str = not in_str
      continue
    if in_str:
      continue
    if ch == open_ch:
      depth += 1
    elif ch == close_ch:
      depth -= 1
      if depth == 0:
        return idx + 1
  return start


def _extract_bracketed_lists(text: str) -> dict[str, str]:
  """Extracts `<ident> = [ ... ]` / `+= [ ... ]` list bodies from GN/GNI."""
  lists: dict[str, list[str]] = defaultdict(list)
  for match in _GN_LIST_ASSIGN_RE.finditer(text):
    var_name = match.group(1)
    bracket_start = match.end() - 1
    end_idx = _find_matching_delim(text, bracket_start, '[', ']')
    lists[var_name].append(text[bracket_start:end_idx])
  return {k: '\n'.join(v) for k, v in lists.items()}


def _parse_build_gn_resources(
  build_file: pathlib.Path,
  repo_root: pathlib.Path,
) -> list[tuple[str, str]]:
  """Extracts (target_name, expanded_block) for android_resources() targets."""
  try:
    raw_text = build_file.read_text(encoding='utf-8', errors='replace')
  except OSError:
    return []
  text = _strip_gn_comments(raw_text)

  # Collect list variables defined locally or in imported .gni files.
  var_lists = _extract_bracketed_lists(text)
  for imp in _GN_IMPORT_RE.findall(text):
    gni_path = (
      repo_root / imp[2:] if imp.startswith('//') else build_file.parent / imp
    )
    if not gni_path.is_file():
      continue
    try:
      gni_raw = gni_path.read_text(encoding='utf-8', errors='replace')
    except OSError:
      continue
    gni_text = _strip_gn_comments(gni_raw)
    for k, v in _extract_bracketed_lists(gni_text).items():
      if k in var_lists:
        var_lists[k] = var_lists[k] + '\n' + v
      else:
        var_lists[k] = v

  blocks: list[tuple[str, str]] = []
  for match in _ANDROID_RES_TARGET_RE.finditer(text):
    target_name = match.group(1)
    brace_start = text.find('{', match.end())
    if brace_start == -1:
      continue
    end_idx = _find_matching_delim(text, brace_start, '{', '}')
    block_text = text[brace_start:end_idx]
    extra_chunks: list[str] = []
    seen_vars: set[str] = set()
    for rhs in _GN_SOURCES_RHS_RE.findall(block_text):
      for ident in _GN_IDENT_RE.findall(rhs):
        if ident in var_lists and ident not in seen_vars:
          seen_vars.add(ident)
          extra_chunks.append(var_lists[ident])
    if extra_chunks:
      block_text = block_text + '\n' + '\n'.join(extra_chunks)
    blocks.append((target_name, block_text))
  return blocks


def resolve_gn_target(
  repo_root: pathlib.Path,
  rel_path: str,
  build_cache: dict[pathlib.Path, list[tuple[str, str]]],
) -> str:
  """Resolves the enclosing android_resources GN target, or '' if unresolved."""
  if rel_path.startswith(icon_utils.CANONICAL_ICON_DIR + '/'):
    return '//components/browser_ui/icons/android:java_resources'
  if rel_path.startswith(icon_utils.UI_ICONS_DIR + '/'):
    return '//ui/android:ui_icons_resources'

  fpath = repo_root / rel_path
  abs_gn_path = f'//{rel_path}'
  for parent in fpath.parents:
    if parent == repo_root.parent:
      break
    build_gn = parent / 'BUILD.gn'
    if build_gn.is_file():
      if build_gn not in build_cache:
        build_cache[build_gn] = _parse_build_gn_resources(build_gn, repo_root)
      blocks = build_cache[build_gn]
      sub_rel = fpath.relative_to(parent).as_posix()
      gn_dir = parent.relative_to(repo_root).as_posix()
      gn_prefix = '//' if gn_dir == '.' else f'//{gn_dir}'
      for target_name, block_text in blocks:
        if f'"{sub_rel}"' in block_text or f'"{abs_gn_path}"' in block_text:
          return f'{gn_prefix}:{target_name}'
    if parent == repo_root:
      break
  return ''


def _extract_density_label(folder_name: str) -> str:
  parts = folder_name.split('-')[1:]
  for bucket in ('xxxhdpi', 'xxhdpi', 'xhdpi', 'hdpi', 'mdpi', 'nodpi'):
    if bucket in parts:
      return bucket
  return 'default'


def _density_rank(folder_name: str) -> tuple[int, int, int]:
  parts = folder_name.split('-')
  label = _extract_density_label(folder_name)
  is_night = 1 if 'night' in parts else 0
  is_ldrtl = 1 if 'ldrtl' in parts else 0
  return (is_night, is_ldrtl, _DENSITY_PRIORITY.index(label))


def _validate_http_url(url: str, flag_name: str) -> str:
  """Ensures non-empty URLs/templates use http(s):// schemes."""
  clean = (url or '').strip()
  if not clean:
    return ''
  if not clean.startswith(('https://', 'http://')):
    raise ValueError(
      f'{flag_name} must start with https:// or http:// (got "{clean}").'
    )
  return clean


def _run_git(repo_root: pathlib.Path, *args: str) -> Optional[str]:
  try:
    result = subprocess.run(
      ['git', '-C', str(repo_root), *args],
      capture_output=True,
      text=True,
      check=False,
      timeout=5,
    )
    if result.returncode == 0:
      out = result.stdout.strip()
      return out or None
  except (OSError, subprocess.SubprocessError):
    pass
  return None


def _get_git_commit_info(repo_root: pathlib.Path) -> Optional[GitCommitInfo]:
  """Resolves upstream base commit info so crrev.com links stay valid."""
  head_full = _run_git(repo_root, 'rev-parse', 'HEAD')
  if not head_full:
    return None

  base_full = _run_git(repo_root, 'merge-base', 'HEAD', 'origin/main')
  if base_full and base_full != head_full:
    ahead_str = _run_git(repo_root, 'rev-list', '--count', f'{base_full}..HEAD')
    ahead = int(ahead_str) if ahead_str and ahead_str.isdigit() else 0
    if ahead > 0:
      return GitCommitInfo(
        short_sha=base_full[:12],
        full_sha=base_full,
        local_commits=ahead,
      )

  return GitCommitInfo(
    short_sha=head_full[:12],
    full_sha=head_full,
    local_commits=0,
  )


def _collect_png_entries(
  repo_root: pathlib.Path,
  *,
  start_id: int,
  roots: Optional[tuple[str, ...]],
  symbol_url_template: str,
  codesearch_url_template: str,
  badges: dict[str, list[str]],
  build_cache: dict[pathlib.Path, list[tuple[str, str]]],
  known_symbols: Optional[set[str]] = None,
) -> list[dict[str, Any]]:
  """Groups density-bucketed drawable PNGs into logical gallery entries."""
  png_files = icon_utils.find_android_png_files(repo_root, roots=roots)
  grouped: dict[tuple[str, str], list[pathlib.Path]] = defaultdict(list)
  for fpath in png_files:
    res_dir = fpath.parent.parent.relative_to(repo_root).as_posix()
    grouped[(res_dir, fpath.stem)].append(fpath)

  entries: list[dict[str, Any]] = []
  next_id = start_id
  for (res_dir, stem), variants in sorted(grouped.items()):
    variants_sorted = sorted(
      variants, key=lambda p: _density_rank(p.parent.name)
    )
    # Pick the highest-resolution readable variant under _MAX_EMBED_PNG_BYTES.
    # If every variant exceeds the cap, omit inline base64 data instead of
    # bloating the HTML (still reading the 24-byte IHDR header for dimensions).
    chosen: Optional[pathlib.Path] = None
    chosen_bytes: Optional[bytes] = None
    header_dims: Optional[tuple[int, int]] = None
    for candidate in variants_sorted:
      try:
        size_bytes = candidate.stat().st_size
      except OSError:
        continue
      if chosen is None:
        chosen = candidate
        try:
          with open(candidate, 'rb') as f_hdr:
            header_dims = icon_utils.parse_png_dimensions(f_hdr.read(24))
        except OSError:
          pass
      if size_bytes <= _MAX_EMBED_PNG_BYTES:
        try:
          chosen_bytes = candidate.read_bytes()
          chosen = candidate
          break
        except OSError:
          continue
    if chosen is None:
      continue

    rel_path = chosen.relative_to(repo_root).as_posix()
    dims = (
      icon_utils.parse_png_dimensions(chosen_bytes)
      if chosen_bytes is not None
      else header_dims
    )
    density_label = _extract_density_label(chosen.parent.name)
    scale = _DENSITY_SCALES.get(density_label)
    if dims and scale is not None:
      width_dp = round(dims[0] / scale, 1)
      height_dp = round(dims[1] / scale, 1)
    else:
      width_dp = None
      height_dp = None

    if chosen_bytes is not None:
      b64 = base64.b64encode(chosen_bytes).decode('ascii')
      img_data_uri = f'data:image/png;base64,{b64}'
    else:
      img_data_uri = ''

    density_files = []
    densities_seen: list[str] = []
    for vp in sorted(variants, key=lambda p: (p.parent.name, p.name)):
      v_rel = vp.relative_to(repo_root).as_posix()
      d_label = _extract_density_label(vp.parent.name)
      if d_label not in densities_seen:
        densities_seen.append(d_label)
      density_files.append(
        {
          'density': vp.parent.name,
          'path': v_rel,
          'codeSearchUrl': (
            codesearch_url_template.format(
              path=urllib.parse.quote(v_rel, safe='/')
            )
            if codesearch_url_template
            else ''
          ),
        }
      )

    symbol_name = icon_utils.infer_symbol_name(
      stem, known_symbols=known_symbols
    )
    symbol_url = (
      symbol_url_template.format(name=urllib.parse.quote(symbol_name, safe=''))
      if symbol_name and symbol_url_template
      else ''
    )
    cs_url = (
      codesearch_url_template.format(
        path=urllib.parse.quote(rel_path, safe='/')
      )
      if codesearch_url_template
      else ''
    )
    gn_target = resolve_gn_target(repo_root, rel_path, build_cache)
    extra_badges: list[str] = []
    for vp in variants:
      v_rel = vp.relative_to(repo_root).as_posix()
      for b in badges.get(v_rel, []):
        if b not in extra_badges:
          extra_badges.append(b)

    entries.append(
      {
        'id': next_id,
        'assetType': 'png',
        'name': stem,
        'path': rel_path,
        'resDir': res_dir,
        'gnTarget': gn_target,
        'section': 'raster_png',
        'locationGroup': icon_utils.classify_location(rel_path),
        'area': _area_bucket(rel_path),
        'category': 'raster-png',
        'style': 'raster',
        'widthDp': width_dp,
        'heightDp': height_dp,
        'pixelWidth': dims[0] if dims else None,
        'pixelHeight': dims[1] if dims else None,
        'viewportWidth': None,
        'viewportHeight': None,
        'autoMirrored': False,
        'rootTint': None,
        'isNight': all('night' in p.parent.name.split('-') for p in variants),
        'isLarge': False,
        'symbolName': symbol_name,
        'symbolUrl': symbol_url,
        'codeSearchUrl': cs_url,
        'fingerprint': None,
        'duplicates': [],
        'metadata': None,
        'badges': extra_badges,
        'unresolvedColors': [],
        'densities': densities_seen,
        'densityFiles': density_files,
        'imgDataUri': img_data_uri,
        'svg': '',
        'xml': '',
      }
    )
    next_id += 1

  return entries


def collect_gallery_entries(
  repo_root: pathlib.Path,
  *,
  roots: Optional[tuple[str, ...]] = None,
  symbol_url_template: str = DEFAULT_SYMBOL_URL_TEMPLATE,
  codesearch_url_template: str = DEFAULT_CODESEARCH_URL_TEMPLATE,
  badges_map: Optional[dict[str, list[str]]] = None,
) -> list[dict[str, Any]]:
  """Scans Android <vector> XMLs and logical drawable PNGs."""
  resolver = icon_utils.ColorResolver.from_repo(repo_root, roots=roots)
  dimen_resolver = icon_utils.DimenResolver.from_repo(repo_root, roots=roots)
  loaded_symbols = icon_utils.load_valid_symbol_names(repo_root)
  known_symbols = loaded_symbols or None
  files = icon_utils.find_android_vector_files(repo_root, roots=roots)
  badges = badges_map or {}
  build_cache: dict[pathlib.Path, list[tuple[str, str]]] = {}

  entries: list[dict[str, Any]] = []
  fp_to_paths: dict[str, list[str]] = defaultdict(list)
  next_id = 0

  for fpath in files:
    rel_path = fpath.relative_to(repo_root).as_posix()
    try:
      xml_text = fpath.read_text(encoding='utf-8', errors='replace')
    except OSError:
      continue
    info = icon_utils.inspect_vector_xml(
      rel_path, xml_text, dimen_resolver=dimen_resolver
    )
    if info is None:
      continue
    unresolved_colors: set[str] = set()
    svg = icon_utils.vector_xml_to_svg(
      xml_text,
      svg_id_prefix=f'i{next_id}',
      color_resolver=resolver,
      unresolved_colors=unresolved_colors,
    )
    if svg is None:
      continue

    if info.fingerprint and not info.is_large:
      fp_to_paths[info.fingerprint].append(rel_path)

    if info.metadata and info.metadata.name:
      symbol_name = info.metadata.name
    elif info.is_large or info.category in ('multi-color', 'fixed-color'):
      symbol_name = None
    else:
      symbol_name = icon_utils.infer_symbol_name(
        info.resource_name, info.metadata, known_symbols=known_symbols
      )
    symbol_url = (
      symbol_url_template.format(name=urllib.parse.quote(symbol_name, safe=''))
      if symbol_name and symbol_url_template
      else ''
    )
    cs_url = (
      codesearch_url_template.format(
        path=urllib.parse.quote(rel_path, safe='/')
      )
      if codesearch_url_template
      else ''
    )
    gn_target = resolve_gn_target(repo_root, rel_path, build_cache)

    section = 'large' if info.is_large else info.location_group
    meta_dict = (
      {
        'name': info.metadata.name,
        'style': info.metadata.style,
        'wght': info.metadata.wght,
        'opsz': info.metadata.opsz,
        'fill': info.metadata.fill,
        'multiColor': info.metadata.multi_color,
        'fixedColor': info.metadata.fixed_color,
      }
      if info.metadata
      else None
    )

    entries.append(
      {
        'id': next_id,
        'assetType': 'vector',
        'name': info.resource_name,
        'path': rel_path,
        'gnTarget': gn_target,
        'section': section,
        'locationGroup': info.location_group,
        'area': _area_bucket(rel_path),
        'category': info.category,
        'style': (
          info.metadata.style
          if info.metadata and info.metadata.style
          else 'untagged'
        ),
        'widthDp': info.width_dp,
        'heightDp': info.height_dp,
        'viewportWidth': info.viewport_width,
        'viewportHeight': info.viewport_height,
        'autoMirrored': info.auto_mirrored,
        'rootTint': info.root_tint,
        'isNight': info.is_night,
        'isLarge': info.is_large,
        'symbolName': symbol_name,
        'symbolUrl': symbol_url,
        'codeSearchUrl': cs_url,
        'fingerprint': info.fingerprint,
        'duplicates': [],
        'metadata': meta_dict,
        'badges': list(badges.get(rel_path, [])),
        'unresolvedColors': sorted(unresolved_colors),
        'densities': [],
        'densityFiles': [],
        'imgDataUri': '',
        'svg': svg,
        'xml': xml_text,
      }
    )
    next_id += 1

  # Populate duplicate siblings for non-large icons in multi-file clusters.
  for entry in entries:
    fp = entry['fingerprint']
    if not entry['isLarge'] and fp and len(fp_to_paths[fp]) > 1:
      entry['duplicates'] = [p for p in fp_to_paths[fp] if p != entry['path']]

  png_entries = _collect_png_entries(
    repo_root,
    start_id=next_id,
    roots=roots,
    symbol_url_template=symbol_url_template,
    codesearch_url_template=codesearch_url_template,
    badges=badges,
    build_cache=build_cache,
    known_symbols=known_symbols,
  )
  entries.extend(png_entries)
  entries.sort(key=lambda e: (e['section'], e['name'], e['path']))
  return entries


def _safe_json_for_script(data: Any) -> str:
  """Serializes JSON safe to embed inside an HTML <script> tag."""
  raw = json.dumps(data, ensure_ascii=False, separators=(',', ':'))
  return raw.replace('</', '\\u003c/').replace('<!--', '\\u003c!--')


def render_gallery_html(
  entries: list[dict[str, Any]],
  *,
  generated_at: Optional[str] = None,
  generated_at_iso: Optional[str] = None,
  commit_info: Optional[GitCommitInfo] = None,
  commit_url_template: str = DEFAULT_COMMIT_URL_TEMPLATE,
  icons_catalog_url: str = DEFAULT_ICONS_CATALOG_URL,
  icons_catalog_label: str = DEFAULT_ICONS_CATALOG_LABEL,
  skill_code_search_url: str = '',
) -> str:
  """Renders the self-contained HTML gallery from static template assets."""
  now_utc = datetime.datetime.now(datetime.timezone.utc)
  timestamp_utc = generated_at or now_utc.strftime('%Y-%m-%d %H:%M UTC')
  timestamp_iso = generated_at_iso or now_utc.strftime('%Y-%m-%dT%H:%M:%SZ')

  vectors = [e for e in entries if e.get('assetType', 'vector') == 'vector']
  non_large = [e for e in vectors if not e['isLarge']]
  pngs = [e for e in entries if e.get('assetType') == 'png']
  dup_clusters = len(
    {
      e['fingerprint']
      for e in non_large
      if e['fingerprint'] and e['duplicates']
    }
  )
  commit_short = commit_info.short_sha if commit_info else None
  commit_url = (
    commit_url_template.format(
      commit=urllib.parse.quote(commit_info.full_sha, safe='')
    )
    if commit_info and commit_url_template
    else ''
  )
  stats = {
    'total': len(vectors),
    'canonical': sum(1 for e in vectors if e['section'] == 'canonical'),
    'uiIcons': sum(1 for e in vectors if e['section'] == 'ui_icons'),
    'outside': sum(1 for e in vectors if e['section'] == 'outside_canonical'),
    'large': sum(1 for e in vectors if e['section'] == 'large'),
    'rasterPngs': len(pngs),
    'rasterPngFiles': sum(len(e.get('densityFiles', [])) for e in pngs),
    'legacyTint': sum(1 for e in non_large if e['category'] == 'legacy-tint'),
    'viewport24': sum(1 for e in non_large if e['viewportWidth'] == 24),
    'untagged': sum(1 for e in non_large if e['style'] == 'untagged'),
    'duplicateClusters': dup_clusters,
    'generatedAt': timestamp_utc,
    'generatedAtIso': timestamp_iso,
    'commit': commit_short,
    'commitUrl': commit_url,
    'localCommits': commit_info.local_commits if commit_info else 0,
    'iconsCatalogUrl': icons_catalog_url,
    'iconsCatalogLabel': icons_catalog_label,
    'skillCodeSearchUrl': skill_code_search_url,
  }

  payload_json = _safe_json_for_script({'stats': stats, 'icons': entries})
  html_tmpl = (_STATIC_DIR / 'gallery.html').read_text(encoding='utf-8')
  css_text = (_STATIC_DIR / 'gallery.css').read_text(encoding='utf-8')
  js_text = (_STATIC_DIR / 'gallery.js').read_text(encoding='utf-8')

  replacements = {
    '__GALLERY_CSS__': css_text,
    '__GALLERY_PAYLOAD__': payload_json,
    '__GALLERY_JS__': js_text,
  }
  return _GALLERY_PLACEHOLDER_RE.sub(
    lambda m: replacements[m.group(0)], html_tmpl
  )


def main(argv: Optional[Sequence[str]] = None) -> int:
  parser = argparse.ArgumentParser(
    description='Generate a local self-contained HTML Android icon gallery.'
  )
  parser.add_argument(
    '-o',
    '--output',
    default='android_icon_gallery.html',
    help='Output HTML file path (default: ./android_icon_gallery.html).',
  )
  parser.add_argument(
    '--repo-root',
    help='Override Chromium src/ root path.',
  )
  parser.add_argument(
    '--roots',
    nargs='+',
    default=None,
    help=(
      'Repo-relative directories to scan (default: chrome components ui '
      'content).'
    ),
  )
  parser.add_argument(
    '--symbol-url-template',
    default=DEFAULT_SYMBOL_URL_TEMPLATE,
    help='URL template for Google Symbols links ({name} placeholder).',
  )
  parser.add_argument(
    '--icons-catalog-url',
    default=DEFAULT_ICONS_CATALOG_URL,
    help='Catalog URL linked in the Add New Icon dialog.',
  )
  parser.add_argument(
    '--icons-catalog-label',
    default=DEFAULT_ICONS_CATALOG_LABEL,
    help='Display label for --icons-catalog-url.',
  )
  parser.add_argument(
    '--codesearch-url-template',
    default=DEFAULT_CODESEARCH_URL_TEMPLATE,
    help='URL template for Code Search links ({path} placeholder).',
  )
  parser.add_argument(
    '--commit-url-template',
    default=DEFAULT_COMMIT_URL_TEMPLATE,
    help='URL template for commit links ({commit} placeholder).',
  )
  parser.add_argument(
    '--badges-json',
    help='Optional JSON file mapping repo-relative paths to badge lists.',
  )
  parser.add_argument(
    '--commit',
    default=None,
    help='Override the git commit SHA displayed in the gallery header.',
  )

  args = parser.parse_args(argv)
  try:
    symbol_url_template = _validate_http_url(
      args.symbol_url_template, '--symbol-url-template'
    )
    icons_catalog_url = _validate_http_url(
      args.icons_catalog_url, '--icons-catalog-url'
    )
    codesearch_url_template = _validate_http_url(
      args.codesearch_url_template, '--codesearch-url-template'
    )
    commit_url_template = _validate_http_url(
      args.commit_url_template, '--commit-url-template'
    )
  except ValueError as exc:
    parser.error(str(exc))

  repo_root = (
    pathlib.Path(args.repo_root).resolve()
    if args.repo_root
    else icon_utils.find_repo_root()
  )

  badges_map: Optional[dict[str, list[str]]] = None
  if args.badges_json:
    badges_map = json.loads(
      pathlib.Path(args.badges_json).read_text(encoding='utf-8')
    )

  if args.commit is not None:
    commit_info = (
      GitCommitInfo(short_sha=args.commit[:12], full_sha=args.commit)
      if args.commit
      else None
    )
  else:
    commit_info = _get_git_commit_info(repo_root)

  entries = collect_gallery_entries(
    repo_root,
    roots=tuple(args.roots) if args.roots else None,
    symbol_url_template=symbol_url_template,
    codesearch_url_template=codesearch_url_template,
    badges_map=badges_map,
  )
  skill_cs_url = (
    codesearch_url_template.format(
      path=urllib.parse.quote(_ADD_ICON_SKILL_PATH, safe='/')
    )
    if codesearch_url_template and (repo_root / _ADD_ICON_SKILL_PATH).is_file()
    else ''
  )
  html = render_gallery_html(
    entries,
    commit_info=commit_info,
    commit_url_template=commit_url_template,
    icons_catalog_url=icons_catalog_url,
    icons_catalog_label=args.icons_catalog_label,
    skill_code_search_url=skill_cs_url,
  )
  out_path = pathlib.Path(args.output)
  out_path.parent.mkdir(parents=True, exist_ok=True)
  with open(out_path, 'w', encoding='utf-8', newline='\n') as f:
    f.write(html)
  print(f'Wrote {len(entries)} entries to {out_path}')
  return 0


if __name__ == '__main__':
  sys.exit(main())
