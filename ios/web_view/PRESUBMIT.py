# Copyright 2020 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Presubmit script for ios/web_view.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

import os
import re
import sys

INCLUSION_PREFIXES = ('#import "', '#include "')
_BLOCK_COMMENT_RE = re.compile(r'/\*.*?\*/', re.DOTALL)
_LINE_COMMENT_RE = re.compile(r'//.*')
_CWV_EXPORT_DECL_RE = re.compile(
    r'\bCWV_EXPORT\b\s*(.*?)(?=;|\{|@end\b|\bCWV_EXPORT\b)', re.DOTALL
)
_OBJC_CATEGORY_RE = re.compile(r'@interface\s+[A-Za-z_][A-Za-z0-9_]*\s*\(')
_OBJC_INTERFACE_RE = re.compile(
    r'@interface\s+([A-Za-z_][A-Za-z0-9_]*)\s*(?::|<|$)'
)
_TRAILING_IDENT_RE = re.compile(r'([A-Za-z_][A-Za-z0-9_]*)$')


def _CheckAbsolutePathInclusionInPublicHeaders(input_api, output_api):
    """Checks if all affected headers under //ios/web_view/public only include
    the headers in the same directory by using relative path inclusions.

    Because only these headers will be exported to the client side code,
    and path above public/ will be changed, the clients will not find the
    headers that are not in that public directory, and relative path
    inclusions should be used.
    """
    error_items = []  # [(file_path, lineno, corrected_inclusion_path)]
    normpath = os.path.normpath

    public_dir = normpath('%s/public/' % input_api.PresubmitLocalPath())
    files_under_public_dir = list(
        filter(
            lambda f: normpath(f.AbsoluteLocalPath()).startswith(public_dir),
            input_api.change.AffectedFiles(),
        )
    )

    for f in files_under_public_dir:
        _, ext = os.path.splitext(f.LocalPath())
        if ext != '.h':
            continue

        for idx, line in enumerate(f.NewContents()):
            lineno = idx + 1
            if line.startswith(INCLUSION_PREFIXES) and '/' in line:
                error_items.append(
                    (
                        f.AbsoluteLocalPath(),
                        lineno,
                        line[line.rfind('/') + 1 : -1],
                    )
                )  # :-1 to exclude "

    if len(error_items) == 0:
        return []

    plural_suffix = '' if len(error_items) == 1 else 's'
    error_message = '\n'.join(
        [
            'Found header file%(plural)s with absolute path '
            'inclusion%(plural)s in //ios/web_view/public.\n'
            'You can only include header files in //ios/web_view/public (no '
            'subdirectory) using relative path inclusions in the following '
            'file%(plural)s:\n' % {'plural': plural_suffix}
        ]
    )
    error_message += (
        '\n'.join(
            [
                '    %(file_path)s [line %(lineno)d]:\n'
                '        Do you mean "%(corrected)s"?'
                % {'file_path': i[0], 'lineno': i[1], 'corrected': i[2]}
                for i in error_items
            ]
        )
        + '\n'
    )
    return [output_api.PresubmitError(error_message)]


def _ExtractCwvExportedSymbols(header_contents):
    """Extracts Mach-O exported symbol names from CWV_EXPORT declarations."""
    stripped = _BLOCK_COMMENT_RE.sub('', header_contents)
    stripped = _LINE_COMMENT_RE.sub('', stripped)
    symbols = set()
    errors = []

    for match in _CWV_EXPORT_DECL_RE.finditer(stripped):
        decl = ' '.join(match.group(1).split())
        if decl.startswith('@protocol') or _OBJC_CATEGORY_RE.search(decl):
            continue
        if '@interface' in decl:
            interface_match = _OBJC_INTERFACE_RE.search(decl)
            if not interface_match:
                errors.append(
                    'Unparsed @interface CWV_EXPORT declaration: %s' % decl
                )
                continue
            cls = interface_match.group(1)
            symbols.add('_OBJC_CLASS_$_%s' % cls)
            symbols.add('_OBJC_METACLASS_$_%s' % cls)
            continue

        decl_prefix = decl.split('(', 1)[0].strip() if '(' in decl else decl
        ident_match = _TRAILING_IDENT_RE.search(decl_prefix)
        if not ident_match:
            errors.append('Unparsed CWV_EXPORT declaration: %s' % decl)
            continue
        symbols.add('_%s' % ident_match.group(1))

    return symbols, errors


def _CheckChromeWebViewExports(input_api, output_api):
    """Ensures CWV_EXPORT headers match ChromeWebView.exports."""
    normpath = os.path.normpath
    local_dir = normpath(input_api.PresubmitLocalPath())
    public_dir = normpath(os.path.join(local_dir, 'public'))
    exports_path = normpath(
        os.path.join(local_dir, 'framework', 'ChromeWebView.exports')
    )

    relevant = any(
        normpath(f.AbsoluteLocalPath()) == exports_path
        or (
            normpath(f.AbsoluteLocalPath()).startswith(public_dir + os.sep)
            and f.LocalPath().endswith('.h')
        )
        for f in input_api.change.AffectedFiles(include_deletes=True)
    )
    if not relevant:
        return []

    if not input_api.os_path.exists(exports_path):
        return [
            output_api.PresubmitError(
                'Missing %s required to control '
                'ChromeWebView.framework exports.' % exports_path
            )
        ]

    listed_symbols = set()
    duplicates = []
    for raw_line in input_api.ReadFile(exports_path).splitlines():
        line = raw_line.split('#', 1)[0].strip()
        if not line:
            continue
        if line in listed_symbols:
            duplicates.append(line)
        listed_symbols.add(line)

    expected_symbols = set()
    parse_errors = []
    for header_path in sorted(input_api.glob(os.path.join(public_dir, '*.h'))):
        if os.path.basename(header_path) == 'cwv_export.h':
            continue
        symbols, header_errors = _ExtractCwvExportedSymbols(
            input_api.ReadFile(header_path)
        )
        expected_symbols.update(symbols)
        for err in header_errors:
            parse_errors.append('%s: %s' % (header_path, err))

    problems = []
    missing = sorted(expected_symbols - listed_symbols)
    extra = sorted(listed_symbols - expected_symbols)
    if missing:
        problems.append(
            'CWV_EXPORT declarations missing from %s (add these symbols so '
            'embedders can link them):\n  %s'
            % (exports_path, '\n  '.join(missing))
        )
    if extra:
        problems.append(
            'Symbols in %s without a matching CWV_EXPORT declaration in %s '
            '(remove stale symbols to avoid linker errors):\n  %s'
            % (exports_path, public_dir, '\n  '.join(extra))
        )
    if duplicates:
        problems.append(
            'Duplicate symbols in %s:\n  %s'
            % (exports_path, '\n  '.join(sorted(set(duplicates))))
        )
    if parse_errors:
        problems.append(
            'Failed to parse CWV_EXPORT declarations:\n  %s'
            % '\n  '.join(parse_errors)
        )

    if problems:
        return [output_api.PresubmitError('\n\n'.join(problems))]
    return []


def _CheckCommon(input_api, output_api):
    results = []
    results.extend(
        _CheckAbsolutePathInclusionInPublicHeaders(input_api, output_api)
    )
    results.extend(_CheckChromeWebViewExports(input_api, output_api))

    # Import shared iOS NFU linter
    original_sys_path = sys.path[:]
    try:
        sys.path.append(input_api.change.RepositoryRoot())
        from build.ios import presubmit_support

        results.extend(
            presubmit_support.CheckNotFatalUntilAdoption(input_api, output_api)
        )
        results.extend(
            presubmit_support.CheckDiscourageCheckDeref(input_api, output_api)
        )
    finally:
        sys.path = original_sys_path

    return results


def CheckChangeOnUpload(input_api, output_api):
    return _CheckCommon(input_api, output_api)


def CheckChangeOnCommit(input_api, output_api):
    return _CheckCommon(input_api, output_api)
