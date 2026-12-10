# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for //components/webapps/_agents.

Because //components/webapps/_agents sits outside //agents/PRESUBMIT.py, this
script enforces the repository's agent-harness checks locally:
  - CheckSkillFiles: prevents malformed SKILL.md YAML frontmatter, invalid
    naming, or missing required fields.
  - CheckJsonFiles: prevents syntax errors in agents.json / skills.json
    manifests.
  - CheckMarkdownLinks: prevents broken relative or repo-root markdown links
    (including links escaping repo_root) and unclosed code fences that silently
    mask later links.

Severity rule: findings on files modified in the CL, or broken links on
untouched files targeting a path deleted in the CL, emit PresubmitError; all
other findings on untouched files emit PresubmitPromptWarning.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

import os
import re
import urllib.parse

PRESUBMIT_VERSION = '2.0.0'

# CommonMark allows 0-3 leading spaces before an opening code fence.
_FENCE_OPEN_RE = re.compile(r'^ {0,3}(`{3,}|~{3,})(.*)$')


def _EnsureRepoRootInSysPath(input_api):
    """Adds repo_root to sys.path so agents.presubmit_support is importable."""
    repo_root = input_api.change.RepositoryRoot()
    if repo_root not in input_api.sys.path:
        input_api.sys.path.insert(0, repo_root)


def _InlineCodeSpanRanges(line):
    """Returns half-open [start, end) ranges for inline backtick code spans.

    Handles backslash escapes outside code spans (keeping backslashes literal
    inside spans per CommonMark). Returning index ranges rather than stripping
    backticks preserves readable backticked link text like
    [`code_reviewer.md`](/...) in error messages while still skipping example
    links wrapped in backticks like `[README.md](...)`.
    """
    ranges = []
    i = 0
    length = len(line)
    while i < length:
        if line[i] == '\\' and i + 1 < length:
            i += 2
            continue
        if line[i] != '`':
            i += 1
            continue
        tick_end = i
        while tick_end < length and line[tick_end] == '`':
            tick_end += 1
        tick_len = tick_end - i
        # Match a closing backtick run of exact length `tick_len`.
        j = tick_end
        found_close = -1
        while j < length:
            if line[j] != '`':
                j += 1
                continue
            close_end = j
            while close_end < length and line[close_end] == '`':
                close_end += 1
            if close_end - j == tick_len:
                found_close = close_end
                break
            j = close_end
        if found_close != -1:
            ranges.append((i, found_close))
            i = found_close
        else:
            i = tick_end
    return ranges


def CheckSkillFiles(input_api, output_api):
    """Guards SKILL.md YAML frontmatter schema, naming, and required fields."""
    return input_api.canned_checks.CheckSkillFiles(input_api, output_api)


def CheckJsonFiles(input_api, output_api):
    """Guards agents.json and skills.json manifests for JSON syntax errors."""
    _EnsureRepoRootInSysPath(input_api)
    from agents import presubmit_support

    return presubmit_support.CheckSkillJsonFiles(input_api, output_api)


def CheckMarkdownLinks(input_api, output_api):
    """Enforces valid markdown links outside code fences and inline code spans.

    Supported link forms (must resolve within repo_root):
      - //repo/relative paths (resolved from repository root)
      - /repo/relative paths (resolved from repository root)
      - relative paths (resolved from the directory of the markdown file)

    Skipped forms:
      - URL schemes (such as https://) and same-file anchors (#...)
      - placeholder prefixes path/to/ and example/
      - fenced code blocks and inline code spans (e.g., template placeholders
        such as /<SPOKE_DIR>/AGENTS.md in harness-bootstrap/SKILL.md)

    Emits PresubmitError for broken links or unclosed fences in modified files
    and for broken links in untouched files targeting a path deleted in the CL;
    emits PresubmitPromptWarning for pre-existing issues in untouched files.
    Also flags unclosed fenced code blocks that would silently mask subsequent
    links. Known limitation: fences indented 4+ spaces inside list items are
    not treated as CommonMark fences and are still scanned.

    This intentionally forks agents.presubmit_support.CheckSkillMarkdownLinks
    to ignore fenced code blocks and inline code spans in template skills.
    """
    # TODO(crbug.com/595664789): Collapse CheckJsonFiles and CheckMarkdownLinks
    # into presubmit_support.CheckSkillPresubmit once fenced code block and
    # inline code span ignoring is upstreamed to //agents/presubmit_support.py.
    _EnsureRepoRootInSysPath(input_api)
    from agents import presubmit_support

    results = []
    agents_dir = input_api.PresubmitLocalPath()
    repo_root_norm = os.path.normpath(input_api.change.RepositoryRoot())
    deleted_paths = {
        os.path.normpath(f.AbsoluteLocalPath())
        for f in input_api.AffectedFiles(include_deletes=True)
        if f.Action() == 'D'
    }

    def file_filter(affected_file):
        return input_api.FilterSourceFile(
            affected_file,
            files_to_check=(r'.*\.md$',),
        )

    affected_md_files = {
        f.AbsoluteLocalPath(): f
        for f in input_api.AffectedSourceFiles(file_filter)
    }

    all_md_files = []
    for root, dirs, files in os.walk(agents_dir):
        dirs[:] = sorted(d for d in dirs if d not in ('.temp', '__pycache__'))
        for file_name in sorted(files):
            if file_name.endswith('.md'):
                all_md_files.append(os.path.join(root, file_name))

    for md_file in sorted(all_md_files):
        affected_file = affected_md_files.get(md_file)
        is_modified = affected_file is not None
        if is_modified:
            content = input_api.ReadFile(affected_file)
        else:
            try:
                with open(md_file, 'r', encoding='utf-8') as f:
                    content = f.read()
            except (OSError, ValueError):
                continue

        if not content:
            continue

        fence_close_re = None
        fence_open_line = 0
        for line_num, line in enumerate(content.splitlines(), start=1):
            if fence_close_re is not None:
                if fence_close_re.match(line):
                    fence_close_re = None
                    fence_open_line = 0
                continue

            # Match CommonMark opening fences (0-3 leading spaces).
            open_match = _FENCE_OPEN_RE.match(line)
            if open_match:
                fence, info = open_match.group(1), open_match.group(2)
                # CommonMark forbids backticks in a backtick-fence info string
                # (those lines are inline code spans, not fenced blocks).
                if not (fence[0] == '`' and '`' in info):
                    # Closing fence needs 0-3 spaces and >= opening char count.
                    fence_close_re = re.compile(
                        rf'^ {{0,3}}{re.escape(fence[0])}'
                        rf'{{{len(fence)},}}[ \t]*$'
                    )
                    fence_open_line = line_num
                    continue

            code_ranges = _InlineCodeSpanRanges(line)
            for match in presubmit_support.MARKDOWN_LINK_RE.finditer(line):
                delimiters = (match.start(), match.end(1), match.end() - 1)
                if any(
                    start <= pos < end
                    for pos in delimiters
                    for start, end in code_ranges
                ):
                    continue
                link_text = match.group(1)
                link_target = match.group(2) or match.group(3)

                parsed = urllib.parse.urlparse(link_target)
                if parsed.scheme or link_target.startswith(
                    ('path/to/', 'example/')
                ):
                    continue

                if link_target.startswith('//'):
                    repo_relative_path = (parsed.netloc + parsed.path).lstrip(
                        '/'
                    )
                    unquoted_path = urllib.parse.unquote(
                        repo_relative_path
                    ).lstrip('/')
                    target_path = os.path.normpath(
                        os.path.join(repo_root_norm, unquoted_path)
                    )
                elif parsed.path:
                    unquoted_path = urllib.parse.unquote(parsed.path)
                    if unquoted_path.startswith('/'):
                        target_path = os.path.normpath(
                            os.path.join(
                                repo_root_norm, unquoted_path.lstrip('/')
                            )
                        )
                    else:
                        target_path = os.path.normpath(
                            os.path.join(
                                os.path.dirname(md_file), unquoted_path
                            )
                        )
                else:
                    continue

                try:
                    within_repo = (
                        os.path.commonpath([repo_root_norm, target_path])
                        == repo_root_norm
                    )
                except ValueError:
                    within_repo = False

                if not within_repo or not os.path.exists(target_path):
                    rel_md = os.path.relpath(md_file, agents_dir)
                    reason = (
                        f'Target resolves outside repository: {target_path}'
                        if not within_repo
                        else f'Target does not exist: {target_path}'
                    )
                    msg = (
                        f'Broken link in {rel_md}:{line_num}: '
                        f'[{link_text}]({link_target}) -> {reason}'
                    )
                    targets_deleted = within_repo and (
                        target_path in deleted_paths
                        or any(
                            p.startswith(target_path + os.sep)
                            for p in deleted_paths
                        )
                    )
                    if is_modified or targets_deleted:
                        results.append(output_api.PresubmitError(msg))
                    else:
                        results.append(output_api.PresubmitPromptWarning(msg))

        if fence_close_re is not None:
            msg = (
                f'Unclosed code fence in '
                f'{os.path.relpath(md_file, agents_dir)}:{fence_open_line}'
            )
            if is_modified:
                results.append(output_api.PresubmitError(msg))
            else:
                results.append(output_api.PresubmitPromptWarning(msg))
    return results
