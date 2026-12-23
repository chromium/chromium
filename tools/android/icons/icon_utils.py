# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Shared utilities for Android VectorDrawable icon tooling and presubmits.

Note: This is an AI-generated developer tool (not shipped production code);
always verify produced output.
"""

from collections import defaultdict
import dataclasses
import hashlib
import json
import os
import pathlib
import re
import struct
from typing import Optional
import xml.etree.ElementTree as ET
from xml.sax.saxutils import escape as xml_escape

ANDROID_NS = 'http://schemas.android.com/apk/res/android'
AAPT_NS = 'http://schemas.android.com/aapt'
TOOLS_NS = 'http://schemas.android.com/tools'
APP_NS = 'http://schemas.android.com/apk/res-auto'

CANONICAL_ICON_DIR = 'components/browser_ui/icons/android'
UI_ICONS_DIR = 'ui/android/java/res_icons'

MONOCHROME_FILL_COLOR = '@macro/default_icon_color'
NOTIFICATION_FILL_COLOR = '@android:color/white'
DEFAULT_ICON_MAX_DP = 48.0

VALID_STYLES = ('gm2', 'gm3', 'gs2', 'custom')

METADATA_COMMENT_RE = re.compile(r'<!--\s*icon:\s*(.*?)\s*-->', re.DOTALL)
_DP_RE = re.compile(r'^\s*(\d+(?:\.\d+)?)\s*(?:dp|dip|px)?\s*$')
_FLOAT_RE = re.compile(r'[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?')
_TRANSPARENT_COLORS = frozenset(
  {
    '@android:color/transparent',
    'transparent',
    'none',
    '#0000',
    '#00000000',
  }
)
_WHITE_COLORS = frozenset(
  {
    '#fff',
    '#ffffff',
    '#ffffffff',
    '@android:color/white',
    '@color/baseline_neutral_100',
    '@color/modern_white',
  }
)
_CURRENT_COLOR_REFS = frozenset(
  {
    '@macro/default_icon_color',
    '?attr/colorControlNormal',
    '?android:attr/colorControlNormal',
    '?attr/colorOnSurface',
    '@color/default_icon_color_tint_list',
    '@color/default_icon_color_baseline',
  }
)
_SECONDARY_COLOR_REFS = frozenset(
  {
    '@macro/default_icon_color_secondary',
    '@macro/default_control_color_normal',
    '?attr/colorOnSurfaceVariant',
    '@color/default_icon_color_secondary_tint_list',
    '@color/default_icon_color_secondary_baseline',
  }
)
_INVERSE_COLOR_REFS = frozenset(
  {
    '@macro/default_icon_color_inverse',
    '?attr/colorOnSurfaceInverse',
  }
)
_ACCENT_COLOR_REFS = frozenset(
  {
    '@macro/default_icon_color_accent1',
    '@macro/default_control_color_active',
    '?attr/colorPrimary',
    '@color/default_icon_color_accent1_tint_list',
    '@color/default_icon_color_accent1_baseline',
  }
)
_M3_ATTR_TO_CSS: dict[str, str] = {
  '?attr/colorControlNormal': 'currentColor',
  '?android:attr/colorControlNormal': 'currentColor',
  '?attr/colorOnSurface': 'currentColor',
  '?attr/colorOnSurfaceVariant': (
    'var(--md-sys-color-on-surface-variant, currentColor)'
  ),
  '?attr/colorOnSurfaceInverse': (
    'var(--md-sys-color-inverse-on-surface, currentColor)'
  ),
  '?attr/colorPrimary': 'var(--md-sys-color-primary, #0b57d0)',
  '?attr/colorOnPrimary': 'var(--md-sys-color-on-primary, #ffffff)',
  '?attr/colorPrimaryContainer': (
    'var(--md-sys-color-primary-container, #d3e3fd)'
  ),
  '?attr/colorOnPrimaryContainer': (
    'var(--md-sys-color-on-primary-container, #041e49)'
  ),
  '?attr/colorPrimaryInverse': ('var(--md-sys-color-inverse-primary, #a8c7fa)'),
  '?attr/colorSecondary': 'var(--md-sys-color-secondary, #535f70)',
  '?attr/colorOnSecondary': 'var(--md-sys-color-on-secondary, #ffffff)',
  '?attr/colorSecondaryContainer': (
    'var(--md-sys-color-secondary-container, #d9e3f8)'
  ),
  '?attr/colorOnSecondaryContainer': (
    'var(--md-sys-color-on-secondary-container, #132136)'
  ),
  '?attr/colorTertiary': 'var(--md-sys-color-tertiary, #146c2e)',
  '?attr/colorOnTertiary': 'var(--md-sys-color-on-tertiary, #ffffff)',
  '?attr/colorTertiaryContainer': (
    'var(--md-sys-color-tertiary-container, #c4eed0)'
  ),
  '?attr/colorOnTertiaryContainer': (
    'var(--md-sys-color-on-tertiary-container, #072711)'
  ),
  '?attr/colorSurface': 'var(--md-sys-color-surface, #fafbff)',
  '?android:attr/colorBackground': 'var(--md-sys-color-surface, #fafbff)',
  '?attr/colorSurfaceBright': (
    'var(--md-sys-color-surface-container-lowest, #ffffff)'
  ),
  '?attr/colorSurfaceContainerLowest': (
    'var(--md-sys-color-surface-container-lowest, #ffffff)'
  ),
  '?attr/colorSurfaceContainerLow': (
    'var(--md-sys-color-surface-container-low, #f3f6fc)'
  ),
  '?attr/colorSurfaceContainer': (
    'var(--md-sys-color-surface-container, #edf2fa)'
  ),
  '?attr/colorSurfaceContainerHigh': (
    'var(--md-sys-color-surface-container-high, #e3eaf5)'
  ),
  '?attr/colorSurfaceContainerHighest': (
    'var(--md-sys-color-surface-container-highest, #d8e1f0)'
  ),
  '?attr/colorOutline': 'var(--md-sys-color-outline, #747775)',
  '?attr/colorOutlineVariant': ('var(--md-sys-color-outline-variant, #c4cad6)'),
  '?attr/colorError': 'var(--md-sys-color-error, #b3261e)',
  '?attr/colorOnError': 'var(--md-sys-color-on-error, #ffffff)',
  '?attr/colorErrorContainer': ('var(--md-sys-color-error-container, #f9dedc)'),
  '?attr/colorOnErrorContainer': (
    'var(--md-sys-color-on-error-container, #410e0b)'
  ),
}
_NEUTRAL_MONOCHROME_COLORS = (
  _WHITE_COLORS
  | {
    '#000',
    '#000000',
    '#ff000000',
    '@android:color/black',
  }
  | {c.lower() for c in _CURRENT_COLOR_REFS}
  | {c.lower() for c in _SECONDARY_COLOR_REFS}
  | {c.lower() for c in _INVERSE_COLOR_REFS}
)

# Number of numeric arguments expected per SVG path command.
_CMD_ARG_COUNTS = {
  'M': 2,
  'm': 2,
  'L': 2,
  'l': 2,
  'H': 1,
  'h': 1,
  'V': 1,
  'v': 1,
  'C': 6,
  'c': 6,
  'S': 4,
  's': 4,
  'Q': 4,
  'q': 4,
  'T': 2,
  't': 2,
  'A': 7,
  'a': 7,
  'Z': 0,
  'z': 0,
}

# Default scan roots relative to Chromium src/.
DEFAULT_SCAN_ROOTS = ('chrome', 'components', 'ui', 'content')
_SKIP_SCAN_DIRS = frozenset(
  {
    '.git',
    'out',
    'build',
    'third_party',
    'node_modules',
    '__pycache__',
    'javatests',
    'junit',
    'test',
    'tests',
    'testdata',
  }
)


def find_repo_root(start_path: Optional[pathlib.Path] = None) -> pathlib.Path:
  """Locates the Chromium src/ root directory."""
  current = (start_path or pathlib.Path(__file__)).resolve()
  if current.is_file():
    current = current.parent
  for parent in (current, *current.parents):
    if (parent / 'DEPS').is_file() and (parent / 'components').is_dir():
      return parent
  return pathlib.Path(__file__).resolve().parents[3]


def _android_attr(name: str) -> str:
  return f'{{{ANDROID_NS}}}{name}'


def _local_tag(tag: object) -> str:
  if not isinstance(tag, str):
    return ''
  return tag.rsplit('}', 1)[-1]


def _is_android_res_dir(name: str) -> bool:
  """Returns True if directory name is an Android res* / *_res folder."""
  return (
    name == 'res' or name.startswith(('res_', 'res-')) or name.endswith('_res')
  )


def attr_escape(value: str) -> str:
  """Escapes XML/SVG attribute text including double and single quotes."""
  return xml_escape(value, {'"': '&quot;', "'": '&#x27;'})


def safe_float(value: Optional[str], default: float = 0.0) -> float:
  """Parses a float attribute safely, falling back to default on failure."""
  if value is None:
    return default
  try:
    return float(value.strip())
  except ValueError:
    return default


def is_transparent_color(value: Optional[str]) -> bool:
  """Returns True if an Android color attribute represents transparency."""
  if not value:
    return True
  return value.strip().lower() in _TRANSPARENT_COLORS


def fmt_num(val: float, precision: int = 3) -> str:
  """Formats a float cleanly without trailing zeros or -0."""
  rounded = round(val, precision)
  if abs(rounded) < 10 ** (-precision):
    return '0'
  if float(rounded).is_integer():
    return str(int(rounded))
  text = f'{rounded:.{precision}f}'.rstrip('0').rstrip('.')
  return '0' if text == '-0' else text


def parse_dp(value: Optional[str]) -> Optional[float]:
  """Parses a dp/dip/px dimension string into a float, or None if indirect."""
  if not value:
    return None
  match = _DP_RE.match(value)
  return float(match.group(1)) if match else None


class DimenResolver:
  """Resolves @dimen/* references to dp floats from Android dimens.xml files."""

  def __init__(self, dimen_map: Optional[dict[str, str]] = None):
    self._dimens: dict[str, str] = dict(dimen_map or {})

  @classmethod
  def from_repo(
    cls,
    repo_root: pathlib.Path,
    roots: Optional[tuple[str, ...]] = None,
  ) -> 'DimenResolver':
    scan_roots = roots or DEFAULT_SCAN_ROOTS
    dimens: dict[str, str] = {}
    for rel_root in scan_roots:
      base = repo_root / rel_root
      if not base.is_dir():
        continue
      for dirpath, dirnames, filenames in os.walk(base):
        dirnames[:] = sorted(
          d
          for d in dirnames
          if d not in _SKIP_SCAN_DIRS and not d.startswith('.')
        )
        folder = os.path.basename(dirpath)
        if not (folder == 'values' or folder.startswith('values-')):
          continue
        parent_name = os.path.basename(os.path.dirname(dirpath))
        if not _is_android_res_dir(parent_name):
          continue
        for fname in sorted(filenames):
          if not fname.endswith('.xml') or 'dimen' not in fname:
            continue
          fpath = pathlib.Path(dirpath) / fname
          try:
            root = ET.parse(fpath).getroot()
          except (ET.ParseError, OSError):
            continue
          for child in root:
            if (
              _local_tag(child.tag) == 'dimen'
              and child.get('name')
              and child.text
            ):
              # Prefer base values/ over qualified values-* if already loaded.
              dimens.setdefault(child.get('name'), child.text.strip())
    return cls(dimens)

  def resolve_dp(self, value: Optional[str], depth: int = 0) -> Optional[float]:
    if not value:
      return None
    direct = parse_dp(value)
    if direct is not None:
      return direct
    raw = value.strip()
    if raw.startswith('@dimen/') and depth < 5:
      target = self._dimens.get(raw[len('@dimen/') :])
      if target:
        return self.resolve_dp(target, depth=depth + 1)
    return None


def is_large_vector(
  root: ET.Element,
  dimen_resolver: Optional[DimenResolver] = None,
) -> bool:
  """Returns True if a <vector> exceeds icon size (> 48dp)."""
  raw_w = root.get(_android_attr('width'))
  raw_h = root.get(_android_attr('height'))
  if dimen_resolver is not None:
    width_dp = dimen_resolver.resolve_dp(raw_w)
    height_dp = dimen_resolver.resolve_dp(raw_h)
  else:
    width_dp = parse_dp(raw_w)
    height_dp = parse_dp(raw_h)

  if max(width_dp or 0.0, height_dp or 0.0) > DEFAULT_ICON_MAX_DP:
    return True

  # If width/height are unresolved @dimen/* refs, treat clearly non-square
  # viewports (e.g. 348x150 banners/illustrations) as large vectors.
  has_unresolved_dimen = (
    width_dp is None and bool(raw_w and raw_w.strip().startswith('@dimen/'))
  ) or (
    height_dp is None and bool(raw_h and raw_h.strip().startswith('@dimen/'))
  )
  if has_unresolved_dimen:
    vw = safe_float(root.get(_android_attr('viewportWidth')), 0.0)
    vh = safe_float(root.get(_android_attr('viewportHeight')), 0.0)
    if vw > 0 and vh > 0 and abs(vw - vh) > 1.0:
      return True
  return False


@dataclasses.dataclass(frozen=True)
class IconMetadata:
  """Parsed provenance metadata from an `<!-- icon: ... -->` comment."""

  name: Optional[str] = None
  style: Optional[str] = None
  wght: Optional[int] = None
  opsz: Optional[int] = None
  fill: Optional[int] = None
  rond: Optional[int] = None
  multi_color: bool = False
  fixed_color: bool = False
  raw: Optional[str] = None


def parse_icon_metadata(xml_text: str) -> Optional[IconMetadata]:
  """Extracts structured metadata from an `<!-- icon: ... -->` XML comment."""
  match = METADATA_COMMENT_RE.search(xml_text)
  if not match:
    return None
  body = match.group(1).strip()
  name: Optional[str] = None
  style: Optional[str] = None
  wght: Optional[int] = None
  opsz: Optional[int] = None
  fill: Optional[int] = None
  rond: Optional[int] = None
  multi_color = False
  fixed_color = False

  for token in body.split():
    if token == 'multi-color':
      multi_color = True
      continue
    if token == 'fixed-color':
      fixed_color = True
      continue
    if '=' not in token:
      continue
    key, value = token.split('=', 1)
    key = key.strip().lower()
    value = value.strip()
    if key == 'name':
      name = value
    elif key == 'style':
      style = value.lower()
    elif key == 'wght' and value.isdigit():
      wght = int(value)
    elif key == 'opsz' and value.isdigit():
      opsz = int(value)
    elif key == 'fill' and value in ('0', '1'):
      fill = int(value)
    elif key == 'rond' and value.isdigit():
      rond = int(value)

  return IconMetadata(
    name=name,
    style=style,
    wght=wght,
    opsz=opsz,
    fill=fill,
    rond=rond,
    multi_color=multi_color,
    fixed_color=fixed_color,
    raw=body,
  )


def format_icon_metadata(meta: IconMetadata) -> str:
  """Formats an IconMetadata instance into a canonical XML comment."""
  parts: list[str] = []
  if meta.multi_color:
    parts.append('multi-color')
  if meta.fixed_color:
    parts.append('fixed-color')
  if meta.name:
    if '--' in meta.name or any(ch.isspace() for ch in meta.name):
      raise ValueError(f'Invalid icon metadata name "{meta.name}".')
    parts.append(f'name={meta.name}')
  if meta.style:
    parts.append(f'style={meta.style}')
  if meta.wght is not None:
    parts.append(f'wght={meta.wght}')
  if meta.opsz is not None:
    parts.append(f'opsz={meta.opsz}')
  if meta.fill is not None:
    parts.append(f'fill={meta.fill}')
  if meta.rond is not None:
    parts.append(f'rond={meta.rond}')
  if not parts:
    raise ValueError('IconMetadata has no fields to format.')
  return f'<!-- icon: {" ".join(parts)} -->'


def tokenize_path_data(path_data: str) -> list[tuple[str, list[float]]]:
  """Parses SVG/VectorDrawable pathData into (command, args) tuples.

  Handles implicit repeated commands (M->L, m->l), concatenated numbers
  (e.g. `-1.5.5`), exponential notation, and compact arc flags
  (`a5,5 0 0110,0`).
  """
  commands: list[tuple[str, list[float]]] = []
  n = len(path_data)
  i = 0
  current_cmd: Optional[str] = None

  def skip_sep() -> None:
    nonlocal i
    while i < n and path_data[i] in ' \t\r\n,':
      i += 1

  def read_number() -> float:
    nonlocal i
    skip_sep()
    match = _FLOAT_RE.match(path_data, i)
    if not match:
      raise ValueError(
        f'Expected number at index {i} in pathData: {path_data[i : i + 20]!r}'
      )
    i = match.end()
    return float(match.group(0))

  def read_flag() -> float:
    nonlocal i
    skip_sep()
    if i < n and path_data[i] in ('0', '1'):
      val = float(int(path_data[i]))
      i += 1
      return val
    raise ValueError(
      f'Expected arc flag (0 or 1) at index {i} in pathData: '
      f'{path_data[i : i + 20]!r}'
    )

  while i < n:
    skip_sep()
    if i >= n:
      break
    ch = path_data[i]
    if ch in _CMD_ARG_COUNTS:
      current_cmd = ch
      i += 1
    elif current_cmd is None or current_cmd in ('Z', 'z'):
      raise ValueError(
        f'Expected path command, got {ch!r} at index {i} in pathData.'
      )
    else:
      # Implicit repeat of previous command; M repeats as L, m repeats as l.
      if current_cmd == 'M':
        current_cmd = 'L'
      elif current_cmd == 'm':
        current_cmd = 'l'

    arg_count = _CMD_ARG_COUNTS[current_cmd]
    if arg_count == 0:
      commands.append((current_cmd, []))
      continue

    args: list[float] = []
    if current_cmd in ('A', 'a'):
      args.append(read_number())  # rx
      args.append(read_number())  # ry
      args.append(read_number())  # x-axis-rotation
      args.append(read_flag())  # large-arc-flag
      args.append(read_flag())  # sweep-flag
      args.append(read_number())  # x
      args.append(read_number())  # y
    else:
      for _ in range(arg_count):
        args.append(read_number())
    commands.append((current_cmd, args))

  return commands


def translate_path_data(
  path_data: str, dx: float, dy: float, precision: int = 3
) -> str:
  """Translates SVG pathData by (dx, dy) while preserving command types."""
  if dx == 0 and dy == 0:
    return path_data.strip()

  commands = tokenize_path_data(path_data)
  parts: list[str] = []
  for idx, (cmd, args) in enumerate(commands):
    shifted = list(args)
    if cmd in ('M', 'L', 'T'):
      shifted[0] += dx
      shifted[1] += dy
    elif cmd == 'm' and idx == 0:
      # Per SVG spec, an initial lowercase `m` starts at absolute coordinates.
      shifted[0] += dx
      shifted[1] += dy
    elif cmd == 'H':
      shifted[0] += dx
    elif cmd == 'V':
      shifted[0] += dy
    elif cmd in ('C', 'S', 'Q'):
      for j in range(0, len(shifted), 2):
        shifted[j] += dx
        shifted[j + 1] += dy
    elif cmd == 'A':
      shifted[5] += dx
      shifted[6] += dy

    if not shifted:
      parts.append(cmd)
    elif cmd in ('A', 'a'):
      formatted = [
        fmt_num(shifted[0], precision),
        fmt_num(shifted[1], precision),
        fmt_num(shifted[2], precision),
        str(int(round(shifted[3]))),
        str(int(round(shifted[4]))),
        fmt_num(shifted[5], precision),
        fmt_num(shifted[6], precision),
      ]
      parts.append(f'{cmd}{",".join(formatted)}')
    else:
      formatted = [fmt_num(v, precision) for v in shifted]
      parts.append(f'{cmd}{",".join(formatted)}')
  return ''.join(parts)


def canonicalize_path_data(path_data: str, precision: int = 2) -> str:
  """Converts pathData to canonical absolute coordinates for deduplication.

  Normalizes relative vs. absolute commands, expands H/V to L, expands smooth
  S/T to explicit C/Q, normalizes z to Z, and rounds coordinates so formatting
  differences between Android Studio and fonts.google.com exports produce the
  same canonical string.
  """
  commands = tokenize_path_data(path_data)
  out: list[str] = []
  cx, cy = 0.0, 0.0
  sx, sy = 0.0, 0.0
  last_ctrl_x, last_ctrl_y = 0.0, 0.0
  last_cmd = ''

  def f(v: float) -> str:
    return fmt_num(v, precision)

  for idx, (cmd, args) in enumerate(commands):
    if cmd == 'M' or (cmd == 'm' and idx == 0):
      cx, cy = args[0], args[1]
      sx, sy = cx, cy
      out.append(f'M{f(cx)},{f(cy)}')
    elif cmd == 'm':
      cx += args[0]
      cy += args[1]
      sx, sy = cx, cy
      out.append(f'M{f(cx)},{f(cy)}')
    elif cmd == 'L':
      cx, cy = args[0], args[1]
      out.append(f'L{f(cx)},{f(cy)}')
    elif cmd == 'l':
      cx += args[0]
      cy += args[1]
      out.append(f'L{f(cx)},{f(cy)}')
    elif cmd == 'H':
      cx = args[0]
      out.append(f'L{f(cx)},{f(cy)}')
    elif cmd == 'h':
      cx += args[0]
      out.append(f'L{f(cx)},{f(cy)}')
    elif cmd == 'V':
      cy = args[0]
      out.append(f'L{f(cx)},{f(cy)}')
    elif cmd == 'v':
      cy += args[0]
      out.append(f'L{f(cx)},{f(cy)}')
    elif cmd in ('C', 'c'):
      ox, oy = (cx, cy) if cmd == 'c' else (0.0, 0.0)
      x1, y1 = ox + args[0], oy + args[1]
      x2, y2 = ox + args[2], oy + args[3]
      x, y = ox + args[4], oy + args[5]
      last_ctrl_x, last_ctrl_y = x2, y2
      cx, cy = x, y
      out.append(f'C{f(x1)},{f(y1)},{f(x2)},{f(y2)},{f(x)},{f(y)}')
    elif cmd in ('S', 's'):
      ox, oy = (cx, cy) if cmd == 's' else (0.0, 0.0)
      if last_cmd in ('C', 'c', 'S', 's'):
        x1, y1 = 2 * cx - last_ctrl_x, 2 * cy - last_ctrl_y
      else:
        x1, y1 = cx, cy
      x2, y2 = ox + args[0], oy + args[1]
      x, y = ox + args[2], oy + args[3]
      last_ctrl_x, last_ctrl_y = x2, y2
      cx, cy = x, y
      out.append(f'C{f(x1)},{f(y1)},{f(x2)},{f(y2)},{f(x)},{f(y)}')
    elif cmd in ('Q', 'q'):
      ox, oy = (cx, cy) if cmd == 'q' else (0.0, 0.0)
      x1, y1 = ox + args[0], oy + args[1]
      x, y = ox + args[2], oy + args[3]
      last_ctrl_x, last_ctrl_y = x1, y1
      cx, cy = x, y
      out.append(f'Q{f(x1)},{f(y1)},{f(x)},{f(y)}')
    elif cmd in ('T', 't'):
      ox, oy = (cx, cy) if cmd == 't' else (0.0, 0.0)
      if last_cmd in ('Q', 'q', 'T', 't'):
        x1, y1 = 2 * cx - last_ctrl_x, 2 * cy - last_ctrl_y
      else:
        x1, y1 = cx, cy
      x, y = ox + args[0], oy + args[1]
      last_ctrl_x, last_ctrl_y = x1, y1
      cx, cy = x, y
      out.append(f'Q{f(x1)},{f(y1)},{f(x)},{f(y)}')
    elif cmd in ('A', 'a'):
      ox, oy = (cx, cy) if cmd == 'a' else (0.0, 0.0)
      rx, ry, rot = abs(args[0]), abs(args[1]), args[2]
      large, sweep = int(round(args[3])), int(round(args[4]))
      x, y = ox + args[5], oy + args[6]
      cx, cy = x, y
      out.append(f'A{f(rx)},{f(ry)},{f(rot)},{large},{sweep},{f(x)},{f(y)}')
    elif cmd in ('Z', 'z'):
      cx, cy = sx, sy
      out.append('Z')

    last_cmd = cmd

  return ''.join(out)


def _canonicalize_with_translation(path_data: str, tx: float, ty: float) -> str:
  try:
    shifted = (
      translate_path_data(path_data, tx, ty) if (tx or ty) else path_data
    )
    return canonicalize_path_data(shifted)
  except ValueError:
    return re.sub(r'\s+', ' ', path_data.strip())


def is_neutral_monochrome_color(color: str) -> bool:
  """Returns True if a path color is a generic monochrome/neutral icon fill."""
  c = color.strip().lower()
  if c in _NEUTRAL_MONOCHROME_COLORS:
    return True
  # Treat achromatic / near-neutral greyscale hex colors (#RGB, #ARGB, #RRGGBB,
  # #AARRGGBB such as #1F1F1F, #444746, #5F6368, #80000000) as neutral
  # monochrome while still rejecting chromatic brand/semantic hex fills.
  if c.startswith('#'):
    hex_part = c[1:]
    if re.fullmatch(r'[0-9a-f]+', hex_part):
      if len(hex_part) == 3:
        r, g, b = (int(ch * 2, 16) for ch in hex_part)
      elif len(hex_part) == 4:
        r, g, b = (int(ch * 2, 16) for ch in hex_part[1:])
      elif len(hex_part) == 6:
        r, g, b = (int(hex_part[i : i + 2], 16) for i in (0, 2, 4))
      elif len(hex_part) == 8:
        r, g, b = (int(hex_part[i : i + 2], 16) for i in (2, 4, 6))
      else:
        r = g = b = -1
      if r >= 0 and max(r, g, b) - min(r, g, b) <= 12:
        return True
  return c.startswith(
    (
      '@color/default_icon_color',
      '@color/baseline_neutral_',
      '@color/modern_grey_',
    )
  )


def extract_android_hex_alpha(color: Optional[str]) -> Optional[float]:
  """Returns alpha in (0, 1) for translucent #ARGB/#AARRGGBB colors, else None."""
  if not color:
    return None
  s = color.strip()
  if not s.startswith('#'):
    return None
  hex_part = s[1:]
  if not re.fullmatch(r'[0-9a-fA-F]+', hex_part):
    return None
  if len(hex_part) == 4:
    alpha = int(hex_part[0] * 2, 16)
  elif len(hex_part) == 8:
    alpha = int(hex_part[0:2], 16)
  else:
    return None
  if 0 < alpha < 255:
    return alpha / 255.0
  return None


def _gradient_color_signature(elem: ET.Element) -> str:
  """Returns a stable color signature for a nested <aapt:attr> gradient."""
  stops: list[str] = []
  for grad in elem:
    if _local_tag(grad.tag) != 'gradient':
      continue
    for item in grad:
      if _local_tag(item.tag) == 'item':
        off = (item.get(_android_attr('offset')) or '').strip()
        col = (item.get(_android_attr('color')) or '').strip().lower()
        stops.append(f'{off}={col}')
    for attr in ('startColor', 'centerColor', 'endColor'):
      val = grad.get(_android_attr(attr))
      if val:
        stops.append(f'{attr}={val.strip().lower()}')
  return f'grad({",".join(stops)})'


def _should_include_colors_in_fingerprint(
  root: ET.Element, metadata: Optional[IconMetadata]
) -> bool:
  """Decides whether path colors should distinguish otherwise-identical paths.

  Monochrome / legacy root-tinted icons use geometry-only fingerprints so
  canonical @macro/default_icon_color icons still match legacy copies.
  Explicitly colored multi-color / fixed-color drawables (e.g. color palette
  swatches or colored badges) include paint colors so distinct color variants
  do not falsely collide.
  """
  if metadata and (metadata.multi_color or metadata.fixed_color):
    return True
  root_tint = root.get(_android_attr('tint'))
  root_tint_mode = (root.get(_android_attr('tintMode')) or '').lower()
  if root_tint and root_tint_mode != 'multiply':
    return False

  unique_colors: set[str] = set()
  for elem in root.iter():
    tag = _local_tag(elem.tag)
    if tag == 'gradient':
      return True
    if tag == 'path':
      for attr in ('fillColor', 'strokeColor'):
        val = elem.get(_android_attr(attr))
        if not is_transparent_color(val):
          unique_colors.add(val.strip().lower())

  if len(unique_colors) > 1:
    return True
  if len(unique_colors) == 1:
    only_color = next(iter(unique_colors))
    return not is_neutral_monochrome_color(only_color)
  return False


def compute_vector_fingerprint(xml_text: str) -> Optional[str]:
  """Computes a SHA-256 fingerprint of a <vector>'s geometry and viewport.

  Folds pure <group> translations (such as android:translateY="960") into path
  coordinates so translated and group-wrapped icons match, while preserving
  non-translation transforms (rotation/scale), <clip-path>, fillType, and
  fill-vs-stroke distinctions so distinct icons do not collide. For explicitly
  colored fixed-color/multi-color vectors (no root SRC_IN tint), path colors
  and alphas are also folded in so palette variants do not falsely collide.
  """
  try:
    root = ET.fromstring(xml_text)
  except ET.ParseError:
    return None
  if _local_tag(root.tag) != 'vector':
    return None

  metadata = parse_icon_metadata(xml_text)
  include_colors = _should_include_colors_in_fingerprint(root, metadata)

  vw = root.get(_android_attr('viewportWidth')) or ''
  vh = root.get(_android_attr('viewportHeight')) or ''
  vw_norm = fmt_num(float(vw), 2) if _FLOAT_RE.fullmatch(vw.strip()) else vw
  vh_norm = fmt_num(float(vh), 2) if _FLOAT_RE.fullmatch(vh.strip()) else vh

  canonical_paths: list[str] = []

  def walk(
    parent: ET.Element,
    tx: float,
    ty: float,
    complex_ops: tuple[str, ...],
    inherited_clips: tuple[str, ...],
  ) -> None:
    clips = list(inherited_clips)
    for child in parent:
      tag = _local_tag(child.tag)
      if tag == 'clip-path':
        d = child.get(_android_attr('pathData'))
        if d:
          if not complex_ops:
            clips.append(_canonicalize_with_translation(d, tx, ty))
          else:
            clips.append(
              f'{";".join(complex_ops)}:{_canonicalize_with_translation(d, 0, 0)}'
            )
      elif tag == 'group':
        gtx = safe_float(child.get(_android_attr('translateX')), 0.0)
        gty = safe_float(child.get(_android_attr('translateY')), 0.0)
        grot = safe_float(child.get(_android_attr('rotation')), 0.0)
        gsx = safe_float(child.get(_android_attr('scaleX')), 1.0)
        gsy = safe_float(child.get(_android_attr('scaleY')), 1.0)
        if not complex_ops and grot == 0.0 and gsx == 1.0 and gsy == 1.0:
          walk(child, tx + gtx, ty + gty, (), tuple(clips))
        else:
          new_ops = list(complex_ops)
          if not complex_ops and (tx != 0.0 or ty != 0.0):
            new_ops.append(f'translate({fmt_num(tx, 2)},{fmt_num(ty, 2)})')
          group_t = _build_group_transform(child)
          if group_t:
            new_ops.append(group_t)
          walk(child, 0.0, 0.0, tuple(new_ops), tuple(clips))
      elif tag == 'path':
        path_data = child.get(_android_attr('pathData'))
        if not path_data:
          continue
        if not complex_ops:
          cpath = _canonicalize_with_translation(path_data, tx, ty)
          tprefix = ''
        else:
          cpath = _canonicalize_with_translation(path_data, 0.0, 0.0)
          tprefix = f'T({";".join(complex_ops)}):'

        grad_fill_sig = ''
        grad_stroke_sig = ''
        for s in child:
          if _local_tag(s.tag) == 'attr':
            aname = s.get('name') or ''
            if aname.endswith('fillColor'):
              grad_fill_sig = _gradient_color_signature(s)
            elif aname.endswith('strokeColor'):
              grad_stroke_sig = _gradient_color_signature(s)

        fill_attr = child.get(_android_attr('fillColor'))
        stroke_attr = child.get(_android_attr('strokeColor'))
        has_fill = bool(grad_fill_sig) or not is_transparent_color(fill_attr)
        has_stroke = bool(grad_stroke_sig) or not is_transparent_color(
          stroke_attr
        )
        if not has_fill and not has_stroke:
          continue
        paint = ('F' if has_fill else '') + ('S' if has_stroke else '')
        color_sig = ''
        if include_colors:
          f_part = grad_fill_sig or (
            fill_attr.strip().lower()
            if not is_transparent_color(fill_attr)
            else ''
          )
          s_part = grad_stroke_sig or (
            stroke_attr.strip().lower()
            if not is_transparent_color(stroke_attr)
            else ''
          )
          fa = (child.get(_android_attr('fillAlpha')) or '').strip()
          sa = (child.get(_android_attr('strokeAlpha')) or '').strip()
          color_sig = f'[{f_part}|{fa}|{s_part}|{sa}]:'
        fill_type = (child.get(_android_attr('fillType')) or '').lower()
        ft = 'eo' if fill_type == 'evenodd' else 'nz'
        clip_sig = f'C({",".join(clips)}):' if clips else ''
        canonical_paths.append(
          f'{tprefix}{clip_sig}{paint}:{color_sig}{ft}:{cpath}'
        )

  walk(root, 0.0, 0.0, (), ())
  if not canonical_paths:
    return None

  mode_tag = 'C|' if include_colors else ''
  payload = f'{mode_tag}{vw_norm}x{vh_norm}|' + '|'.join(canonical_paths)
  return hashlib.sha256(payload.encode('utf-8')).hexdigest()[:16]


def android_hex_to_css(color: str) -> Optional[str]:
  """Converts an Android hex color (#RGB/#ARGB/#RRGGBB/#AARRGGBB) to CSS."""
  s = color.strip()
  if not s.startswith('#'):
    return None
  hex_part = s[1:]
  if not re.fullmatch(r'[0-9a-fA-F]+', hex_part):
    return None
  if len(hex_part) == 3:
    r, g, b = (int(c * 2, 16) for c in hex_part)
    return f'#{r:02x}{g:02x}{b:02x}'
  if len(hex_part) == 4:
    a, r, g, b = (int(c * 2, 16) for c in hex_part)
    if a == 255:
      return f'#{r:02x}{g:02x}{b:02x}'
    return f'rgba({r},{g},{b},{a / 255:.3f})'
  if len(hex_part) == 6:
    return f'#{hex_part.lower()}'
  if len(hex_part) == 8:
    a = int(hex_part[0:2], 16)
    r = int(hex_part[2:4], 16)
    g = int(hex_part[4:6], 16)
    b = int(hex_part[6:8], 16)
    if a == 255:
      return f'#{r:02x}{g:02x}{b:02x}'
    return f'rgba({r},{g},{b},{a / 255:.3f})'
  return None


def _extract_selector_default_color(root: ET.Element) -> Optional[str]:
  """Extracts the default android:color from a ColorStateList <selector>."""
  if _local_tag(root.tag) != 'selector':
    return None
  fallback: Optional[str] = None
  for child in root:
    if _local_tag(child.tag) != 'item':
      continue
    col = child.get(_android_attr('color'))
    if not col:
      continue
    has_state = any(_local_tag(k).startswith('state_') for k in child.attrib)
    if not has_state:
      return col.strip()
    fallback = col.strip()
  return fallback


class ColorResolver:
  """Resolves Android color references (@color/*, @macro/*, ?attr/*) to CSS."""

  def __init__(
    self,
    color_map: Optional[dict[str, str]] = None,
    *,
    dark_color_map: Optional[dict[str, str]] = None,
    macro_map: Optional[dict[str, str]] = None,
    dark_macro_map: Optional[dict[str, str]] = None,
  ):
    self._light_colors: dict[str, str] = dict(color_map or {})
    self._dark_colors: dict[str, str] = dict(dark_color_map or {})
    self._macros: dict[str, str] = dict(macro_map or {})
    self._dark_macros: dict[str, str] = dict(dark_macro_map or {})

  @classmethod
  def from_repo(
    cls,
    repo_root: pathlib.Path,
    roots: Optional[tuple[str, ...]] = None,
  ) -> 'ColorResolver':
    light_colors: dict[str, str] = {}
    dark_colors: dict[str, str] = {}
    macros: dict[str, str] = {}
    dark_macros: dict[str, str] = {}

    def ingest_values_xml(path: pathlib.Path, *, is_night: bool) -> None:
      if not path.is_file():
        return
      try:
        root = ET.parse(path).getroot()
      except (ET.ParseError, OSError):
        return
      c_target = dark_colors if is_night else light_colors
      m_target = dark_macros if is_night else macros
      for child in root:
        tag = _local_tag(child.tag)
        name = child.get('name')
        if not name or not child.text:
          continue
        val = child.text.strip()
        if tag == 'color':
          c_target.setdefault(name, val)
        elif tag == 'macro':
          m_target.setdefault(name, val)

    # Load canonical shared palettes and macros first so they take precedence.
    priority_light = [
      repo_root / 'ui/android/java/res/values/color_palette.xml',
      repo_root / 'ui/android/java/res/values/one_off_colors.xml',
      repo_root / 'ui/android/java/res/values/semantic_colors_non_adaptive.xml',
      repo_root / 'ui/android/java/res/values/semantic_colors_adaptive.xml',
      repo_root
      / 'components/browser_ui/styles/android/java/res_color_macros/values/'
      'semantic_colors_dynamic.xml',
      repo_root
      / 'components/browser_ui/styles/android/java/res/values/colors.xml',
      repo_root / 'chrome/android/java/res/values/colors.xml',
    ]
    priority_dark = [
      repo_root / 'ui/android/java/res/values-night/colors.xml',
      repo_root
      / 'components/browser_ui/styles/android/java/res/values-night/colors.xml',
      repo_root / 'chrome/android/java/res/values-night/colors.xml',
    ]
    for p in priority_light:
      ingest_values_xml(p, is_night=False)
    for p in priority_dark:
      ingest_values_xml(p, is_night=True)

    # Walk feature-local values/*color*.xml, values-night/*color*.xml, and
    # res*/color*/ ColorStateList XMLs across scan roots.
    scan_roots = roots or DEFAULT_SCAN_ROOTS
    for rel_root in scan_roots:
      base = repo_root / rel_root
      if not base.is_dir():
        continue
      for dirpath, dirnames, filenames in os.walk(base):
        dirnames[:] = sorted(
          d
          for d in dirnames
          if d not in _SKIP_SCAN_DIRS and not d.startswith('.')
        )
        folder = os.path.basename(dirpath)
        parent_name = os.path.basename(os.path.dirname(dirpath))
        if not _is_android_res_dir(parent_name):
          continue
        if folder in ('values', 'values-night'):
          is_night = folder == 'values-night'
          for fname in sorted(filenames):
            if not fname.endswith('.xml') or 'color' not in fname:
              continue
            ingest_values_xml(pathlib.Path(dirpath) / fname, is_night=is_night)
        elif folder in ('color', 'color-night'):
          is_night = folder == 'color-night'
          c_target = dark_colors if is_night else light_colors
          for fname in sorted(filenames):
            if not fname.endswith('.xml'):
              continue
            fpath = pathlib.Path(dirpath) / fname
            try:
              sel_root = ET.parse(fpath).getroot()
            except (ET.ParseError, OSError):
              continue
            default_col = _extract_selector_default_color(sel_root)
            if default_col:
              c_target.setdefault(fpath.stem, default_col)

    return cls(
      light_colors,
      dark_color_map=dark_colors,
      macro_map=macros,
      dark_macro_map=dark_macros,
    )

  def _resolve_single(
    self,
    value: str,
    *,
    dark: bool,
    depth: int = 0,
  ) -> Optional[str]:
    """Resolves a single color reference for either light or dark mode."""
    raw = value.strip()
    lower = raw.lower()
    if lower in _TRANSPARENT_COLORS:
      return 'none'
    if raw in _M3_ATTR_TO_CSS:
      return _M3_ATTR_TO_CSS[raw]
    if raw in _CURRENT_COLOR_REFS:
      return 'currentColor'
    if raw in _SECONDARY_COLOR_REFS:
      return 'var(--md-sys-color-on-surface-variant, currentColor)'
    if raw in _INVERSE_COLOR_REFS:
      return 'var(--md-sys-color-inverse-on-surface, currentColor)'
    if raw in _ACCENT_COLOR_REFS:
      return 'var(--md-sys-color-primary, #0b57d0)'
    if lower == '@android:color/white':
      return '#ffffff'
    if lower == '@android:color/black':
      return '#000000'
    if lower == '@android:color/darker_gray':
      return '#aaaaaa'

    css_hex = android_hex_to_css(raw)
    if css_hex:
      return css_hex

    if depth >= 8:
      return None

    if raw.startswith('@macro/'):
      ref_name = raw[len('@macro/') :]
      target = (
        self._dark_macros.get(ref_name) if dark else None
      ) or self._macros.get(ref_name)
      if target:
        return self._resolve_single(target, dark=dark, depth=depth + 1)
      return None

    if raw.startswith('@color/'):
      ref_name = raw[len('@color/') :]
      target = (
        self._dark_colors.get(ref_name) if dark else None
      ) or self._light_colors.get(ref_name)
      if target:
        return self._resolve_single(target, dark=dark, depth=depth + 1)
      return None

    return None

  def resolve(
    self,
    value: Optional[str],
    *,
    root_tint: Optional[str] = None,
    root_tint_mode: Optional[str] = None,
    unresolved_out: Optional[set[str]] = None,
  ) -> Optional[str]:
    """Resolves an Android fill/stroke color attribute into a CSS color."""
    if not value:
      return None
    raw = value.strip()
    if raw.lower() in _TRANSPARENT_COLORS:
      return 'none'

    # Under Android default SRC_IN tinting, root android:tint recolors every
    # non-transparent path fill regardless of its underlying color.
    effective = (
      root_tint.strip()
      if root_tint and (root_tint_mode or '').lower() != 'multiply'
      else raw
    )
    light_css = self._resolve_single(effective, dark=False)
    dark_css = self._resolve_single(effective, dark=True)

    if light_css is None and dark_css is None:
      if unresolved_out is not None:
        unresolved_out.add(effective)
      return 'currentColor'
    if light_css is None:
      light_css = dark_css
    if dark_css is None:
      dark_css = light_css
    if light_css == dark_css:
      return light_css
    light_col = 'transparent' if light_css == 'none' else light_css
    dark_col = 'transparent' if dark_css == 'none' else dark_css
    return f'light-dark({light_col}, {dark_col})'


def _build_group_transform(group_elem: ET.Element) -> Optional[str]:
  """Converts Android <group> transform attributes into an SVG transform."""
  tx = safe_float(group_elem.get(_android_attr('translateX')), 0.0)
  ty = safe_float(group_elem.get(_android_attr('translateY')), 0.0)
  px = safe_float(group_elem.get(_android_attr('pivotX')), 0.0)
  py = safe_float(group_elem.get(_android_attr('pivotY')), 0.0)
  rot = safe_float(group_elem.get(_android_attr('rotation')), 0.0)
  sx = safe_float(group_elem.get(_android_attr('scaleX')), 1.0)
  sy = safe_float(group_elem.get(_android_attr('scaleY')), 1.0)

  if tx == 0 and ty == 0 and rot == 0 and sx == 1 and sy == 1:
    return None

  ops: list[str] = []
  # Android VectorDrawable matrix order:
  # T(tx+px, ty+py) * R(rot) * S(sx, sy) * T(-px, -py)
  if tx + px != 0 or ty + py != 0:
    ops.append(f'translate({fmt_num(tx + px)},{fmt_num(ty + py)})')
  if rot != 0:
    ops.append(f'rotate({fmt_num(rot)})')
  if sx != 1 or sy != 1:
    ops.append(f'scale({fmt_num(sx)},{fmt_num(sy)})')
  if px != 0 or py != 0:
    ops.append(f'translate({fmt_num(-px)},{fmt_num(-py)})')
  return ' '.join(ops)


def _convert_gradient(
  grad_elem: ET.Element,
  grad_id: str,
  resolver: ColorResolver,
  unresolved_out: Optional[set[str]] = None,
) -> Optional[str]:
  """Converts an Android <gradient> element to an SVG gradient definition."""
  gtype = (grad_elem.get(_android_attr('type')) or 'linear').lower()

  def resolve_stop(raw_color: str) -> str:
    resolved = resolver.resolve(raw_color, unresolved_out=unresolved_out)
    if resolved == 'none':
      return 'transparent'
    return resolved or '#000000'

  stops: list[tuple[float, str]] = []
  for item in grad_elem:
    if _local_tag(item.tag) != 'item':
      continue
    offset_raw = item.get(_android_attr('offset'))
    color_raw = item.get(_android_attr('color'))
    if offset_raw is None or not color_raw:
      continue
    stops.append((safe_float(offset_raw, 0.0), resolve_stop(color_raw)))

  if not stops:
    start_c = grad_elem.get(_android_attr('startColor'))
    center_c = grad_elem.get(_android_attr('centerColor'))
    end_c = grad_elem.get(_android_attr('endColor'))
    if start_c:
      stops.append((0.0, resolve_stop(start_c)))
    if center_c:
      stops.append((0.5, resolve_stop(center_c)))
    if end_c:
      stops.append((1.0, resolve_stop(end_c)))

  if not stops:
    return None

  stop_tags = ''.join(
    f'<stop offset="{fmt_num(off * 100, 1)}%" stop-color="{attr_escape(col)}"/>'
    for off, col in stops
  )

  if gtype == 'radial':
    cx = grad_elem.get(_android_attr('centerX')) or '0'
    cy = grad_elem.get(_android_attr('centerY')) or '0'
    r = grad_elem.get(_android_attr('gradientRadius')) or '1'
    return (
      f'<radialGradient id="{grad_id}" gradientUnits="userSpaceOnUse" '
      f'cx="{attr_escape(cx)}" cy="{attr_escape(cy)}" r="{attr_escape(r)}">'
      f'{stop_tags}</radialGradient>'
    )

  x1 = grad_elem.get(_android_attr('startX')) or '0'
  y1 = grad_elem.get(_android_attr('startY')) or '0'
  x2 = grad_elem.get(_android_attr('endX')) or '0'
  y2 = grad_elem.get(_android_attr('endY')) or '0'
  return (
    f'<linearGradient id="{grad_id}" gradientUnits="userSpaceOnUse" '
    f'x1="{attr_escape(x1)}" y1="{attr_escape(y1)}" '
    f'x2="{attr_escape(x2)}" y2="{attr_escape(y2)}">'
    f'{stop_tags}</linearGradient>'
  )


def vector_xml_to_svg(
  xml_text: str,
  svg_id_prefix: str = 'ic',
  color_resolver: Optional[ColorResolver] = None,
  unresolved_colors: Optional[set[str]] = None,
) -> Optional[str]:
  """Converts an Android <vector> XML document into an inline <svg> string."""
  try:
    root = ET.fromstring(xml_text)
  except ET.ParseError:
    return None
  if _local_tag(root.tag) != 'vector':
    return None

  resolver = color_resolver or ColorResolver()
  vw = root.get(_android_attr('viewportWidth')) or '24'
  vh = root.get(_android_attr('viewportHeight')) or '24'
  root_tint = root.get(_android_attr('tint'))
  root_tint_mode = root.get(_android_attr('tintMode'))
  root_alpha = root.get(_android_attr('alpha'))

  defs: list[str] = []
  counters = {'clip': 0, 'grad': 0}

  def render_children(parent: ET.Element) -> str:
    fragments: list[str] = []
    open_clips = 0
    for child in parent:
      tag = _local_tag(child.tag)
      if tag == 'clip-path':
        d = child.get(_android_attr('pathData'))
        if d:
          counters['clip'] += 1
          clip_id = f'{svg_id_prefix}_c{counters["clip"]}'
          defs.append(
            f'<clipPath id="{clip_id}"><path d="{attr_escape(d)}"/></clipPath>'
          )
          fragments.append(f'<g clip-path="url(#{clip_id})">')
          open_clips += 1
      elif tag == 'group':
        transform = _build_group_transform(child)
        inner = render_children(child)
        if transform:
          fragments.append(
            f'<g transform="{attr_escape(transform)}">{inner}</g>'
          )
        else:
          fragments.append(f'<g>{inner}</g>')
      elif tag == 'path':
        d = child.get(_android_attr('pathData'))
        if not d:
          continue
        attrs: list[str] = [f'd="{attr_escape(d)}"']

        # Check for nested <aapt:attr name="android:fillColor"> gradient.
        fill_attr = child.get(_android_attr('fillColor'))
        stroke_attr = child.get(_android_attr('strokeColor'))
        grad_fill: Optional[str] = None
        grad_stroke: Optional[str] = None
        for sub in child:
          if _local_tag(sub.tag) == 'attr':
            attr_name = sub.get('name') or ''
            for g in sub:
              if _local_tag(g.tag) == 'gradient':
                counters['grad'] += 1
                gid = f'{svg_id_prefix}_g{counters["grad"]}'
                g_svg = _convert_gradient(
                  g, gid, resolver, unresolved_out=unresolved_colors
                )
                if g_svg:
                  defs.append(g_svg)
                  if attr_name.endswith('fillColor'):
                    grad_fill = f'url(#{gid})'
                  elif attr_name.endswith('strokeColor'):
                    grad_stroke = f'url(#{gid})'

        if grad_fill:
          attrs.append(f'fill="{grad_fill}"')
        elif fill_attr:
          resolved_fill = resolver.resolve(
            fill_attr,
            root_tint=root_tint,
            root_tint_mode=root_tint_mode,
            unresolved_out=unresolved_colors,
          )
          attrs.append(f'fill="{attr_escape(resolved_fill or "none")}"')
        else:
          attrs.append('fill="none"')

        fill_alpha = child.get(_android_attr('fillAlpha'))
        if fill_alpha:
          attrs.append(f'fill-opacity="{attr_escape(fill_alpha)}"')

        fill_type = (child.get(_android_attr('fillType')) or '').lower()
        if fill_type == 'evenodd':
          attrs.append('fill-rule="evenodd"')

        if grad_stroke:
          attrs.append(f'stroke="{grad_stroke}"')
        elif stroke_attr:
          resolved_stroke = resolver.resolve(
            stroke_attr,
            root_tint=root_tint,
            root_tint_mode=root_tint_mode,
            unresolved_out=unresolved_colors,
          )
          attrs.append(f'stroke="{attr_escape(resolved_stroke or "none")}"')

        stroke_width = child.get(_android_attr('strokeWidth'))
        if stroke_width:
          attrs.append(f'stroke-width="{attr_escape(stroke_width)}"')
        stroke_alpha = child.get(_android_attr('strokeAlpha'))
        if stroke_alpha:
          attrs.append(f'stroke-opacity="{attr_escape(stroke_alpha)}"')
        stroke_cap = child.get(_android_attr('strokeLineCap'))
        if stroke_cap:
          attrs.append(f'stroke-linecap="{attr_escape(stroke_cap)}"')
        stroke_join = child.get(_android_attr('strokeLineJoin'))
        if stroke_join:
          attrs.append(f'stroke-linejoin="{attr_escape(stroke_join)}"')

        fragments.append(f'<path {" ".join(attrs)}/>')

    fragments.extend('</g>' for _ in range(open_clips))
    return ''.join(fragments)

  body = render_children(root)
  defs_str = f'<defs>{"".join(defs)}</defs>' if defs else ''
  opacity_attr = f' opacity="{attr_escape(root_alpha)}"' if root_alpha else ''
  return (
    f'<svg xmlns="http://www.w3.org/2000/svg" '
    f'viewBox="0 0 {attr_escape(vw)} {attr_escape(vh)}"{opacity_attr}>'
    f'{defs_str}{body}</svg>'
  )


def classify_location(rel_path: str) -> str:
  """Classifies an icon's repo-relative path into canonical/ui_icons/outside."""
  norm = rel_path.replace('\\', '/')
  if norm.startswith(CANONICAL_ICON_DIR + '/'):
    return 'canonical'
  if norm.startswith(UI_ICONS_DIR + '/'):
    return 'ui_icons'
  return 'outside_canonical'


def infer_symbol_name(
  resource_name: str,
  metadata: Optional[IconMetadata] = None,
  known_symbols: Optional[set[str]] = None,
) -> Optional[str]:
  """Returns the Google Symbols query name from metadata or resource name.

  When `known_symbols` is provided (from tools/resources/icon_checker/
  icon_list.json), untagged drawables only return a symbol name if the inferred
  stem matches a known Google Symbol. Explicit `<!-- icon: name=... -->`
  provenance always takes precedence.
  """
  if metadata and metadata.name:
    return metadata.name
  if metadata and metadata.style == 'custom':
    return None
  stem = resource_name
  if stem.startswith('ic_sys_'):
    stem = stem[len('ic_sys_') :]
  elif stem.startswith('ic_'):
    stem = stem[len('ic_') :]
  elif stem.startswith('outline_'):
    stem = stem[len('outline_') :]
  stem = re.sub(r'_(?:\d+dp|\d+px)$', '', stem)
  stem = re.sub(
    r'_(?:filled|fill|white|black|grey|blue|accent1|custom)$', '', stem
  )
  if not stem:
    return None
  if known_symbols is not None:
    return stem if stem in known_symbols else None
  return stem


@dataclasses.dataclass(frozen=True)
class VectorInfo:
  """Parsed summary of an Android <vector> drawable XML file."""

  rel_path: str
  resource_name: str
  location_group: str
  width_dp: Optional[float]
  height_dp: Optional[float]
  viewport_width: Optional[float]
  viewport_height: Optional[float]
  auto_mirrored: bool
  root_tint: Optional[str]
  root_tint_mode: Optional[str]
  path_fills: tuple[str, ...]
  has_stroke: bool
  has_gradient: bool
  has_clip_path: bool
  is_night: bool
  is_ldrtl: bool
  metadata: Optional[IconMetadata]
  fingerprint: Optional[str]
  category: str
  is_large: bool


def classify_vector_category(
  rel_path: str,
  resource_name: str,
  root_tint: Optional[str],
  path_colors: tuple[str, ...],
  has_gradient: bool,
  metadata: Optional[IconMetadata],
) -> str:
  """Classifies a vector into monochrome/notification/multi-color/etc."""
  if metadata and metadata.multi_color:
    return 'multi-color'
  if metadata and metadata.fixed_color:
    return 'fixed-color'
  if classify_location(rel_path) == 'ui_icons':
    return 'webview-ui'
  if resource_name.startswith('ic_sys_'):
    return 'notification'
  if root_tint:
    return 'legacy-tint'

  unique_colors = {
    c.strip().lower() for c in path_colors if not is_transparent_color(c)
  }
  if has_gradient or len(unique_colors) > 1:
    return 'multi-color'
  if unique_colors == {MONOCHROME_FILL_COLOR}:
    return 'monochrome'
  if unique_colors and all(c in _WHITE_COLORS for c in unique_colors):
    return 'notification'
  if unique_colors and any(
    c.startswith(('?attr/', '?android:attr/', '@macro/')) for c in unique_colors
  ):
    return 'monochrome'
  return 'fixed-color'


def inspect_vector_xml(
  rel_path: str,
  xml_text: str,
  dimen_resolver: Optional[DimenResolver] = None,
) -> Optional[VectorInfo]:
  """Parses an Android XML file and returns VectorInfo if root is <vector>."""
  try:
    root = ET.fromstring(xml_text)
  except ET.ParseError:
    return None
  if _local_tag(root.tag) != 'vector':
    return None

  norm_path = rel_path.replace('\\', '/')
  resource_name = pathlib.Path(norm_path).stem
  parent_dir = pathlib.Path(norm_path).parent.name

  raw_w = root.get(_android_attr('width'))
  raw_h = root.get(_android_attr('height'))
  if dimen_resolver is not None:
    width_dp = dimen_resolver.resolve_dp(raw_w)
    height_dp = dimen_resolver.resolve_dp(raw_h)
  else:
    width_dp = parse_dp(raw_w)
    height_dp = parse_dp(raw_h)

  vw_raw = root.get(_android_attr('viewportWidth'))
  vh_raw = root.get(_android_attr('viewportHeight'))
  vw = float(vw_raw) if vw_raw and _FLOAT_RE.fullmatch(vw_raw.strip()) else None
  vh = float(vh_raw) if vh_raw and _FLOAT_RE.fullmatch(vh_raw.strip()) else None

  auto_mirrored = (
    root.get(_android_attr('autoMirrored')) or ''
  ).strip().lower() == 'true'
  root_tint = root.get(_android_attr('tint'))
  root_tint_mode = root.get(_android_attr('tintMode'))

  path_colors: list[str] = []
  has_stroke = False
  has_gradient = False
  has_clip_path = False

  for elem in root.iter():
    tag = _local_tag(elem.tag)
    if tag == 'path':
      fc = elem.get(_android_attr('fillColor'))
      if not is_transparent_color(fc):
        path_colors.append(fc)
      sc = elem.get(_android_attr('strokeColor'))
      if not is_transparent_color(sc):
        has_stroke = True
        path_colors.append(sc)
    elif tag == 'gradient':
      has_gradient = True
    elif tag == 'clip-path':
      has_clip_path = True

  metadata = parse_icon_metadata(xml_text)
  fingerprint = compute_vector_fingerprint(xml_text)
  colors_tuple = tuple(path_colors)
  category = classify_vector_category(
    norm_path, resource_name, root_tint, colors_tuple, has_gradient, metadata
  )
  location_group = classify_location(norm_path)
  large = (
    False
    if location_group in ('canonical', 'ui_icons')
    else is_large_vector(root, dimen_resolver=dimen_resolver)
  )

  return VectorInfo(
    rel_path=norm_path,
    resource_name=resource_name,
    location_group=location_group,
    width_dp=width_dp,
    height_dp=height_dp,
    viewport_width=vw,
    viewport_height=vh,
    auto_mirrored=auto_mirrored,
    root_tint=root_tint,
    root_tint_mode=root_tint_mode,
    path_fills=colors_tuple,
    has_stroke=has_stroke,
    has_gradient=has_gradient,
    has_clip_path=has_clip_path,
    is_night='-night' in parent_dir,
    is_ldrtl='-ldrtl' in parent_dir,
    metadata=metadata,
    fingerprint=fingerprint,
    category=category,
    is_large=large,
  )


def find_android_vector_files(
  repo_root: pathlib.Path,
  roots: Optional[tuple[str, ...]] = None,
) -> list[pathlib.Path]:
  """Finds all Android drawable XML files containing `<vector` under roots."""
  scan_roots = roots or DEFAULT_SCAN_ROOTS
  results: list[pathlib.Path] = []

  for rel_root in scan_roots:
    base = repo_root / rel_root
    if not base.is_dir():
      continue
    for dirpath, dirnames, filenames in os.walk(base):
      dirnames[:] = sorted(
        d
        for d in dirnames
        if d not in _SKIP_SCAN_DIRS and not d.startswith('.')
      )
      folder = os.path.basename(dirpath)
      if not (folder == 'drawable' or folder.startswith('drawable-')):
        continue
      # Must live inside an Android res* directory (e.g. java/res/, res_icons/).
      parent_name = os.path.basename(os.path.dirname(dirpath))
      if not _is_android_res_dir(parent_name):
        continue
      for fname in sorted(filenames):
        if not fname.endswith('.xml'):
          continue
        fpath = pathlib.Path(dirpath) / fname
        try:
          text = fpath.read_text(encoding='utf-8', errors='replace')
        except OSError:
          continue
        if '<vector' in text:
          results.append(fpath)

  return results


def parse_png_dimensions(data: bytes) -> Optional[tuple[int, int]]:
  """Reads (width_px, height_px) from a PNG IHDR header without external libs."""
  if len(data) < 24 or data[:8] != b'\x89PNG\r\n\x1a\n':
    return None
  if data[12:16] != b'IHDR':
    return None
  width, height = struct.unpack('>II', data[16:24])
  if width <= 0 or height <= 0:
    return None
  return (width, height)


def find_android_png_files(
  repo_root: pathlib.Path,
  roots: Optional[tuple[str, ...]] = None,
) -> list[pathlib.Path]:
  """Finds non-9-patch drawable PNG files under Android res*/drawable* dirs."""
  scan_roots = roots or DEFAULT_SCAN_ROOTS
  results: list[pathlib.Path] = []

  for rel_root in scan_roots:
    base = repo_root / rel_root
    if not base.is_dir():
      continue
    for dirpath, dirnames, filenames in os.walk(base):
      dirnames[:] = sorted(
        d
        for d in dirnames
        if d not in _SKIP_SCAN_DIRS and not d.startswith('.')
      )
      folder = os.path.basename(dirpath)
      if not (folder == 'drawable' or folder.startswith('drawable-')):
        continue
      parent_name = os.path.basename(os.path.dirname(dirpath))
      if not _is_android_res_dir(parent_name):
        continue
      for fname in sorted(filenames):
        lower = fname.lower()
        if not lower.endswith('.png') or lower.endswith('.9.png'):
          continue
        results.append(pathlib.Path(dirpath) / fname)

  return results


def build_fingerprint_index(
  repo_root: pathlib.Path,
  roots: Optional[tuple[str, ...]] = None,
) -> dict[str, list[str]]:
  """Maps normalized pathData fingerprints to lists of repo-relative paths."""
  index: dict[str, list[str]] = defaultdict(list)
  for fpath in find_android_vector_files(repo_root, roots=roots):
    try:
      xml_text = fpath.read_text(encoding='utf-8', errors='replace')
    except OSError:
      continue
    fp = compute_vector_fingerprint(xml_text)
    if fp:
      rel = fpath.relative_to(repo_root).as_posix()
      index[fp].append(rel)
  return dict(index)


def load_valid_symbol_names(repo_root: pathlib.Path) -> set[str]:
  """Loads valid Material/Google Symbol names from icon_list.json if present."""
  icon_list_path = repo_root / 'tools/resources/icon_checker/icon_list.json'
  if not icon_list_path.is_file():
    return set()
  try:
    data = json.loads(icon_list_path.read_text(encoding='utf-8'))
    return set(data.get('icons', ()))
  except (OSError, json.JSONDecodeError):
    return set()
