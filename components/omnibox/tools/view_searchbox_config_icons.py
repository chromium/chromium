#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Extracts icons from SearchboxConfig iconset and generates an HTML viewer.

This tool extracts SVG icon definitions from searchbox_config_icons.html.ts
and correlates them with protobuf enum IDs and names from
icon_resource_ids.proto, producing a standalone, interactive HTML page to
inspect and verify icons.
"""

import argparse
import base64
import html
import html.parser
import json
import mimetypes
import os
import pathlib
import posixpath
import re
import sys
import tempfile
import webbrowser

DEFAULT_ICONSET_PATH = (
    'ui/webui/resources/cr_components/composebox/searchbox_config_icons.html.ts'
)
DEFAULT_PROTO_PATH = 'third_party/omnibox_proto/icon_resource_ids.proto'

# (URL path prefix, src-relative directory) pairs used to find the source file
# behind a WebUI //resources/ URL. For each pair whose prefix matches, the
# prefix is replaced with the directory; the first pair that yields an existing
# file wins, so specific prefixes must precede the '' catch-all.
#
# //resources/ URLs mirror ui/webui/resources/, except where
# ui/webui/resources/cr_components/searchbox/icons/BUILD.gn serves files from
# another directory. The only such files the icon set references today are the
# Chrome-branded PTM_TOOL images, which chrome_branded_build_grdp serves from
# chrome/app/theme/google_chrome/realbox. That directory exists only in
# src-internal checkouts; elsewhere those hrefs stay unresolved. Add a pair
# only if the icon set starts referencing a file that BUILD.gn serves from yet
# another directory. Hrefs that do not resolve are left untouched and reported
# on stderr.
RESOURCE_PATH_PREFIX_REPLACEMENTS = (
    (
        'cr_components/searchbox/icons/',
        'chrome/app/theme/google_chrome/realbox',
    ),
    ('', 'ui/webui/resources'),
)

_MIME_TYPES = {
    '.svg': 'image/svg+xml',
    '.png': 'image/png',
    '.webp': 'image/webp',
    '.jpg': 'image/jpeg',
    '.jpeg': 'image/jpeg',
    '.gif': 'image/gif',
}

_RESOURCE_HREF_RE = re.compile(
    r'''(?P<attr>(?:xlink:)?href\s*=\s*)'''
    r'''(?P<quote>["'])'''
    r'''(?P<url>(?:chrome:)?//resources/[^"']+)'''
    r'''(?P=quote)'''
)

# Matches TS/JS comments (skipped) or getTrustedHTML template literals.
_TS_TOKEN_RE = re.compile(
    r'//[^\n]*|/\*.*?\*/|getTrustedHTML\s*`([^`]*)`',
    re.DOTALL,
)

# Validates SVG viewBox numeric 4-tuples (min-x, min-y, width, height).
_VIEW_BOX_RE = re.compile(
    r'^-?\d+(?:\.\d+)?(?:\s*,\s*|\s+)'
    r'-?\d+(?:\.\d+)?(?:\s*,\s*|\s+)'
    r'\d+(?:\.\d+)?(?:\s*,\s*|\s+)'
    r'\d+(?:\.\d+)?$'
)

_DEFAULT_SRC_ROOT = os.path.abspath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')
)


def parse_proto_enums(proto_path):
    """Parses icon_resource_ids.proto to map integer IDs to names and comments.

    Args:
      proto_path: Path to the .proto file.

    Returns:
      Dict mapping integer ID -> {'name': str, 'comment': str}.
    """
    if not proto_path or not os.path.isfile(proto_path):
        return {}

    with open(proto_path, 'r', encoding='utf-8') as f:
        lines = f.readlines()

    # Scope parsing to enum IconResourceIds when present so later enums in the
    # same file (such as IconPositions) do not overwrite icon IDs.
    has_icon_enum = any(
        re.match(r'^\s*enum\s+IconResourceIds\b', line) for line in lines
    )

    id_to_name = {}
    pattern = re.compile(r'^\s*([A-Z0-9_]+)\s*=\s*(\d+);')
    comment_pattern = re.compile(r'^\s*//\s*(.*)')

    in_target_enum = not has_icon_enum
    comment_lines = []
    for line in lines:
        if has_icon_enum and not in_target_enum:
            if re.match(r'^\s*enum\s+IconResourceIds\b', line):
                in_target_enum = True
            continue

        if has_icon_enum and re.match(r'^\s*}', line):
            break

        c_match = comment_pattern.match(line)
        if c_match:
            text = c_match.group(1).strip()
            if text and not set(text) <= {'/'} and not text.startswith('LINT:'):
                comment_lines.append(text)
            continue

        match = pattern.match(line)
        if match:
            name = match.group(1)
            num_id = int(match.group(2))
            id_to_name[num_id] = {
                'name': name,
                'comment': ' '.join(comment_lines),
            }
            comment_lines = []
        else:
            comment_lines = []

    return id_to_name


def resolve_resource_path(resource_url, src_root):
    """Resolves a WebUI //resources/ URL to a local file under src_root.

    Returns None if the URL does not name a file inside one of the
    RESOURCE_PATH_PREFIX_REPLACEMENTS directories.
    """
    if not src_root:
        return None

    prefix_match = re.match(r'^(?:chrome:)?//resources/(.+)$', resource_url)
    if not prefix_match:
        return None

    rel_path = prefix_match.group(1).split('?', 1)[0].split('#', 1)[0]
    normalized = posixpath.normpath(rel_path)
    # Reject lexical escapes before touching the filesystem.
    if normalized.startswith('/') or '..' in normalized.split('/'):
        return None

    for url_prefix, src_dir in RESOURCE_PATH_PREFIX_REPLACEMENTS:
        if not normalized.startswith(url_prefix):
            continue
        subpath = normalized[len(url_prefix) :]
        base_dir = os.path.realpath(os.path.join(src_root, src_dir))
        candidate = os.path.realpath(
            os.path.join(base_dir, *subpath.split('/'))
        )
        # realpath + commonpath also rejects symlinks that point outside
        # base_dir. commonpath raises ValueError across Windows drives, so
        # compare drives first.
        if (
            os.path.splitdrive(base_dir)[0] == os.path.splitdrive(candidate)[0]
            and os.path.commonpath([base_dir, candidate]) == base_dir
            and os.path.isfile(candidate)
        ):
            return candidate

    return None


def inline_resource_hrefs(svg_content, src_root, warned_urls=None):
    """Replaces //resources/ image hrefs in SVG markup with inline data URIs."""
    if not src_root or '//resources/' not in svg_content:
        return svg_content

    def _replace_match(match):
        url = match.group('url')
        file_path = resolve_resource_path(url, src_root)
        if not file_path:
            if warned_urls is None or url not in warned_urls:
                if warned_urls is not None:
                    warned_urls.add(url)
                print(
                    f'Warning: Could not resolve WebUI resource: {url}',
                    file=sys.stderr,
                )
            return match.group(0)

        ext = os.path.splitext(file_path)[1].lower()
        mime_type = (
            _MIME_TYPES.get(ext)
            or mimetypes.guess_type(file_path)[0]
            or 'application/octet-stream'
        )
        with open(file_path, 'rb') as f:
            encoded = base64.b64encode(f.read()).decode('ascii')

        attr = match.group('attr')
        quote = match.group('quote')
        return f'{attr}{quote}data:{mime_type};base64,{encoded}{quote}'

    return _RESOURCE_HREF_RE.sub(_replace_match, svg_content)


class _IconsetGroupParser(html.parser.HTMLParser):
    """Parses <cr-iconset> metadata and top-level <g id="..."> blocks.

    Uses source slicing from parser offsets so inner SVG markup keeps exact
    case-sensitive attribute names (e.g. patternContentUnits,
    preserveAspectRatio) and nested <g> elements intact.
    """

    def __init__(self, source, default_view_box='0 0 24 24'):
        super().__init__(convert_charrefs=False)
        self._source = source
        # HTMLParser increments lineno only on '\n', so match that exact
        # convention rather than str.splitlines().
        self._line_offsets = [0]
        pos = source.find('\n')
        while pos != -1:
            self._line_offsets.append(pos + 1)
            pos = source.find('\n', pos + 1)

        self.iconset_name = None
        self.default_view_box = default_view_box
        self.icons = []

        self._pending_comments = []
        self._current_icon = None
        self._g_depth = 0

    def _offset(self):
        line, col = self.getpos()
        return self._line_offsets[line - 1] + col

    def _normalize_view_box(self, raw_view_box):
        candidate = (raw_view_box or '').strip()
        if candidate and _VIEW_BOX_RE.fullmatch(candidate):
            return candidate
        return self.default_view_box

    def _make_entry(self, icon_id, view_box, comment, inner_svg):
        int_id = (
            int(icon_id) if icon_id.isascii() and icon_id.isdigit() else None
        )
        return {
            'id': icon_id,
            'int_id': int_id,
            'comment': comment,
            'viewBox': view_box,
            'svg': inner_svg,
        }

    def handle_comment(self, data):
        if self._current_icon is None:
            text = data.strip()
            if text:
                self._pending_comments.append(text)

    def handle_data(self, data):
        if self._current_icon is None and data.strip():
            self._pending_comments = []

    def handle_starttag(self, tag, attrs):
        if self._current_icon is not None:
            if tag == 'g':
                self._g_depth += 1
            return

        attrs_dict = dict(attrs)
        if tag == 'cr-iconset':
            if attrs_dict.get('name') and not self.iconset_name:
                self.iconset_name = attrs_dict['name']
            size = (attrs_dict.get('size') or '').strip()
            if size and re.fullmatch(r'\d+(?:\.\d+)?', size):
                self.default_view_box = f'0 0 {size} {size}'
            else:
                self.default_view_box = '0 0 24 24'
            self._pending_comments = []
            return

        if tag == 'g' and attrs_dict.get('id'):
            start_offset = self._offset()
            start_text = self.get_starttag_text() or ''
            self._current_icon = {
                'id': attrs_dict['id'],
                # HTMLParser lowercases attribute names (viewBox -> viewbox).
                'viewBox': self._normalize_view_box(attrs_dict.get('viewbox')),
                'comment': ' '.join(self._pending_comments),
                'inner_start': start_offset + len(start_text),
            }
            self._g_depth = 1
            self._pending_comments = []
            return

        self._pending_comments = []

    def handle_startendtag(self, tag, attrs):
        if self._current_icon is not None:
            return

        attrs_dict = dict(attrs)
        if tag == 'g' and attrs_dict.get('id'):
            self.icons.append(
                self._make_entry(
                    attrs_dict['id'],
                    # HTMLParser lowercases attribute names (viewBox ->
                    # viewbox).
                    self._normalize_view_box(attrs_dict.get('viewbox')),
                    ' '.join(self._pending_comments),
                    '',
                )
            )
        self._pending_comments = []

    def handle_endtag(self, tag):
        if self._current_icon is not None:
            if tag == 'g':
                self._g_depth -= 1
                if self._g_depth == 0:
                    end_offset = self._offset()
                    inner_svg = self._source[
                        self._current_icon['inner_start'] : end_offset
                    ].strip()
                    self.icons.append(
                        self._make_entry(
                            self._current_icon['id'],
                            self._current_icon['viewBox'],
                            self._current_icon['comment'],
                            inner_svg,
                        )
                    )
                    self._current_icon = None
            return

        self._pending_comments = []


def _parse_iconset_snippet(section, default_view_box='0 0 24 24'):
    """Parses iconset metadata and <g id="..."> icons from an SVG snippet."""
    parser = _IconsetGroupParser(section, default_view_box=default_view_box)
    parser.feed(section)
    parser.close()
    return parser.iconset_name, parser.default_view_box, parser.icons


def _add_icon_variant(icons, entry, variant_name, overwrite=True):
    """Adds a parsed icon entry to icons under variant_name."""
    icon_id = entry['id']
    if icon_id not in icons:
        icons[icon_id] = {
            'id': icon_id,
            'int_id': entry['int_id'],
            'comment': entry['comment'],
            'variants': {},
        }
    elif entry['comment'] and not icons[icon_id]['comment']:
        icons[icon_id]['comment'] = entry['comment']

    if overwrite or variant_name not in icons[icon_id]['variants']:
        icons[icon_id]['variants'][variant_name] = {
            'viewBox': entry['viewBox'],
            'svg': entry['svg'],
        }


def parse_iconset_file(file_path):
    """Extracts <g id="..."> icon blocks from an iconset html/ts file.

    Args:
      file_path: Path to the iconset HTML or TypeScript file.

    Returns:
      Tuple of (iconset_name, icons_dict), where icons_dict maps icon_id ->
      dict with icon details and SVG variants.
    """
    if not os.path.isfile(file_path):
        raise FileNotFoundError(f'Iconset file not found: {file_path}')

    with open(file_path, 'r', encoding='utf-8') as f:
        content = f.read()

    # Extract getTrustedHTML template literals when parsing TS/JS files so
    # // and /* */ comments are never mistaken for iconset markup.
    literals = [
        m.group(1)
        for m in _TS_TOKEN_RE.finditer(content)
        if m.group(1) is not None
    ]
    if literals:
        code_without_comments = _TS_TOKEN_RE.sub(' ', content)
        has_rounded_variant = bool(
            re.search(
                r"""['"](?:webui-)?rounded-icons['"]""", code_without_comments
            )
        )
        html_sources = literals
    else:
        has_rounded_variant = False
        html_sources = [content]

    # Group <cr-iconset> blocks by their enclosing template literal so files
    # with multiple <cr-iconset> elements per if/else branch stay paired.
    iconset_groups = []
    shared_sections = []
    iconset_re = re.compile(r'<cr-iconset\b[^>]*>.*?</cr-iconset>', re.DOTALL)
    for source in html_sources:
        matches = list(iconset_re.finditer(source))
        if not matches:
            shared_sections.append(source)
            continue
        group_blocks = []
        cursor = 0
        for match in matches:
            if source[cursor : match.start()].strip():
                shared_sections.append(source[cursor : match.start()])
            group_blocks.append(match.group(0))
            cursor = match.end()
        if source[cursor:].strip():
            shared_sections.append(source[cursor:])
        iconset_groups.append('\n'.join(group_blocks))

    variants = {}
    if has_rounded_variant and len(iconset_groups) >= 2:
        # Assumes the iconset TS file defines the rounded-icons branch before
        # the default else branch.
        variants['rounded'] = iconset_groups[0]
        variants['default'] = iconset_groups[1]
        shared_sections.extend(iconset_groups[2:])
    elif iconset_groups:
        variants['default'] = '\n'.join(iconset_groups)
    else:
        variants['default'] = '\n'.join(shared_sections)
        shared_sections = []

    iconset_name = None
    default_view_box = '0 0 24 24'
    icons = {}
    for variant_name, section in variants.items():
        parsed_name, parsed_view_box, parsed_icons = _parse_iconset_snippet(
            section
        )
        if parsed_name and not iconset_name:
            iconset_name = parsed_name
        if parsed_view_box != '0 0 24 24' and default_view_box == '0 0 24 24':
            default_view_box = parsed_view_box
        for entry in parsed_icons:
            _add_icon_variant(icons, entry, variant_name)

    # Icons defined outside the rounded/default <cr-iconset> blocks (e.g.
    # appended dynamically via appendChild) apply to every variant.
    for section in shared_sections:
        _, _, parsed_icons = _parse_iconset_snippet(
            section, default_view_box=default_view_box
        )
        for entry in parsed_icons:
            for variant_name in variants:
                _add_icon_variant(icons, entry, variant_name, overwrite=False)

    if not iconset_name:
        iconset_name = os.path.splitext(os.path.basename(file_path))[0]

    return iconset_name, icons


def _build_icons_data(icons, proto_map, camel_case=False, src_root=None):
    """Builds sorted, resolved icon metadata dicts for output."""

    def _sort_key(item):
        icon_id, data = item
        if data['int_id'] is not None:
            return (0, data['int_id'], '')
        return (1, 0, icon_id)

    id_key = 'intId' if camel_case else 'int_id'
    warned_urls = set()
    icons_data = []
    for icon_id, d in sorted(icons.items(), key=_sort_key):
        name = icon_id
        proto_comment = ''
        if d['int_id'] is not None and d['int_id'] in proto_map:
            name = proto_map[d['int_id']]['name']
            proto_comment = proto_map[d['int_id']]['comment']
        elif d['comment']:
            c_match = re.search(r'IconResourceIds::([A-Z0-9_]+)', d['comment'])
            if c_match:
                name = c_match.group(1)

        rendered_variants = {}
        for variant_name, variant in d['variants'].items():
            svg = inline_resource_hrefs(
                variant['svg'], src_root, warned_urls=warned_urls
            )
            rendered_variants[variant_name] = {
                'viewBox': variant['viewBox'],
                'svg': svg,
            }

        icons_data.append(
            {
                'id': icon_id,
                id_key: d['int_id'],
                'name': name,
                'comment': proto_comment or d['comment'],
                'variants': rendered_variants,
            }
        )

    return icons_data


def generate_html(
    iconset_name, icons, proto_map=None, template_path=None, src_root=None
):
    """Generates a self-contained, interactive HTML icon viewer.

    Args:
      iconset_name: Name of the iconset.
      icons: Dictionary of extracted icon data.
      proto_map: Optional dictionary mapping integer IDs to proto enum names.
      template_path: Optional path to an HTML template file. Defaults to
        view_searchbox_config_icons_template.html in the same directory.
      src_root: Optional Chromium src root used to inline //resources/ assets
        as data URIs for offline viewing. Defaults to the checkout containing
        this script. Pass '' to disable inlining.

    Returns:
      HTML string for the viewer page.
    """
    if proto_map is None:
        proto_map = {}

    if template_path is None:
        template_path = os.path.join(
            os.path.dirname(os.path.abspath(__file__)),
            'view_searchbox_config_icons_template.html',
        )

    if src_root is None:
        src_root = _DEFAULT_SRC_ROOT

    if not os.path.isfile(template_path):
        raise FileNotFoundError(f'Template file not found: {template_path}')

    with open(template_path, 'r', encoding='utf-8') as f:
        template = f.read()

    icons_data = _build_icons_data(
        icons, proto_map, camel_case=True, src_root=src_root
    )
    all_variants = {v for d in icons_data for v in d['variants']}
    has_variants = len(all_variants) > 1

    initial_variant = 'rounded' if 'rounded' in all_variants else 'default'
    variant_select_html = (
        "<select id='variant-select' title='Variant' aria-label='Variant'>"
        "<option value='default'>Default Variant</option>"
        "<option value='rounded' selected>Rounded Variant</option>"
        '</select>'
        if has_variants
        else ''
    )

    iconset_name_json = json.dumps(iconset_name).replace('<', '\\u003c')
    json_payload = json.dumps(icons_data).replace('<', '\\u003c')

    replacements = {
        '{{ICONSET_NAME}}': html.escape(iconset_name),
        '{{ICONSET_NAME_JSON}}': iconset_name_json,
        '{{JSON_PAYLOAD}}': json_payload,
        '{{INITIAL_VARIANT}}': initial_variant,
        '{{VARIANT_SELECT_HTML}}': variant_select_html,
    }
    placeholder_re = re.compile('|'.join(re.escape(k) for k in replacements))
    return placeholder_re.sub(lambda m: replacements[m.group(0)], template)


def _sanitize_temp_prefix(name):
    """Returns a filesystem-safe filename prefix derived from name."""
    return re.sub(r'[^A-Za-z0-9_-]+', '_', name).strip('_') or 'iconset'


def main(argv=None):
    src_root = _DEFAULT_SRC_ROOT

    default_file = os.path.join(src_root, DEFAULT_ICONSET_PATH)
    default_proto = os.path.join(src_root, DEFAULT_PROTO_PATH)

    parser = argparse.ArgumentParser(
        description='Inspect and render SearchboxConfig WebUI icons.'
    )
    parser.add_argument(
        '--file',
        default=default_file,
        help=(
            'Path to the iconset html/ts file'
            f' (defaults to {DEFAULT_ICONSET_PATH})'
        ),
    )
    parser.add_argument(
        '--proto',
        default=default_proto,
        help=(
            'Path to icon_resource_ids.proto for resolving integer IDs to names'
            f' (defaults to {DEFAULT_PROTO_PATH})'
        ),
    )
    parser.add_argument(
        '--output',
        default=None,
        help='Output HTML file path (default: creates a temporary HTML file)',
    )
    parser.add_argument(
        '--json',
        action='store_true',
        default=False,
        help='Output icon data as JSON to stdout instead of generating HTML',
    )
    parser.add_argument(
        '--open',
        action='store_true',
        default=False,
        help='Automatically open the generated viewer in the default browser',
    )

    args = parser.parse_args(argv)

    proto_map = parse_proto_enums(args.proto)
    iconset_name, icons = parse_iconset_file(args.file)

    if args.json:
        output_dict = {
            'iconset': iconset_name,
            'icons': _build_icons_data(icons, proto_map, camel_case=False),
        }
        print(json.dumps(output_dict, indent=2))
        return 0

    html_content = generate_html(
        iconset_name, icons, proto_map, src_root=src_root
    )

    output_path = args.output
    if not output_path:
        safe_prefix = _sanitize_temp_prefix(iconset_name)
        with tempfile.NamedTemporaryFile(
            'w',
            encoding='utf-8',
            newline='',
            delete=False,
            suffix='.html',
            prefix=f'{safe_prefix}_icons_',
        ) as tf:
            tf.write(html_content)
            output_path = tf.name
    else:
        with open(output_path, 'w', encoding='utf-8', newline='') as f:
            f.write(html_content)

    file_url = pathlib.Path(os.path.abspath(output_path)).as_uri()
    print(f'Generated icon viewer ({len(icons)} icons): {file_url}')

    if args.open:
        webbrowser.open(file_url)

    return 0


if __name__ == '__main__':
    sys.exit(main())
