#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Fetches and normalizes Android VectorDrawable icons to Chromium conventions.

Note: This is an AI-generated developer tool (not shipped production code);
always verify produced output.

Supports three input modes:
  1. Existing Android <vector> XML file (positional argument)
  2. Local SVG file (--svg)
  3. Direct Google Symbols fetch (--icon) via the Fonts Render API

See //components/browser_ui/icons/android/README.md for the XML contract.
"""

import argparse
from collections.abc import Sequence
import dataclasses
import datetime
import gzip
import io
import pathlib
import re
import sys
from typing import Optional
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import icon_utils  # noqa: E402

FONTS_RENDER_BASE_URL = 'https://fonts.gstatic.com/render/v1'
RENDER_VIEWPORT_PX = 960
DEFAULT_STYLE = 'gm3'
DEFAULT_WEIGHT = 400
DEFAULT_SIZE_DP = 24
DEFAULT_ROND = 0
GM3_GRAD = 0

_COPYRIGHT_YEAR_RE = re.compile(r'Copyright\s+(\d{4})\s+The Chromium Authors')
_IMPORTANT_SUFFIX_RE = re.compile(r'\s*!important\s*$', re.IGNORECASE)
_SVG_NAMED_COLORS: dict[str, str] = {
  'black': '#000000',
  'white': '#FFFFFF',
}
_DISALLOWED_TINT_ATTRS = frozenset(
  {
    '?attr/colorControlNormal',
    '?android:attr/colorControlNormal',
  }
)
_UNSUPPORTED_SVG_TAGS = frozenset(
  {
    'circle',
    'rect',
    'ellipse',
    'line',
    'polyline',
    'polygon',
    'text',
    'use',
    'image',
    'filter',
    'style',
  }
)
_NON_RENDERING_SVG_CONTAINERS = frozenset(
  {
    'defs',
    'clipPath',
    'mask',
    'symbol',
    'metadata',
    'title',
    'desc',
  }
)
_INHERITED_SVG_ATTRS = (
  'fill',
  'fill-opacity',
  'fill-rule',
  'stroke',
  'stroke-opacity',
  'stroke-width',
  'stroke-linecap',
  'stroke-linejoin',
)


@dataclasses.dataclass(frozen=True)
class RenderStyle:
  """Configuration for a Fonts Render API icon family."""

  render_family: str
  has_grad: bool
  has_rond: bool


RENDER_STYLES: dict[str, RenderStyle] = {
  'gm3': RenderStyle(
    render_family='Google+Symbols',
    has_grad=True,
    has_rond=True,
  ),
  'gs2': RenderStyle(
    render_family='Google+Symbols+2',
    has_grad=False,
    has_rond=False,
  ),
}


def build_symbol_url(
  icon_name: str,
  *,
  style: str = DEFAULT_STYLE,
  opsz: int = DEFAULT_SIZE_DP,
  wght: int = DEFAULT_WEIGHT,
  fill: bool = False,
  rond: int = DEFAULT_ROND,
) -> str:
  """Builds the Fonts Render API URL for a Google Symbols SVG."""
  render_style = RENDER_STYLES.get(style)
  if render_style is None:
    raise ValueError(
      f'Unsupported fetch style "{style}". '
      f'Supported styles: {", ".join(RENDER_STYLES)}'
    )
  if opsz not in (20, 24, 40, 48):
    raise ValueError(
      f'Unsupported optical size {opsz}px. Expected one of (20, 24, 40, 48).'
    )
  clean_name = icon_name.strip().lower()
  clean_name = re.sub(r'\.(?:xml|svg)$', '', clean_name)
  if not clean_name:
    raise ValueError('Icon name must not be empty.')

  if not render_style.has_rond and rond != DEFAULT_ROND:
    raise ValueError(
      f'--rond={rond} is not supported for --style "{style}" '
      '(only GM3 supports the ROND axis).'
    )

  axes = ['opsz', 'wght', 'FILL']
  values = [str(opsz), str(wght), '1' if fill else '0']
  if render_style.has_grad:
    axes.append('GRAD')
    values.append(str(GM3_GRAD))
  if render_style.has_rond:
    axes.append('ROND')
    values.append(str(rond))

  encoded_name = urllib.parse.quote(clean_name, safe='')
  # Always request the 960px coordinate grid (viewBox="0 0 960 960") while
  # passing the desired optical size via var=opsz@... so output matches
  # //components/browser_ui/icons/android/README.md's 960x960 contract.
  return (
    f'{FONTS_RENDER_BASE_URL}/{render_style.render_family}/'
    f'{RENDER_VIEWPORT_PX}px/{encoded_name}.svg?'
    f'var={",".join(axes)}@{",".join(values)}'
  )


def fetch_svg(url: str) -> str:
  """Downloads an SVG from the Fonts Render API."""
  try:
    with urllib.request.urlopen(url, timeout=15) as response:
      data = response.read()
      encoding = (response.headers.get('Content-Encoding') or '').lower()
      if encoding == 'gzip' or data.startswith(b'\x1f\x8b'):
        data = gzip.decompress(data)
      return data.decode('utf-8')
  except urllib.error.HTTPError as exc:
    raise RuntimeError(
      f'HTTP {exc.code} fetching {url}. Verify the symbol name and style.'
    ) from exc
  except (urllib.error.URLError, OSError, EOFError, UnicodeDecodeError) as exc:
    raise RuntimeError(f'Failed to fetch {url}: {exc}') from exc


def _local_tag(tag: object) -> str:
  if not isinstance(tag, str):
    return ''
  return tag.rsplit('}', 1)[-1]


def _android_attr(name: str) -> str:
  return f'{{{icon_utils.ANDROID_NS}}}{name}'


def _get_svg_presentation_attr(elem: ET.Element, name: str) -> Optional[str]:
  target = name.lower()
  matched: Optional[str] = None
  for decl in (elem.get('style') or '').split(';'):
    key, sep, value = decl.partition(':')
    if sep and key.strip().lower() == target:
      matched = _IMPORTANT_SUFFIX_RE.sub('', value).strip()
  if matched is not None:
    return matched
  return elem.get(name)


def _parse_svg_length(value: str, attr_name: str) -> float:
  match = re.fullmatch(r'\s*(\d*\.?\d+)(?:px|dp)?\s*', value)
  if not match or float(match.group(1)) <= 0:
    raise ValueError(
      f'Unsupported SVG {attr_name} "{value}". Expected a positive number.'
    )
  return float(match.group(1))


def _parse_svg_opacity(value: str, attr_name: str) -> float:
  raw = value.strip()
  if raw.endswith('%'):
    try:
      num = float(raw[:-1].strip()) / 100.0
    except ValueError as exc:
      raise ValueError(f'Unsupported SVG {attr_name} "{value}".') from exc
  else:
    try:
      num = float(raw)
    except ValueError as exc:
      raise ValueError(f'Unsupported SVG {attr_name} "{value}".') from exc
  if num < 0.0 or num > 1.0:
    raise ValueError(
      f'SVG {attr_name} "{value}" must be between 0 and 1 (or 0% and 100%).'
    )
  return num


def _convert_svg_stroke_width(value: str) -> str:
  match = re.fullmatch(r'\s*(\d*\.?\d+)(?:px)?\s*', value)
  if not match:
    raise ValueError(
      f'Unsupported SVG stroke-width "{value}". Expected a unitless or px '
      'number.'
    )
  return icon_utils.fmt_num(float(match.group(1)), 3)


def _convert_svg_color_to_android(
  value: str, *, allow_current_color: bool = False
) -> str:
  """Converts a CSS/SVG color string into an Android-compatible hex color.

  Note that CSS uses #RGBA / #RRGGBBAA (alpha last), while Android
  VectorDrawable uses #ARGB / #AARRGGBB (alpha first).
  """
  raw = value.strip()
  lower = raw.lower()
  if lower == 'currentcolor' and allow_current_color:
    return '#000000'
  if lower in _SVG_NAMED_COLORS:
    return _SVG_NAMED_COLORS[lower]
  if raw.startswith('#'):
    hex_part = raw[1:]
    if not re.fullmatch(r'[0-9a-fA-F]+', hex_part):
      raise ValueError(f'Unsupported SVG color "{value}".')
    if len(hex_part) == 3:
      r, g, b = (c * 2 for c in hex_part)
      return f'#{r}{g}{b}'.upper()
    if len(hex_part) == 4:
      # CSS #RGBA -> Android #AARRGGBB.
      r, g, b, a = (c * 2 for c in hex_part)
      return f'#{a}{r}{g}{b}'.upper()
    if len(hex_part) == 6:
      return f'#{hex_part}'.upper()
    if len(hex_part) == 8:
      # CSS #RRGGBBAA -> Android #AARRGGBB.
      return f'#{hex_part[6:8]}{hex_part[0:6]}'.upper()
    raise ValueError(f'Unsupported SVG hex color "{value}".')
  raise ValueError(
    f'Unsupported SVG color "{value}". Convert CSS gradients, variables, or '
    'named colors to explicit hex colors first.'
  )


def svg_to_vector_element(
  svg_text: str,
  *,
  size_dp: int = DEFAULT_SIZE_DP,
  allow_multi_color: bool = False,
) -> ET.Element:
  """Converts a simple SVG into an Android <vector> ElementTree root."""
  if size_dp <= 0:
    raise ValueError(f'size_dp must be positive (got {size_dp}).')
  try:
    svg_root = ET.fromstring(svg_text)
  except ET.ParseError as exc:
    raise ValueError(f'Failed to parse SVG XML: {exc}') from exc
  if _local_tag(svg_root.tag) != 'svg':
    raise ValueError('SVG root element must be <svg>.')

  raw_vb = svg_root.get('viewBox')
  if raw_vb:
    vb_parts = [float(p) for p in re.split(r'[,\s]+', raw_vb.strip()) if p]
    if len(vb_parts) != 4 or vb_parts[2] <= 0 or vb_parts[3] <= 0:
      raise ValueError(f'Invalid SVG viewBox="{raw_vb}".')
    min_x, min_y, vw, vh = vb_parts
  else:
    raw_w = svg_root.get('width')
    raw_h = svg_root.get('height')
    if not raw_w or not raw_h:
      raise ValueError('SVG must define viewBox or width/height.')
    min_x, min_y = 0.0, 0.0
    vw = _parse_svg_length(raw_w, 'width')
    vh = _parse_svg_length(raw_h, 'height')

  unsupported: list[str] = []
  rendered_paths: list[tuple[ET.Element, dict[str, str], float]] = []

  def walk_svg(
    elem: ET.Element, inherited: dict[str, str], inherited_opacity: float
  ) -> None:
    tag = _local_tag(elem.tag)
    if tag in _NON_RENDERING_SVG_CONTAINERS:
      return
    if _get_svg_presentation_attr(elem, 'transform') is not None:
      raise ValueError(
        'SVG transforms are not supported. Flatten transforms into path '
        'coordinates before normalizing.'
      )
    for clip_attr in ('clip-path', 'mask'):
      clip_val = _get_svg_presentation_attr(elem, clip_attr)
      if clip_val and clip_val.strip().lower() != 'none':
        raise ValueError(
          f'SVG {clip_attr}="{clip_val}" is not supported. Flatten clipping '
          'and masks into path geometry before normalizing.'
        )
    if tag in _UNSUPPORTED_SVG_TAGS:
      unsupported.append(tag)
      return

    style_state = dict(inherited)
    for attr_name in _INHERITED_SVG_ATTRS:
      val = _get_svg_presentation_attr(elem, attr_name)
      if val is not None:
        style_state[attr_name] = val

    elem_opacity = inherited_opacity
    raw_op = _get_svg_presentation_attr(elem, 'opacity')
    if raw_op is not None:
      elem_opacity *= _parse_svg_opacity(raw_op, 'opacity')

    if tag == 'path':
      rendered_paths.append((elem, style_state, elem_opacity))
      return

    for child in elem:
      walk_svg(child, style_state, elem_opacity)

  walk_svg(svg_root, {}, 1.0)

  if unsupported:
    tags_str = ', '.join(f'<{t}>' for t in dict.fromkeys(unsupported))
    raise ValueError(
      f'Unsupported SVG element(s): {tags_str}. Convert shapes/styles to '
      'explicit <path> attributes first.'
    )
  if not rendered_paths:
    raise ValueError('SVG contains no renderable <path> elements.')

  if abs(vw - vh) <= 1e-3:
    out_w_dp = f'{size_dp}dp'
    out_h_dp = f'{size_dp}dp'
  else:
    scale = size_dp / max(vw, vh)
    out_w_dp = f'{icon_utils.fmt_num(vw * scale, 2)}dp'
    out_h_dp = f'{icon_utils.fmt_num(vh * scale, 2)}dp'

  vec = ET.Element(
    'vector',
    {
      _android_attr('width'): out_w_dp,
      _android_attr('height'): out_h_dp,
      _android_attr('viewportWidth'): icon_utils.fmt_num(vw, 3),
      _android_attr('viewportHeight'): icon_utils.fmt_num(vh, 3),
    },
  )

  for svg_path, style_state, elem_opacity in rendered_paths:
    d = svg_path.get('d')
    if not d or not d.strip():
      continue
    stroke_raw = style_state.get('stroke')
    stroke = stroke_raw.strip() if stroke_raw is not None else None
    has_stroke = bool(stroke) and not icon_utils.is_transparent_color(stroke)
    if has_stroke and not allow_multi_color:
      raise ValueError(
        'Stroked SVG paths are not supported for monochrome icons. '
        'Convert strokes to filled outlines or pass --multi-color / '
        '--fixed-color.'
      )

    shifted_d = icon_utils.translate_path_data(d, -min_x, -min_y)
    fill_raw = style_state.get('fill', '#000000')
    fill = fill_raw.strip() if fill_raw is not None else ''
    path_attrs: dict[str, str] = {
      _android_attr('pathData'): shifted_d,
    }
    if fill and not icon_utils.is_transparent_color(fill):
      android_fill = _convert_svg_color_to_android(
        fill, allow_current_color=not allow_multi_color
      )
      path_attrs[_android_attr('fillColor')] = android_fill
      fill_alpha = elem_opacity
      if 'fill-opacity' in style_state:
        fill_alpha *= _parse_svg_opacity(
          style_state['fill-opacity'], 'fill-opacity'
        )
      if fill_alpha < 1.0 - 1e-4:
        path_attrs[_android_attr('fillAlpha')] = icon_utils.fmt_num(
          fill_alpha, 3
        )
    fill_rule = (style_state.get('fill-rule') or '').strip().lower()
    if fill_rule == 'evenodd':
      path_attrs[_android_attr('fillType')] = 'evenOdd'
    if has_stroke:
      path_attrs[_android_attr('strokeColor')] = _convert_svg_color_to_android(
        stroke, allow_current_color=not allow_multi_color
      )
      sw = style_state.get('stroke-width')
      path_attrs[_android_attr('strokeWidth')] = (
        _convert_svg_stroke_width(sw) if sw else '1'
      )
      stroke_alpha = elem_opacity
      if 'stroke-opacity' in style_state:
        stroke_alpha *= _parse_svg_opacity(
          style_state['stroke-opacity'], 'stroke-opacity'
        )
      if stroke_alpha < 1.0 - 1e-4:
        path_attrs[_android_attr('strokeAlpha')] = icon_utils.fmt_num(
          stroke_alpha, 3
        )
      slc = style_state.get('stroke-linecap')
      if slc:
        path_attrs[_android_attr('strokeLineCap')] = slc.strip()
      slj = style_state.get('stroke-linejoin')
      if slj:
        path_attrs[_android_attr('strokeLineJoin')] = slj.strip()

    ET.SubElement(vec, 'path', path_attrs)

  return vec


def _extract_copyright_year(xml_text: Optional[str]) -> int:
  if xml_text:
    match = _COPYRIGHT_YEAR_RE.search(xml_text)
    if match:
      return int(match.group(1))
  return datetime.date.today().year


def _extract_namespaces(xml_text: str) -> dict[str, str]:
  """Extracts {uri: prefix} namespace declarations from raw XML."""
  ns_map: dict[str, str] = {}
  try:
    for _, (prefix, uri) in ET.iterparse(
      io.StringIO(xml_text), events=['start-ns']
    ):
      if prefix and uri:
        ns_map[uri] = prefix
  except ET.ParseError:
    pass
  return ns_map


def _is_multi_color_vector(root: ET.Element) -> bool:
  """Returns True if the vector contains gradients or >1 distinct colors."""
  colors: set[str] = set()
  for elem in root.iter():
    tag = _local_tag(elem.tag)
    if tag == 'gradient':
      return True
    if tag == 'path':
      fc = elem.get(_android_attr('fillColor'))
      if not icon_utils.is_transparent_color(fc):
        colors.add(fc.strip().lower())
      sc = elem.get(_android_attr('strokeColor'))
      if not icon_utils.is_transparent_color(sc):
        colors.add(sc.strip().lower())
  # Multiple distinct non-transparent colors without a root tint indicate a
  # multi-color icon (e.g. a colored badge with a white foreground glyph).
  return len(colors) > 1


def _extract_leading_comments(xml_text: str) -> list[str]:
  """Extracts non-copyright, non-metadata XML comments before <vector>."""
  vec_idx = xml_text.find('<vector')
  if vec_idx <= 0:
    return []
  prefix = xml_text[:vec_idx]
  preserved: list[str] = []
  for match in re.finditer(r'<!--(.*?)-->', prefix, re.DOTALL):
    body = match.group(1)
    if _COPYRIGHT_YEAR_RE.search(body):
      continue
    if icon_utils.METADATA_COMMENT_RE.fullmatch(match.group(0).strip()):
      continue
    preserved.append(match.group(0).strip())
  return preserved


def _parse_xml_with_comments(xml_text: str) -> ET.Element:
  """Parses XML preserving inner comment nodes."""
  parser = ET.XMLParser(target=ET.TreeBuilder(insert_comments=True))
  return ET.fromstring(xml_text, parser=parser)


def _strip_root_tint(root: ET.Element, *, force_monochrome: bool) -> None:
  tint_mode = (root.get(_android_attr('tintMode')) or '').strip().lower()
  if tint_mode and tint_mode != 'src_in' and not force_monochrome:
    raise ValueError(
      f'Vector uses android:tintMode="{tint_mode}" (non-src_in blending). '
      'Pass --force-monochrome if you truly intend to strip it.'
    )
  root.attrib.pop(_android_attr('tint'), None)
  root.attrib.pop(_android_attr('tintMode'), None)


def _set_path_paint_preserving_alpha(
  elem: ET.Element,
  color_attr: str,
  alpha_attr: str,
  target_color: str,
) -> None:
  """Sets a path fill/stroke color while preserving translucent hex alpha."""
  old_val = elem.get(color_attr)
  if icon_utils.is_transparent_color(old_val):
    return
  hex_alpha = icon_utils.extract_android_hex_alpha(old_val)
  if hex_alpha is not None:
    existing_alpha = icon_utils.safe_float(elem.get(alpha_attr), 1.0)
    elem.set(alpha_attr, icon_utils.fmt_num(existing_alpha * hex_alpha, 3))
  elem.set(color_attr, target_color)


def _find_non_neutral_path_colors(root: ET.Element) -> list[str]:
  """Returns non-neutral single/semantic path colors in the vector."""
  found: list[str] = []
  for elem in root.iter():
    if _local_tag(elem.tag) != 'path':
      continue
    for attr in ('fillColor', 'strokeColor'):
      val = elem.get(_android_attr(attr))
      if not icon_utils.is_transparent_color(
        val
      ) and not icon_utils.is_neutral_monochrome_color(val):
        found.append(val.strip())
  return found


def _flatten_path_gradients(path_elem: ET.Element, target_color: str) -> None:
  """Replaces nested <aapt:attr> gradient fills/strokes with a flat color."""
  to_remove: list[ET.Element] = []
  for sub in list(path_elem):
    if _local_tag(sub.tag) != 'attr':
      continue
    attr_name = sub.get('name') or ''
    if not any(_local_tag(g.tag) == 'gradient' for g in sub):
      continue
    if attr_name.endswith('fillColor'):
      path_elem.set(_android_attr('fillColor'), target_color)
      to_remove.append(sub)
    elif attr_name.endswith('strokeColor'):
      path_elem.set(_android_attr('strokeColor'), target_color)
      to_remove.append(sub)
  for sub in to_remove:
    path_elem.remove(sub)


def _attr_sort_key(item: tuple[str, str]) -> tuple[int, str]:
  name, _ = item
  if name == 'xmlns:android':
    return (0, name)
  if name.startswith('xmlns:'):
    return (1, name)
  order = {
    'android:name': 2,
    'name': 3,
    'android:width': 4,
    'android:height': 5,
    'android:viewportWidth': 6,
    'android:viewportHeight': 7,
    'android:autoMirrored': 8,
    'android:fillColor': 9,
    'android:fillType': 10,
    'android:pathData': 11,
  }
  if name in order:
    return (order[name], name)
  if name.startswith('android:'):
    return (20, name)
  return (30, name)


def _qname_to_prefixed(tag_or_attr: str, ns_map: dict[str, str]) -> str:
  if not tag_or_attr.startswith('{'):
    return tag_or_attr
  uri, local = tag_or_attr[1:].split('}', 1)
  prefix = ns_map.get(uri)
  return f'{prefix}:{local}' if prefix else local


def serialize_vector_xml(
  root: ET.Element,
  *,
  copyright_year: int,
  metadata: Optional[icon_utils.IconMetadata] = None,
  extra_namespaces: Optional[dict[str, str]] = None,
  leading_comments: Optional[Sequence[str]] = None,
) -> str:
  """Serializes a <vector> ElementTree using Chromium Android XML style."""
  ns_map: dict[str, str] = {
    icon_utils.ANDROID_NS: 'android',
    icon_utils.AAPT_NS: 'aapt',
    icon_utils.TOOLS_NS: 'tools',
    icon_utils.APP_NS: 'app',
  }
  if extra_namespaces:
    for uri, prefix in extra_namespaces.items():
      ns_map.setdefault(uri, prefix)

  used_uris: set[str] = {icon_utils.ANDROID_NS}
  for elem in root.iter():
    if not isinstance(elem.tag, str):
      continue
    for qname in (elem.tag, *elem.attrib.keys()):
      if qname.startswith('{'):
        uri = qname[1:].split('}', 1)[0]
        if uri in ns_map:
          used_uris.add(uri)

  lines: list[str] = [
    '<?xml version="1.0" encoding="utf-8"?>',
    '<!--',
    f'Copyright {copyright_year} The Chromium Authors',
    'Use of this source code is governed by a BSD-style license that can be',
    'found in the LICENSE file.',
    '-->',
  ]
  if metadata is not None:
    lines.append(icon_utils.format_icon_metadata(metadata))
  for comment in leading_comments or ():
    lines.append(comment)

  def emit(elem: ET.Element, indent: int, is_root: bool = False) -> None:
    pad = ' ' * indent
    if elem.tag is ET.Comment:
      lines.append(f'{pad}<!--{elem.text or ""}-->')
      return
    tag = _qname_to_prefixed(elem.tag, ns_map)
    attrs: list[tuple[str, str]] = []
    if is_root:
      for uri in sorted(used_uris, key=lambda u: ns_map[u]):
        attrs.append((f'xmlns:{ns_map[uri]}', uri))
    for k, v in elem.attrib.items():
      attrs.append((_qname_to_prefixed(k, ns_map), v))
    attrs.sort(key=_attr_sort_key)

    cont_pad = ' ' * (indent + 4)
    children = list(elem)

    if not attrs:
      if not children:
        lines.append(f'{pad}<{tag}/>')
        return
      lines.append(f'{pad}<{tag}>')
    elif (
      len(attrs) == 1
      and len(
        f'{pad}<{tag} {attrs[0][0]}="{icon_utils.attr_escape(attrs[0][1])}"/>'
      )
      <= 100
    ):
      k, v = attrs[0]
      suffix = '/>' if not children else '>'
      lines.append(f'{pad}<{tag} {k}="{icon_utils.attr_escape(v)}"{suffix}')
    else:
      first_k, first_v = attrs[0]
      if is_root:
        lines.append(
          f'{pad}<{tag} {first_k}="{icon_utils.attr_escape(first_v)}"'
        )
        rest = attrs[1:]
      else:
        lines.append(f'{pad}<{tag}')
        rest = attrs
      for idx, (k, v) in enumerate(rest):
        is_last = idx == len(rest) - 1
        end = ('/>' if not children else '>') if is_last else ''
        lines.append(f'{cont_pad}{k}="{icon_utils.attr_escape(v)}"{end}')

    for child in children:
      emit(child, indent + 2)
    if children:
      lines.append(f'{pad}</{tag}>')

  emit(root, indent=0, is_root=True)
  return '\n'.join(lines) + '\n'


def normalize_vector_element(
  root: ET.Element,
  *,
  mode: str = 'monochrome',
  size_dp: Optional[int] = None,
  auto_mirrored: Optional[bool] = None,
  force_monochrome: bool = False,
  copyright_year: int = 2026,
  metadata: Optional[icon_utils.IconMetadata] = None,
  extra_namespaces: Optional[dict[str, str]] = None,
  leading_comments: Optional[Sequence[str]] = None,
) -> str:
  """Normalizes an Android <vector> ElementTree and returns formatted XML."""
  if _local_tag(root.tag) != 'vector':
    raise ValueError(
      f'Expected <vector> root element, got <{_local_tag(root.tag)}>.'
    )

  if size_dp is not None:
    if size_dp <= 0:
      raise ValueError(f'size_dp must be positive (got {size_dp}).')
    root.set(_android_attr('width'), f'{size_dp}dp')
    root.set(_android_attr('height'), f'{size_dp}dp')
  if auto_mirrored is True:
    root.set(_android_attr('autoMirrored'), 'true')
  elif auto_mirrored is False:
    root.attrib.pop(_android_attr('autoMirrored'), None)

  root_tint = root.get(_android_attr('tint'))
  root_tint_mode = (root.get(_android_attr('tintMode')) or '').strip().lower()
  had_root_tint = root_tint is not None

  if mode in ('monochrome', 'custom'):
    _strip_root_tint(root, force_monochrome=force_monochrome)
    if (
      had_root_tint
      and not force_monochrome
      and not icon_utils.is_neutral_monochrome_color(root_tint)
    ):
      raise ValueError(
        f'Vector uses non-neutral root android:tint="{root_tint.strip()}". '
        'Pass --fixed-color to preserve the color or --force-monochrome to '
        'convert to @macro/default_icon_color.'
      )
    if (
      not had_root_tint
      and not force_monochrome
      and _is_multi_color_vector(root)
    ):
      raise ValueError(
        'Vector contains multiple colors or gradients. Re-run with '
        '--multi-color, --fixed-color, or --force-monochrome.'
      )
    if not had_root_tint and not force_monochrome:
      non_neutral = _find_non_neutral_path_colors(root)
      if non_neutral:
        raise ValueError(
          f'Vector uses non-neutral color "{non_neutral[0]}". Pass '
          '--fixed-color to preserve it or --force-monochrome to convert to '
          '@macro/default_icon_color.'
        )
    for elem in root.iter():
      if _local_tag(elem.tag) != 'path':
        continue
      _flatten_path_gradients(elem, icon_utils.MONOCHROME_FILL_COLOR)
      _set_path_paint_preserving_alpha(
        elem,
        _android_attr('fillColor'),
        _android_attr('fillAlpha'),
        icon_utils.MONOCHROME_FILL_COLOR,
      )
      _set_path_paint_preserving_alpha(
        elem,
        _android_attr('strokeColor'),
        _android_attr('strokeAlpha'),
        icon_utils.MONOCHROME_FILL_COLOR,
      )

  elif mode == 'notification':
    _strip_root_tint(root, force_monochrome=force_monochrome)
    if (
      not had_root_tint
      and not force_monochrome
      and _is_multi_color_vector(root)
    ):
      raise ValueError(
        'Notification icon contains multiple colors or gradients. '
        'Pass --force-monochrome to flatten to @android:color/white.'
      )
    for elem in root.iter():
      if _local_tag(elem.tag) == 'path':
        _flatten_path_gradients(elem, icon_utils.NOTIFICATION_FILL_COLOR)
        _set_path_paint_preserving_alpha(
          elem,
          _android_attr('fillColor'),
          _android_attr('fillAlpha'),
          icon_utils.NOTIFICATION_FILL_COLOR,
        )
        _set_path_paint_preserving_alpha(
          elem,
          _android_attr('strokeColor'),
          _android_attr('strokeAlpha'),
          icon_utils.NOTIFICATION_FILL_COLOR,
        )
      if not isinstance(elem.tag, str):
        continue
      for attr_val in elem.attrib.values():
        if (
          '@macro/' in attr_val
          or '?attr/' in attr_val
          or '?android:attr/' in attr_val
        ):
          raise ValueError(
            'Notification icons must not reference theme attrs or macros '
            f'(found "{attr_val}").'
          )

  elif mode in ('multi-color', 'fixed-color'):
    if root_tint is not None:
      clean_tint = root_tint.strip()
      if clean_tint in _DISALLOWED_TINT_ATTRS:
        raise ValueError(
          f'Disallowed theme attribute "{clean_tint}" in {mode} icon. '
          'Use a semantic @macro/*, @color/*, or explicit color instead.'
        )
      if root_tint_mode == 'multiply':
        _strip_root_tint(root, force_monochrome=force_monochrome)
      elif root_tint_mode not in ('', 'src_in'):
        raise ValueError(
          f'Unsupported android:tintMode="{root_tint_mode}" in {mode} icon. '
          'Move colors onto <path> elements explicitly.'
        )
      elif mode == 'fixed-color':
        # Propagate Android default SRC_IN root tint onto non-transparent paths
        # so stripping root android:tint preserves the actual icon color.
        for elem in root.iter():
          if _local_tag(elem.tag) != 'path':
            continue
          _flatten_path_gradients(elem, clean_tint)
          _set_path_paint_preserving_alpha(
            elem,
            _android_attr('fillColor'),
            _android_attr('fillAlpha'),
            clean_tint,
          )
          _set_path_paint_preserving_alpha(
            elem,
            _android_attr('strokeColor'),
            _android_attr('strokeAlpha'),
            clean_tint,
          )
        root.attrib.pop(_android_attr('tint'), None)
        root.attrib.pop(_android_attr('tintMode'), None)
      else:
        raise ValueError(
          f'Root android:tint="{clean_tint}" cannot be used with '
          '--multi-color because SRC_IN tinting overrides all path colors. '
          'Move colors onto <path> elements explicitly or pass --fixed-color.'
        )
    for elem in root.iter():
      if not isinstance(elem.tag, str):
        continue
      for attr_val in elem.attrib.values():
        if attr_val.strip() in _DISALLOWED_TINT_ATTRS:
          raise ValueError(
            f'Disallowed theme attribute "{attr_val}" in {mode} icon. '
            'Use a semantic @macro/*, @color/*, or explicit color instead.'
          )
  else:
    raise ValueError(f'Unknown normalization mode "{mode}".')

  return serialize_vector_xml(
    root,
    copyright_year=copyright_year,
    metadata=metadata,
    extra_namespaces=extra_namespaces,
    leading_comments=leading_comments,
  )


def _merge_metadata(
  existing: Optional[icon_utils.IconMetadata],
  *,
  mode: str,
  name: Optional[str],
  style: Optional[str],
  wght: Optional[int],
  opsz: Optional[int],
  fill: Optional[int],
  rond: Optional[int] = None,
) -> Optional[icon_utils.IconMetadata]:
  if mode == 'multi-color':
    return icon_utils.IconMetadata(
      name=name or (existing.name if existing else None),
      style=style or (existing.style if existing else None),
      multi_color=True,
    )
  if mode == 'fixed-color':
    return icon_utils.IconMetadata(
      name=name or (existing.name if existing else None),
      style=style or (existing.style if existing else None),
      fixed_color=True,
    )
  if mode == 'custom':
    return icon_utils.IconMetadata(style='custom')

  merged_name = (
    name if name is not None else (existing.name if existing else None)
  )
  merged_style = (
    style if style is not None else (existing.style if existing else None)
  )
  merged_wght = (
    wght if wght is not None else (existing.wght if existing else None)
  )
  merged_opsz = (
    opsz if opsz is not None else (existing.opsz if existing else None)
  )
  merged_fill = (
    fill if fill is not None else (existing.fill if existing else None)
  )
  merged_rond = (
    rond if rond is not None else (existing.rond if existing else None)
  )
  if (
    merged_fill is None
    and merged_name is not None
    and merged_style in ('gm2', 'gm3', 'gs2')
  ):
    merged_fill = 0

  if (
    merged_name is None
    and merged_style is None
    and merged_wght is None
    and merged_opsz is None
    and merged_fill is None
    and merged_rond is None
  ):
    return None

  return icon_utils.IconMetadata(
    name=merged_name,
    style=merged_style,
    wght=merged_wght,
    opsz=merged_opsz,
    fill=merged_fill,
    rond=merged_rond,
  )


def normalize_xml_text(
  xml_text: str,
  *,
  mode: Optional[str] = None,
  filename: Optional[str] = None,
  size_dp: Optional[int] = None,
  auto_mirrored: Optional[bool] = None,
  force_monochrome: bool = False,
  name: Optional[str] = None,
  style: Optional[str] = None,
  wght: Optional[int] = None,
  opsz: Optional[int] = None,
  fill: Optional[int] = None,
  rond: Optional[int] = None,
) -> str:
  """Normalizes an existing Android VectorDrawable XML string."""
  try:
    root = _parse_xml_with_comments(xml_text)
  except ET.ParseError as exc:
    raise ValueError(f'Failed to parse VectorDrawable XML: {exc}') from exc

  existing_meta = icon_utils.parse_icon_metadata(xml_text)
  effective_mode = mode
  if effective_mode is None:
    if not force_monochrome and existing_meta and existing_meta.fixed_color:
      effective_mode = 'fixed-color'
    elif not force_monochrome and existing_meta and existing_meta.multi_color:
      effective_mode = 'multi-color'
    elif (
      not force_monochrome and existing_meta and existing_meta.style == 'custom'
    ):
      effective_mode = 'custom'
    elif filename and filename.startswith('ic_sys_'):
      effective_mode = 'notification'
    else:
      effective_mode = 'monochrome'

  copyright_year = _extract_copyright_year(xml_text)
  extra_namespaces = _extract_namespaces(xml_text)
  leading_comments = _extract_leading_comments(xml_text)
  merged_meta = _merge_metadata(
    existing_meta,
    mode=effective_mode,
    name=name,
    style=style,
    wght=wght,
    opsz=opsz,
    fill=fill,
    rond=rond,
  )
  return normalize_vector_element(
    root,
    mode=effective_mode,
    size_dp=size_dp,
    auto_mirrored=auto_mirrored,
    force_monochrome=force_monochrome,
    copyright_year=copyright_year,
    metadata=merged_meta,
    extra_namespaces=extra_namespaces,
    leading_comments=leading_comments,
  )


def _check_duplicates(
  normalized_xml: str,
  repo_root: pathlib.Path,
  exclude_paths: set[str],
) -> list[str]:
  fp = icon_utils.compute_vector_fingerprint(normalized_xml)
  if not fp:
    return []
  index = icon_utils.build_fingerprint_index(repo_root)
  matches = [p for p in index.get(fp, []) if p not in exclude_paths]
  return sorted(matches)


def main(argv: Optional[Sequence[str]] = None) -> int:
  parser = argparse.ArgumentParser(
    description=(
      'Fetch or normalize an Android VectorDrawable icon to match '
      '//components/browser_ui/icons/android/README.md.'
    )
  )
  parser.add_argument(
    'input_xml',
    nargs='?',
    help='Path to an existing Android <vector> XML file to normalize.',
  )
  parser.add_argument(
    '--svg',
    help='Path to a local SVG file to convert into an Android <vector> XML.',
  )
  parser.add_argument(
    '--icon',
    help='Google Symbols name to fetch via Fonts Render API (e.g. "close").',
  )
  parser.add_argument(
    '--style',
    choices=icon_utils.VALID_STYLES,
    default=None,
    help='Icon style metadata (default: "gm3" when using --icon).',
  )
  parser.add_argument(
    '--name',
    default=None,
    help='Google Symbols name to record in <!-- icon: name=... -->.',
  )
  parser.add_argument(
    '--size',
    type=int,
    default=None,
    help=(
      'Intrinsic width/height in dp (default: 24 for --icon/--svg, '
      'preserved for existing XML).'
    ),
  )
  parser.add_argument(
    '--opsz',
    type=int,
    default=None,
    help='Optical size for --icon fetch and metadata (default: 20 or 24).',
  )
  parser.add_argument(
    '--wght',
    type=int,
    default=None,
    help='Font weight for --icon fetch and metadata (default: 400).',
  )
  parser.add_argument(
    '--rond',
    type=int,
    default=DEFAULT_ROND,
    help='Roundness axis for GM3 --icon fetch (default: 0 for Outlined).',
  )
  parser.add_argument(
    '--fill',
    action='store_true',
    help='Fetch/record filled variant (FILL=1).',
  )
  parser.add_argument(
    '--auto-mirrored',
    action='store_true',
    help='Set android:autoMirrored="true" on directional icons.',
  )

  mode_group = parser.add_mutually_exclusive_group()
  mode_group.add_argument(
    '--custom',
    action='store_true',
    help='Mark as bespoke monochrome icon (<!-- icon: style=custom -->).',
  )
  mode_group.add_argument(
    '--notification',
    action='store_true',
    help='Format as status-bar ic_sys_* stencil (@android:color/white).',
  )
  mode_group.add_argument(
    '--multi-color',
    action='store_true',
    help='Preserve per-path colors and tag <!-- icon: multi-color -->.',
  )
  mode_group.add_argument(
    '--fixed-color',
    action='store_true',
    help='Preserve per-path colors and tag <!-- icon: fixed-color -->.',
  )

  parser.add_argument(
    '--force-monochrome',
    action='store_true',
    help='Allow flattening multi-color or tintMode="multiply" vectors.',
  )
  parser.add_argument(
    '-o',
    '--output',
    help='Output XML file path (default: stdout).',
  )
  parser.add_argument(
    '--overwrite',
    action='store_true',
    help='Allow overwriting an existing file when using -o/--output.',
  )
  parser.add_argument(
    '-i',
    '--in-place',
    action='store_true',
    help='Overwrite input_xml in place.',
  )
  parser.add_argument(
    '--no-check-duplicates',
    action='store_true',
    help='Skip scanning the repo for duplicate pathData.',
  )
  parser.add_argument(
    '--repo-root',
    help='Override Chromium src/ root path.',
  )

  args = parser.parse_args(argv)

  sources = [bool(args.input_xml), bool(args.svg), bool(args.icon)]
  if sum(sources) != 1:
    parser.error('Specify exactly one of: input_xml, --svg, or --icon.')
  if args.in_place and not args.input_xml:
    parser.error('--in-place can only be used with a positional input_xml.')
  if args.in_place and args.output:
    parser.error('--in-place and --output cannot be combined.')
  if args.size is not None and args.size <= 0:
    parser.error('--size must be a positive integer.')
  if args.name is not None:
    clean_arg_name = args.name.strip()
    if (
      not clean_arg_name
      or '--' in clean_arg_name
      or not re.fullmatch(r'[A-Za-z0-9_.-]+', clean_arg_name)
    ):
      parser.error(
        f'Invalid --name "{args.name}". Expected alphanumeric/underscore/'
        'hyphen characters without "--".'
      )

  explicit_mode: Optional[str] = None
  if args.custom:
    explicit_mode = 'custom'
  elif args.notification:
    explicit_mode = 'notification'
  elif args.multi_color:
    explicit_mode = 'multi-color'
  elif args.fixed_color:
    explicit_mode = 'fixed-color'
  mode = explicit_mode or 'monochrome'

  repo_root = (
    pathlib.Path(args.repo_root).resolve()
    if args.repo_root
    else icon_utils.find_repo_root()
  )
  auto_mirrored = True if args.auto_mirrored else None

  def _is_frozen_ui_icon(path_str: Optional[str]) -> bool:
    if not path_str:
      return False
    try:
      rel = pathlib.Path(path_str).resolve().relative_to(repo_root).as_posix()
    except ValueError:
      rel = path_str.replace('\\', '/')
    return rel.startswith(icon_utils.UI_ICONS_DIR + '/')

  try:
    if (
      not args.force_monochrome
      and mode in ('monochrome', 'custom')
      and (
        _is_frozen_ui_icon(args.input_xml) or _is_frozen_ui_icon(args.output)
      )
    ):
      raise ValueError(
        'Refusing to rewrite frozen WebView icon under '
        f'{icon_utils.UI_ICONS_DIR}/ to @macro/default_icon_color '
        '(breaks WebView). Pass --force-monochrome only if intentional.'
      )

    if args.output and not args.overwrite:
      existing_out = pathlib.Path(args.output)
      if existing_out.exists():
        existing_header = '(none)'
        try:
          existing_text = existing_out.read_text(encoding='utf-8')
          existing_meta = icon_utils.parse_icon_metadata(existing_text)
          if existing_meta is not None:
            existing_header = f'<!-- icon: {existing_meta.raw} -->'
        except (OSError, UnicodeDecodeError):
          existing_header = '(unreadable)'
        raise ValueError(
          f'Output file "{args.output}" already exists '
          f'(existing header: {existing_header}). '
          'Confirm overwriting is intended and re-run with --overwrite.'
        )

    if args.icon:
      fetch_style = args.style or DEFAULT_STYLE
      if fetch_style not in RENDER_STYLES:
        raise ValueError(
          f'--style "{fetch_style}" cannot be used with --icon. '
          f'Choose from: {", ".join(RENDER_STYLES)}.'
        )
      size_dp = args.size if args.size is not None else DEFAULT_SIZE_DP
      if args.opsz is not None:
        opsz = args.opsz
      elif size_dp <= 20:
        opsz = 20
      elif size_dp <= 32:
        opsz = 24
      elif size_dp <= 44:
        opsz = 40
      else:
        opsz = 48
      wght = args.wght if args.wght is not None else DEFAULT_WEIGHT
      url = build_symbol_url(
        args.icon,
        style=fetch_style,
        opsz=opsz,
        wght=wght,
        fill=args.fill,
        rond=args.rond,
      )
      svg_text = fetch_svg(url)
      vec_root = svg_to_vector_element(
        svg_text,
        size_dp=size_dp,
        allow_multi_color=mode in ('multi-color', 'fixed-color'),
      )
      clean_name = re.sub(r'\.(?:xml|svg)$', '', args.icon.strip().lower())
      meta = _merge_metadata(
        None,
        mode=mode,
        name=args.name or clean_name,
        style=fetch_style,
        wght=wght,
        opsz=opsz,
        fill=1 if args.fill else 0,
        rond=args.rond if args.rond != DEFAULT_ROND else None,
      )
      normalized = normalize_vector_element(
        vec_root,
        mode=mode,
        size_dp=size_dp,
        auto_mirrored=auto_mirrored,
        force_monochrome=args.force_monochrome,
        copyright_year=datetime.date.today().year,
        metadata=meta,
      )

    elif args.svg:
      svg_text = pathlib.Path(args.svg).read_text(encoding='utf-8')
      size_dp = args.size if args.size is not None else DEFAULT_SIZE_DP
      vec_root = svg_to_vector_element(
        svg_text,
        size_dp=size_dp,
        allow_multi_color=mode in ('multi-color', 'fixed-color'),
      )
      meta = _merge_metadata(
        None,
        mode=mode,
        name=args.name,
        style=args.style,
        wght=args.wght,
        opsz=args.opsz,
        fill=(1 if args.fill else None),
      )
      normalized = normalize_vector_element(
        vec_root,
        mode=mode,
        size_dp=None,
        auto_mirrored=auto_mirrored,
        force_monochrome=args.force_monochrome,
        copyright_year=datetime.date.today().year,
        metadata=meta,
      )

    else:
      xml_path = pathlib.Path(args.input_xml)
      xml_text = xml_path.read_text(encoding='utf-8')
      normalized = normalize_xml_text(
        xml_text,
        mode=explicit_mode,
        filename=xml_path.name,
        size_dp=args.size,
        auto_mirrored=auto_mirrored,
        force_monochrome=args.force_monochrome,
        name=args.name,
        style=args.style,
        wght=args.wght,
        opsz=args.opsz,
        fill=(1 if args.fill else None),
        rond=args.rond if args.rond != DEFAULT_ROND else None,
      )

  except (ValueError, RuntimeError, OSError) as exc:
    print(f'Error: {exc}', file=sys.stderr)
    return 1

  out_path: Optional[pathlib.Path] = None
  if args.in_place:
    out_path = pathlib.Path(args.input_xml)
  elif args.output:
    out_path = pathlib.Path(args.output)

  if mode == 'notification' and out_path is not None:
    if not out_path.name.startswith('ic_sys_'):
      print(
        f'Warning: Notification stencil output "{out_path.name}" does not '
        'start with "ic_sys_".',
        file=sys.stderr,
      )

  if not args.no_check_duplicates:
    exclude: set[str] = set()
    for p in (args.input_xml, str(out_path) if out_path else None):
      if not p:
        continue
      try:
        exclude.add(pathlib.Path(p).resolve().relative_to(repo_root).as_posix())
      except ValueError:
        pass
    dups = _check_duplicates(normalized, repo_root, exclude)
    if dups:
      print(
        'Warning: Duplicate normalized pathData already exists in the repo:\n'
        + '\n'.join(f'  - {d}' for d in dups),
        file=sys.stderr,
      )

  if out_path is not None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with open(out_path, 'w', encoding='utf-8', newline='\n') as f:
      f.write(normalized)
  else:
    sys.stdout.write(normalized)

  return 0


if __name__ == '__main__':
  sys.exit(main())
