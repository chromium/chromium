#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
'''Extracts strict dependency exceptions from gn check error logs.'''

import argparse
import pathlib
import re
import subprocess
import sys
import tempfile

_CHROMIUM_SRC = pathlib.Path(__file__).resolve().parents[3]
_ARGS_DIR = _CHROMIUM_SRC / 'agents/skills/enable-check-includes-strict/args'

_ADD_TARGET = (
    r'(?:[Aa]dd .*?(?:to|in) (?P<includer>\S+) \(defined at (?P<includer_dir>//.*?)/BUILD\.gn:'
    r'|`gn edit "add [^"]+" (?P<full_includer>\S+)`)'
)

_TRANSITIVE_RE = re.compile(
    r'The target:\s*\n\s*(?P<includer>\S+)\s*\nis including[^\n]*\n\s*(?P<included>\S+)'
)
_PUBLIC_DEP_RE = re.compile(
    rf'is including a header from private dependency:\s*\n\s*(?P<included>\S+).*?{_ADD_TARGET}',
    re.DOTALL,
)
_INTRA_TARGET_RE = re.compile(
    r'is including a private header of the same target:.*?'
    r'(?:is in the private API of (?P<full_target>//\S+)'
    r'|(?:to|in) (?P<target>:\S+) \(defined at (?P<target_dir>//.*?)/[^/]+\.(?:gn|gni):)',
    re.DOTALL,
)
_PRIVATE_HEADER_RE = re.compile(
    rf'This file is private to the target (?P<included>\S+).*?{_ADD_TARGET}',
    re.DOTALL,
)

_EXCEPTIONS_LIST_RE = re.compile(
    r'(.*check_includes_strict_exceptions \+?= \[\n?)(.*?)((?<=\n)\].*|(?<=\[)\].*)',
    re.DOTALL,
)
_INCLUDER_RE = re.compile(r'includer\s*=\s*"([^"]+)"')
_INCLUDED_RE = re.compile(r'included\s*=\s*"([^"]+)"')
_SCOPE_END_RE = re.compile(r'  \},?\n')
_SCOPE_END = '  },\n'

_NEW_EXCEPTION = """  {{
    # Triggered by {source}
    includer = "{includer}"
    included = "{included}"
  }},
"""


def _qualify_label(label, build_dir):
    '''Qualifies a relative label such as :foo with build_dir.'''
    return label if label.startswith('//') else f'{build_dir}{label}'


def parse_error_block(block):
    '''Parses a single gn check error block, returning (includer, included).'''
    if m := _TRANSITIVE_RE.search(block):
        return (m['includer'], m['included'])

    for pattern in (_PUBLIC_DEP_RE, _PRIVATE_HEADER_RE):
        if m := pattern.search(block):
            includer = m['full_includer'] or _qualify_label(
                m['includer'], m['includer_dir']
            )
            return (includer, m['included'])

    if m := _INTRA_TARGET_RE.search(block):
        target = m['full_target'] or _qualify_label(
            m['target'], m['target_dir']
        )
        return (target, target)

    raise NotImplementedError(f'Unsupported strict deps error:\n{block}')


def ensure_out_dirs():
    '''Ensures out/<name>/args.gn imports args/<name>.gn.'''
    out_dirs = []
    for gn_file in sorted(_ARGS_DIR.glob('*.gn')):
        name = gn_file.stem
        out_dir = _CHROMIUM_SRC / 'out' / name
        out_dir.mkdir(parents=True, exist_ok=True)
        args_gn = out_dir / 'args.gn'
        expected = (
            f'import("//{gn_file.relative_to(_CHROMIUM_SRC).as_posix()}")\n'
        )
        if not args_gn.exists():
            args_gn.write_text(expected)
        elif expected != args_gn.read_text():
            raise RuntimeError(
                f'{args_gn} exists but is not just a simple load of {gn_file}. Remove it if you want this'
            )
        out_dirs.append(f'out/{name}')
    assert out_dirs
    return out_dirs


def main(argv: list[str], output: pathlib.Path):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        '-C',
        dest='out_dirs',
        action='append',
        help='Run `gn check <out_dir>` and read output from stdout. Can be repeated. If not provided, uses args/*.gn',
    )
    parser.add_argument(
        '--dryrun',
        action='store_true',
        help='Print exceptions without writing to file',
    )
    args = parser.parse_args(argv)

    contents = []
    out_dirs = args.out_dirs if args.out_dirs else ensure_out_dirs()
    for out_dir in out_dirs:
        cmd = ['gn', 'check', out_dir, '--error-limit=-1']
        ps = subprocess.run(
            cmd,
            cwd=_CHROMIUM_SRC,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
        )
        if ps.returncode != 0:
            contents.append((pathlib.Path(out_dir).name, ps.stdout))
            print(f'{out_dir}: Got failures.')
        else:
            print(f'{out_dir}: Check passed. No exceptions to add.')

    if not contents:
        print('All checks passed. No exceptions to add.')
        return 0

    blocks = [
        (source, stripped)
        for source, content in contents
        for line in content.split('\n___________________\n')
        if (stripped := line.strip())
    ]

    exceptions = {}
    file_match = _EXCEPTIONS_LIST_RE.match(output.read_text())
    # gn format may strip the comma from the last item before ']'.
    for e in _SCOPE_END_RE.split(file_match.group(2)):
        if not e.strip():
            continue
        includer = _INCLUDER_RE.search(e).group(1)
        included_match = _INCLUDED_RE.search(e)
        included = included_match.group(1) if included_match else ''
        exceptions[(includer, included)] = e + _SCOPE_END

    added = set()
    for source, block in blocks:
        includer, included = parse_error_block(block)
        if (includer, included) not in exceptions:
            exceptions[(includer, included)] = _NEW_EXCEPTION.format(
                source=source, includer=includer, included=included
            )
            added.add((includer, included))

    assert added

    if args.dryrun:
        for includer, included in sorted(added):
            print(f'{includer} => {included}')
    else:
        with tempfile.TemporaryDirectory(dir=output.parent) as td:
            f = pathlib.Path(td) / 'temp.gni'
            ordered = [exceptions[k] for k in sorted(exceptions)]
            f.write_text(
                file_match.group(1) + ''.join(ordered) + file_match.group(3)
            )
            f.replace(output)

    if not args.dryrun:
        print(
            'Exceptions applied. Rerun this to ensure that there are no more exceptions.'
        )
    # Return 0 on success, 1 on failure, and 2 on "fixed"
    return 2


if __name__ == '__main__':
    sys.exit(
        main(
            sys.argv[1:],
            output=_CHROMIUM_SRC / 'build/strict_deps_failures.gni',
        )
    )
